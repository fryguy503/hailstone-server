/*	EQEmu: EQEmulator

	Copyright (C) 2001-2026 EQEmu Development Team

	This program is free software; you can redistribute it and/or modify
	it under the terms of the GNU General Public License as published by
	the Free Software Foundation; either version 3 of the License, or
	(at your option) any later version.

	This program is distributed in the hope that it will be useful,
	but WITHOUT ANY WARRANTY; without even the implied warranty of
	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
	GNU General Public License for more details.

	You should have received a copy of the GNU General Public License
	along with this program. If not, see <http://www.gnu.org/licenses/>.
*/
// Player support repairs: Keyring, zone flags and offline inventory repairs.
// A zone holds a logged-in character's inventory, keyring and zone flags in memory and saves over them, so every write here
// checks world (AskWorldOnline) and locks the character_data and online-lease rows (RefuseOnline) before writing.
#include "hs-control/api/repair.h"
#include "hs-control/api/transactional.h"
#include "common/content_feed.h"
#include "common/emu_constants.h"
#include "common/eqemu_config.h"
#include "common/hs_audit.h"
#include "common/hs_live_ops.h"
#include "common/item_data.h"
#include "common/mysql_stmt.h"
#include "common/rulesys.h"
#include "common/strings.h"
#include <array>
#include "fmt/format.h"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <ctime>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace hs::control::api {
namespace {
using http::Response;

Response Invalid(const std::string& message) { return Response::Error(400, "invalid", message); }
Response Conflict(const std::string& message) { return Response::Error(409, "conflict", message); }
Response NotFound(const std::string& message) { return Response::Error(404, "missing", message); }
Response KeysUnavailable() { return Response::Error(503, "unavailable", "Keyring repair unavailable. Refresh before retrying."); }
Response ItemsUnavailable() { return Response::Error(503, "unavailable", "Inventory repair unavailable. Refresh before retrying."); }
Response ProgressUnavailable() { return Response::Error(503, "unavailable", "Quest progress repair unavailable. Refresh before retrying."); }

bool ReasonText(const std::string& s)
{
	return !s.empty() && s.size() <= 200 && s.find_first_not_of(' ') != std::string::npos &&
		std::none_of(s.begin(), s.end(), [](unsigned char c) { return c < 32 || c == 127; });
}

bool ReadInt(const json& input, const char* key, int64_t minimum, int64_t maximum, int64_t& out)
{
	const auto it = input.find(key);
	if (it == input.end() || (!it->is_number_integer() && !it->is_number_unsigned())) return false;
	if (it->is_number_unsigned()) {
		const uint64_t v = it->get<uint64_t>();
		if (maximum < 0 || v > static_cast<uint64_t>(maximum)) return false;
		if (minimum > 0 && v < static_cast<uint64_t>(minimum)) return false;
		out = static_cast<int64_t>(v);
		return true;
	}
	const int64_t v = it->get<int64_t>();
	if (v < minimum || v > maximum) return false;
	out = v;
	return true;
}

bool DbInt(const char* text, int64_t& out)
{
	if (!text) return false;
	const std::string_view view(text);
	const auto parsed = std::from_chars(view.data(), view.data() + view.size(), out);
	return parsed.ec == std::errc{} && parsed.ptr == view.data() + view.size();
}

bool DbUint64(const char* text, uint64_t& out)
{
	if (!text) return false;
	const std::string_view view(text);
	const auto parsed = std::from_chars(view.data(), view.data() + view.size(), out);
	return parsed.ec == std::errc{} && parsed.ptr == view.data() + view.size();
}

hs::audit::Entry Actor(const http::Request& req, const std::string& action, const std::string& target, const std::string& reason)
{
	hs::audit::Entry e;
	e.source = req.caller->AuditSource();
	e.admin_id = req.caller->admin_id;
	e.admin_name = req.caller->name;
	e.role = auth::RoleName(req.caller->role);
	e.request_id = req.request_id;
	e.action = action;
	e.target_type = target;
	e.message = reason;
	return e;
}

std::optional<Response> LockCharacter(WorkerContext& ctx, uint32_t character, Response unavailable)
{
	auto owner = ctx.db.QueryDatabase(fmt::format(
		"SELECT id FROM character_data WHERE id={} AND deleted_at IS NULL FOR UPDATE", character), false);
	if (!owner.Success()) return unavailable;
	if (!owner.RowCount()) return NotFound("Character not found.");
	if (owner.RowCount() != 1 || !owner.begin()[0]) return unavailable;
	return std::nullopt;
}

// Bag contents slot range for a container slot, matching EQ::InventoryProfile::SupportsContainers and
// EQ::InventoryProfile::CalcSlotId (common/inventory_profile.cpp) and SharedDatabase::DeleteInventorySlot
// (common/shareddb.cpp), using the slot constants in common/emu_constants.h and common/patches/rof2_limits.h:
// - slotCursor (33) -> CURSOR_BAG_BEGIN..CURSOR_BAG_END (6010..6209)
// - GENERAL_BEGIN..GENERAL_END (23..32) -> GENERAL_BAGS_BEGIN + (slot - 23) * 200 + 0..199 (4010..6009)
// - BANK_BEGIN..BANK_END (2000..2023) -> BANK_BAGS_BEGIN + (slot - 2000) * 200 + 0..199 (6210..11009)
// - SHARED_BANK_BEGIN..SHARED_BANK_END (2500..2501) -> SHARED_BANK_BAGS_BEGIN + (slot - 2500) * 200 + 0..199
// - TRADE_BEGIN..TRADE_END (3000..3007) -> TRADE_BAGS_BEGIN + (slot - 3000) * 200 + 0..199
std::optional<std::pair<int16_t, int16_t>> BagContentRange(int16_t slot_id)
{
	int16_t base = EQ::invslot::SLOT_INVALID;
	if (slot_id == EQ::invslot::slotCursor) {
		base = EQ::invbag::CURSOR_BAG_BEGIN;
	} else if (slot_id >= EQ::invslot::GENERAL_BEGIN && slot_id <= EQ::invslot::GENERAL_END) {
		base = static_cast<int16_t>(EQ::invbag::GENERAL_BAGS_BEGIN +
			(slot_id - EQ::invslot::GENERAL_BEGIN) * EQ::invbag::SLOT_COUNT);
	} else if (slot_id >= EQ::invslot::BANK_BEGIN && slot_id <= EQ::invslot::BANK_END) {
		base = static_cast<int16_t>(EQ::invbag::BANK_BAGS_BEGIN +
			(slot_id - EQ::invslot::BANK_BEGIN) * EQ::invbag::SLOT_COUNT);
	} else if (slot_id >= EQ::invslot::SHARED_BANK_BEGIN && slot_id <= EQ::invslot::SHARED_BANK_END) {
		base = static_cast<int16_t>(EQ::invbag::SHARED_BANK_BAGS_BEGIN +
			(slot_id - EQ::invslot::SHARED_BANK_BEGIN) * EQ::invbag::SLOT_COUNT);
	} else if (slot_id >= EQ::invslot::TRADE_BEGIN && slot_id <= EQ::invslot::TRADE_END) {
		base = static_cast<int16_t>(EQ::invbag::TRADE_BAGS_BEGIN +
			(slot_id - EQ::invslot::TRADE_BEGIN) * EQ::invbag::SLOT_COUNT);
	} else {
		return std::nullopt;
	}
	return std::make_pair(base, static_cast<int16_t>(base + EQ::invbag::SLOT_COUNT - 1));
}

struct ContentItem {
	bool readable = false;
	bool found = false;
	bool retired = false;
	std::string name;
	int64_t stackable = 0;
	int64_t stacksize = 0;
	int64_t maxcharges = 0;
	int64_t loregroup = 0;
	uint32_t color = 0;
	int64_t itemclass = 0;
	std::unordered_set<uint32_t> lore_conflict_ids;
};

// Read through the content database, before the player transaction (docs/server/databases.md). A retired
// item has no row in items any more: the content journal (hs_content_feed, domain 16 = items) keeps its
// tombstone (content-registry.md 6.5, matching zone/worldserver.cpp live item edits).
ContentItem ReadContentItem(WorkerContext& ctx, uint32_t item_id, bool full_item)
{
	ContentItem item;
	if (!ctx.ContentReady()) return item;
	auto& content = ctx.Content();
	auto found = content.QueryDatabase(full_item
		? fmt::format("SELECT Name,stackable,stacksize,maxcharges,loregroup,color,itemclass FROM items WHERE id={} LIMIT 2", item_id)
		: fmt::format("SELECT Name FROM items WHERE id={} LIMIT 2", item_id), false);
	if (!found.Success() || found.RowCount() > 1) return item;
	if (found.RowCount() == 1) {
		auto row = found.begin();
		item.name = row[0] ? row[0] : "";
		if (full_item) {
			int64_t color = 0;
			if (!DbInt(row[1], item.stackable) || !DbInt(row[2], item.stacksize) ||
			    !DbInt(row[3], item.maxcharges) || !DbInt(row[4], item.loregroup) ||
			    !DbInt(row[5], color) || color < 0 || color > UINT32_MAX ||
			    !DbInt(row[6], item.itemclass))
				return item;
			item.color = static_cast<uint32_t>(color);
			// Lore rules match EQ::ItemData::CheckLoreConflict (common/item_data.cpp):
			// loregroup == 0 is not lore; loregroup == -1 conflicts with the same item_id;
			// any other non-zero loregroup conflicts with all items sharing that loregroup.
			if (item.loregroup == -1) {
				item.lore_conflict_ids.insert(item_id);
			} else if (item.loregroup != 0) {
				item.lore_conflict_ids.insert(item_id);
				auto group = content.QueryDatabase(fmt::format(
					"SELECT id FROM items WHERE loregroup={}", item.loregroup), false);
				if (!group.Success()) return item;
				for (auto grow = group.begin(); grow != group.end(); ++grow) {
					int64_t gid = 0;
					if (!DbInt(grow[0], gid) || gid < 1 || gid > INT32_MAX) return item;
					item.lore_conflict_ids.insert(static_cast<uint32_t>(gid));
				}
			}
		}
		item.readable = true;
		item.found = true;
		return item;
	}
	auto feed = content.QueryDatabase(fmt::format(
		"SELECT deleted FROM hs_content_feed WHERE domain={} AND row_key='{}' LIMIT 2",
		static_cast<int>(hs::content::kDomainItems), item_id), false);
	if (!feed.Success() || feed.RowCount() > 1) return item;
	if (feed.RowCount() == 1) {
		if (!feed.begin()[0]) return item;
		if (std::string_view(feed.begin()[0]) == "1") {
			item.readable = true;
			item.retired = true;
		}
		return item;
	}
	item.readable = true;
	return item;
}

struct KeyRequest {
	uint32_t character = 0;
	bool add = false;
	uint32_t item_id = 0;
	std::string reason;
};

std::string ParseKeys(const json& input, KeyRequest& req)
{
	if (!input.is_object()) return "Check the character, action, item and reason.";
	for (auto it = input.begin(); it != input.end(); ++it) {
		const auto& key = it.key();
		if (key != "character" && key != "action" && key != "item_id" && key != "reason")
			return "Unknown keyring field. Check the keyring fields.";
	}
	int64_t character = 0, item_id = 0;
	if (!ReadInt(input, "character", 1, INT32_MAX, character)) return "Check the character.";
	req.character = static_cast<uint32_t>(character);
	const auto action = StringField(input, "action");
	if (!action || (*action != "add" && *action != "remove"))
		return "Action must be add or remove.";
	req.add = *action == "add";
	if (!ReadInt(input, "item_id", 1, INT32_MAX, item_id)) return "Check the item ID.";
	req.item_id = static_cast<uint32_t>(item_id);
	const auto reason = StringField(input, "reason");
	if (!reason || !ReasonText(*reason)) return "Provide a reason of up to 200 bytes.";
	req.reason = *reason;
	return {};
}

struct RemoveItemRequest {
	uint32_t character = 0;
	int16_t slot = 0;
	uint32_t expected_item_id = 0;
	std::string reason;
};

std::string ParseRemoveItem(const json& input, RemoveItemRequest& req)
{
	if (!input.is_object()) return "Check the character, slot, expected item and reason.";
	for (auto it = input.begin(); it != input.end(); ++it) {
		const auto& key = it.key();
		if (key != "character" && key != "slot" && key != "expected_item_id" && key != "reason")
			return "Unknown inventory removal field. Check the fields.";
	}
	int64_t character = 0, slot = 0, expected = 0;
	if (!ReadInt(input, "character", 1, INT32_MAX, character)) return "Check the character.";
	if (!ReadInt(input, "slot", 0, INT16_MAX, slot)) return "Check the inventory slot.";
	if (!ReadInt(input, "expected_item_id", 1, INT32_MAX, expected)) return "Check the expected item ID.";
	const auto reason = StringField(input, "reason");
	if (!reason || !ReasonText(*reason)) return "Provide a reason of up to 200 bytes.";
	req.character = static_cast<uint32_t>(character);
	req.slot = static_cast<int16_t>(slot);
	req.expected_item_id = static_cast<uint32_t>(expected);
	req.reason = *reason;
	return {};
}

struct AddItemRequest {
	uint32_t character = 0;
	uint32_t item_id = 0;
	int32_t charges = 0;
	std::string where = "general";
	std::string reason;
};

std::string ParseAddItem(const json& input, AddItemRequest& req)
{
	if (!input.is_object()) return "Check the character, item, charges and reason.";
	for (auto it = input.begin(); it != input.end(); ++it) {
		const auto& key = it.key();
		if (key != "character" && key != "item_id" && key != "charges" && key != "reason" && key != "where")
			return "Unknown inventory add field. Check the fields.";
	}
	int64_t character = 0, item_id = 0, charges = 0;
	if (!ReadInt(input, "character", 1, INT32_MAX, character)) return "Check the character.";
	if (!ReadInt(input, "item_id", 1, INT32_MAX, item_id)) return "Check the item ID.";
	if (!ReadInt(input, "charges", -1, hs::live::kPlayerInventoryMaxFiniteCharges, charges))
		return "Check charges (-1 for unlimited, or 0 to 32766).";
	const auto reason = StringField(input, "reason");
	if (!reason || !ReasonText(*reason)) return "Provide a reason of up to 200 bytes.";
	req.character = static_cast<uint32_t>(character);
	req.item_id = static_cast<uint32_t>(item_id);
	req.charges = static_cast<int32_t>(charges);
	if (input.contains("where")) {
		const auto where = StringField(input, "where");
		if (!where || (*where != "general" && *where != "bank")) return "Choose general inventory or personal bank.";
		req.where = *where;
	}
	req.reason = *reason;
	return {};
}
} // namespace

http::Response RepairKeysRead(WorkerContext& ctx, uint32_t character)
{
	if (!character || character > static_cast<uint32_t>(INT32_MAX))
		return Invalid("Check the character.");
	if (!ctx.connected) return KeysUnavailable();
	auto owner = ctx.db.QueryDatabase(fmt::format(
		"SELECT id FROM character_data WHERE id={} AND deleted_at IS NULL", character), false);
	if (!owner.Success()) return KeysUnavailable();
	if (!owner.RowCount()) return NotFound("Character not found.");
	auto rows = ctx.db.QueryDatabase(fmt::format(
		"SELECT id,item_id FROM keyring WHERE char_id={} ORDER BY id", character), false);
	if (!rows.Success()) return KeysUnavailable();
	struct KeyRow {
		uint32_t id = 0;
		uint32_t item_id = 0;
	};
	std::vector<KeyRow> keys;
	std::set<uint32_t> item_ids;
	for (auto row = rows.begin(); row != rows.end(); ++row) {
		int64_t id = 0, item_id = 0;
		if (!DbInt(row[0], id) || id < 0 || id > UINT32_MAX ||
		    !DbInt(row[1], item_id) || item_id < 0 || item_id > INT32_MAX)
			return KeysUnavailable();
		keys.push_back({static_cast<uint32_t>(id), static_cast<uint32_t>(item_id)});
		if (item_id > 0) item_ids.insert(static_cast<uint32_t>(item_id));
	}
	std::map<uint32_t, std::string> names;
	if (!item_ids.empty()) {
		if (!ctx.ContentReady()) return KeysUnavailable();
		std::string in_list;
		for (const uint32_t id : item_ids) {
			if (!in_list.empty()) in_list += ',';
			in_list += std::to_string(id);
		}
		auto items = ctx.Content().QueryDatabase(fmt::format(
			"SELECT id,Name FROM items WHERE id IN ({})", in_list), false);
		if (!items.Success()) return KeysUnavailable();
		for (auto row = items.begin(); row != items.end(); ++row) {
			int64_t id = 0;
			if (!DbInt(row[0], id) || id < 1 || id > INT32_MAX) continue;
			names[static_cast<uint32_t>(id)] = row[1] ? row[1] : "";
		}
	}
	json list = json::array();
	for (const auto& k : keys) {
		const auto it = names.find(k.item_id);
		list.push_back({{"id", k.id}, {"item_id", k.item_id}, {"name", it != names.end() ? it->second : ""}});
	}
	return Ok({{"character", character}, {"keys", std::move(list)}});
}

http::Response RepairKeys(WorkerContext& ctx, const json& input, hs::audit::Entry entry,
	uint32_t holder_dead_s, bool online_in_world)
{
	if (!ctx.connected || !ctx.store) return KeysUnavailable();
	KeyRequest req;
	const std::string error = ParseKeys(input, req);
	const bool parsed = error.empty();
	ContentItem item;
	if (parsed) {
		entry.action = req.add ? "repair.keys.add" : "repair.keys.remove";
		entry.target_key = std::to_string(req.character);
		entry.message = fmt::format("character {} {} key {}: {}",
			req.character, req.add ? "add" : "remove", req.item_id, req.reason);
		if (req.add) {
			// Read content before starting the player transaction (docs/server/databases.md).
			item = ReadContentItem(ctx, req.item_id, false);
		}
	}
	if (!ctx.db.TransactionBeginStrict().Success()) return KeysUnavailable();
	const auto change = [&]() -> Response {
		if (!Transactional(ctx.db, "character_data") || !Transactional(ctx.db, "keyring"))
			return KeysUnavailable();
		if (!parsed) return Invalid(error);
		if (req.add) {
			if (!item.readable) return KeysUnavailable();
			if (item.retired)
				return Response::Error(400, "invalid_item", "That item has been retired and cannot be added to a keyring.");
			if (!item.found) return NotFound("Item not found.");
		}
		if (auto refused = LockCharacter(ctx, req.character, KeysUnavailable())) return *refused;
		if (auto refused = RefuseOnline(ctx, req.character, holder_dead_s, online_in_world, "changing items or keys"))
			return *refused;
		auto existing = ctx.db.QueryDatabase(fmt::format(
			"SELECT id FROM keyring WHERE char_id={} AND item_id={} ORDER BY id FOR UPDATE",
			req.character, req.item_id), false);
		if (!existing.Success()) return KeysUnavailable();
		if (req.add) {
			if (existing.RowCount() > 0)
				return Conflict("That character already has that item on their keyring.");
			auto inserted = ctx.db.QueryDatabase(fmt::format(
				"INSERT INTO keyring(char_id,item_id) VALUES({},{})",
				req.character, req.item_id), false);
			if (!inserted.Success()) {
				const bool duplicate = inserted.ErrorNumber() == 1062 ||
					inserted.ErrorMessage().find("Duplicate entry") != std::string::npos;
				if (duplicate) return Conflict("That character already has that item on their keyring.");
				return KeysUnavailable();
			}
			if (inserted.RowsAffected() != 1) return KeysUnavailable();
			const uint64_t keyring_id = inserted.LastInsertedID();
			entry.after = Dump({{"character", req.character}, {"item_id", req.item_id}, {"keyring_id", keyring_id}});
			const std::string label = item.name.empty()
				? fmt::format("item #{}", req.item_id)
				: fmt::format("item #{} ({})", req.item_id, item.name);
			return Ok({{"message", fmt::format("Added {} to character #{}'s keyring.", label, req.character)},
				{"character", req.character}, {"action", "add"}, {"item_id", req.item_id}});
		}
		if (existing.RowCount() == 0)
			return NotFound("That item is not on the character's keyring.");
		json removed_ids = json::array();
		for (auto row = existing.begin(); row != existing.end(); ++row) {
			int64_t id = 0;
			if (!DbInt(row[0], id) || id < 0) return KeysUnavailable();
			removed_ids.push_back(id);
		}
		auto deleted = ctx.db.QueryDatabase(fmt::format(
			"DELETE FROM keyring WHERE char_id={} AND item_id={}",
			req.character, req.item_id), false);
		if (!deleted.Success() || deleted.RowsAffected() != existing.RowCount())
			return KeysUnavailable();
		entry.before = Dump({{"character", req.character}, {"item_id", req.item_id}, {"ids", removed_ids}});
		return Ok({{"message", fmt::format("Removed item #{} from character #{}'s keyring.", req.item_id, req.character)},
			{"character", req.character}, {"action", "remove"}, {"item_id", req.item_id}});
	};
	auto response = change();
	if (response.status != 200) {
		ctx.db.TransactionRollbackStrict();
		entry.result = response.status >= 500 ? "failed" : "denied";
		entry.before.reset();
		entry.after.reset();
		if (!ctx.store->WriteAudit(entry)) return KeysUnavailable();
		return response;
	}
	if (!ctx.store->WriteAudit(entry)) {
		ctx.db.TransactionRollbackStrict();
		return KeysUnavailable();
	}
	if (!ctx.db.TransactionCommitStrict().Success()) return KeysUnavailable();
	return response;
}

http::Response RepairItemRemove(WorkerContext& ctx, const json& input, hs::audit::Entry entry,
	uint32_t holder_dead_s, bool online_in_world)
{
	if (!ctx.connected || !ctx.store) return ItemsUnavailable();
	RemoveItemRequest req;
	const std::string error = ParseRemoveItem(input, req);
	const bool parsed = error.empty();
	if (parsed) {
		entry.target_key = std::to_string(req.character);
		entry.message = fmt::format("character {} remove slot {} item {}: {}",
			req.character, req.slot, req.expected_item_id, req.reason);
	}
	if (!ctx.db.TransactionBeginStrict().Success()) return ItemsUnavailable();
	const auto change = [&]() -> Response {
		if (!Transactional(ctx.db, "character_data") || !Transactional(ctx.db, "inventory"))
			return ItemsUnavailable();
		if (!parsed) return Invalid(error);
		if (auto refused = LockCharacter(ctx, req.character, ItemsUnavailable())) return *refused;
		if (auto refused = RefuseOnline(ctx, req.character, holder_dead_s, online_in_world, "changing items or keys"))
			return *refused;
		auto found = ctx.db.QueryDatabase(fmt::format(
			"SELECT character_id,slot_id,item_id,charges,color,augment_one,augment_two,augment_three,"
			"augment_four,augment_five,augment_six,instnodrop,custom_data,ornament_icon,ornament_idfile,"
			"ornament_hero_model,guid FROM inventory WHERE character_id={} AND slot_id={} FOR UPDATE",
			req.character, req.slot), false);
		if (!found.Success()) return ItemsUnavailable();
		if (!found.RowCount())
			return Conflict("That inventory slot is empty or changed. Refresh before removing.");
		if (found.RowCount() != 1) return ItemsUnavailable();
		auto row = found.begin();
		int64_t char_id = 0, slot_id = 0, item_id = 0, charges = 0, color = 0;
		int64_t aug1 = 0, aug2 = 0, aug3 = 0, aug4 = 0, aug5 = 0, aug6 = 0;
		int64_t instnodrop = 0, ornament_icon = 0, ornament_idfile = 0, ornament_hero_model = 0;
		uint64_t guid = 0;
		if (!DbInt(row[0], char_id) || !DbInt(row[1], slot_id) || !DbInt(row[2], item_id) ||
		    !DbInt(row[3], charges) || !DbInt(row[4], color) ||
		    !DbInt(row[5], aug1) || !DbInt(row[6], aug2) || !DbInt(row[7], aug3) ||
		    !DbInt(row[8], aug4) || !DbInt(row[9], aug5) || !DbInt(row[10], aug6) ||
		    !DbInt(row[11], instnodrop) || !DbInt(row[13], ornament_icon) ||
		    !DbInt(row[14], ornament_idfile) || !DbInt(row[15], ornament_hero_model) ||
		    !DbUint64(row[16], guid))
			return ItemsUnavailable();
		if (item_id != static_cast<int64_t>(req.expected_item_id))
			return Conflict("That inventory slot holds a different item now. Refresh before removing.");
		if (const auto range = BagContentRange(req.slot)) {
			auto children = ctx.db.QueryDatabase(fmt::format(
				"SELECT slot_id FROM inventory WHERE character_id={} AND slot_id BETWEEN {} AND {} LIMIT 1 FOR UPDATE",
				req.character, range->first, range->second), false);
			if (!children.Success()) return ItemsUnavailable();
			if (children.RowCount() > 0)
				return Conflict("That bag still has items inside it. Remove its contents first.");
		}
		const std::string custom_data = row[12] ? row[12] : "";
		entry.before = Dump({
			{"character_id", char_id}, {"slot_id", slot_id}, {"item_id", item_id},
			{"charges", charges}, {"color", color},
			{"augment_one", aug1}, {"augment_two", aug2}, {"augment_three", aug3},
			{"augment_four", aug4}, {"augment_five", aug5}, {"augment_six", aug6},
			{"instnodrop", instnodrop}, {"custom_data", custom_data},
			{"ornament_icon", ornament_icon}, {"ornament_idfile", ornament_idfile},
			{"ornament_hero_model", ornament_hero_model}, {"guid", guid},
		});
		auto deleted = ctx.db.QueryDatabase(fmt::format(
			"DELETE FROM inventory WHERE character_id={} AND slot_id={} AND item_id={}",
			req.character, req.slot, req.expected_item_id), false);
		if (!deleted.Success() || deleted.RowsAffected() != 1) return ItemsUnavailable();
		return Ok({{"message", fmt::format("Removed item #{} from slot {} of character #{}.",
			req.expected_item_id, req.slot, req.character)},
			{"character", req.character}, {"slot", req.slot}, {"item_id", req.expected_item_id}});
	};
	auto response = change();
	if (response.status != 200) {
		ctx.db.TransactionRollbackStrict();
		entry.result = response.status >= 500 ? "failed" : "denied";
		entry.before.reset();
		entry.after.reset();
		if (!ctx.store->WriteAudit(entry)) return ItemsUnavailable();
		return response;
	}
	if (!ctx.store->WriteAudit(entry)) {
		ctx.db.TransactionRollbackStrict();
		return ItemsUnavailable();
	}
	if (!ctx.db.TransactionCommitStrict().Success()) return ItemsUnavailable();
	return response;
}

http::Response RepairItemAdd(WorkerContext& ctx, const json& input, hs::audit::Entry entry,
	uint32_t holder_dead_s, bool online_in_world)
{
	if (!ctx.connected || !ctx.store) return ItemsUnavailable();
	AddItemRequest req;
	const std::string error = ParseAddItem(input, req);
	const bool parsed = error.empty();
	ContentItem item;
	if (parsed) {
		entry.target_key = std::to_string(req.character);
		entry.message = fmt::format("character {} add item {} charges {} to {}: {}",
			req.character, req.item_id, req.charges, req.where, req.reason);
		// Content is read before starting the player transaction (docs/server/databases.md).
		item = ReadContentItem(ctx, req.item_id, true);
	}
	if (!ctx.db.TransactionBeginStrict().Success()) return ItemsUnavailable();
	const auto change = [&]() -> Response {
		if (!Transactional(ctx.db, "character_data") || !Transactional(ctx.db, "inventory"))
			return ItemsUnavailable();
		if (!parsed) return Invalid(error);
		if (!item.readable) return ItemsUnavailable();
		if (item.retired)
			return Response::Error(400, "invalid_item", "That item has been retired and cannot be added.");
		if (!item.found) return NotFound("Item not found.");
		if (item.stackable != 0) {
			if (item.stacksize < 1) return ItemsUnavailable();
			if (req.charges < 1 || req.charges > item.stacksize)
				return Invalid(fmt::format("That item stacks from 1 to {}. Check charges.", item.stacksize));
		} else if (item.maxcharges == -1) {
			if (req.charges != -1)
				return Invalid("That item has unlimited charges; use -1.");
		} else if (item.maxcharges == 0) {
			if (req.charges != 0 && req.charges != 1)
				return Invalid("That item is not stackable or charged; use 0 or 1.");
		} else if (item.maxcharges > 0 && item.maxcharges <= hs::live::kPlayerInventoryMaxFiniteCharges) {
			if (req.charges < 0 || req.charges > item.maxcharges)
				return Invalid(fmt::format("That item holds 0 to {} charges. Check charges.", item.maxcharges));
		} else {
			return ItemsUnavailable();
		}
		if (auto refused = LockCharacter(ctx, req.character, ItemsUnavailable())) return *refused;
		if (auto refused = RefuseOnline(ctx, req.character, holder_dead_s, online_in_world, "changing items or keys"))
			return *refused;
		auto rows = ctx.db.QueryDatabase(fmt::format(
			"SELECT slot_id,item_id,augment_one,augment_two,augment_three,augment_four,augment_five,"
			"augment_six FROM inventory WHERE character_id={} FOR UPDATE", req.character), false);
		if (!rows.Success()) return ItemsUnavailable();
		std::unordered_set<int64_t> used_slots;
		for (auto row = rows.begin(); row != rows.end(); ++row) {
			int64_t slot_id = 0, item_id = 0;
			if (!DbInt(row[0], slot_id) || !DbInt(row[1], item_id))
				return ItemsUnavailable();
			used_slots.insert(slot_id);
			if (!item.lore_conflict_ids.empty()) {
				if (item_id > 0 && item.lore_conflict_ids.contains(static_cast<uint32_t>(item_id)))
					return Conflict("That character already owns that lore item.");
				for (int col = 2; col <= 7; ++col) {
					int64_t aug_id = 0;
					if (!DbInt(row[col], aug_id)) return ItemsUnavailable();
					if (aug_id > 0 && item.lore_conflict_ids.contains(static_cast<uint32_t>(aug_id)))
						return Conflict("That character already owns that lore item.");
				}
			}
		}
		// Choose a top-level personal slot, including protection against orphaned bag contents.
		const bool bank = req.where == "bank";
		const int16_t begin = bank ? EQ::invslot::BANK_BEGIN : EQ::invslot::GENERAL_BEGIN;
		const int16_t end = bank ? EQ::invslot::BANK_END : EQ::invslot::GENERAL_END;
		int16_t free_slot = EQ::invslot::SLOT_INVALID;
		for (int16_t s = begin; s <= end; ++s) {
			const auto range = BagContentRange(s);
			if (!used_slots.contains(s) && (!range || std::none_of(used_slots.begin(), used_slots.end(),
				[&](int64_t used) { return used >= range->first && used <= range->second; }))) {
				free_slot = s;
				break;
			}
		}
		if (free_slot == EQ::invslot::SLOT_INVALID)
			return Conflict(bank ? "No free personal bank slot is available." : "No free general inventory slot is available.");
		// The serial number (guid) stays 0: SharedDatabase::GetInventory gives every loaded item a new one and
		// writes it back (common/shareddb.cpp).
		// SharedDatabase::UpdateInventorySlot (common/shareddb.cpp) stores negative charges (-1 = unlimited)
		// as int16 max (32767) and GetInventory restores 32767 back to -1.
		const uint16_t stored_charges = req.charges >= 0
			? static_cast<uint16_t>(req.charges)
			: static_cast<uint16_t>(std::numeric_limits<int16_t>::max());
		// EQ::ItemInstance initializes m_color to item->Color for ItemClassCommon, 0 otherwise (common/item_instance.cpp).
		const uint32_t stored_color = item.itemclass == EQ::item::ItemClassCommon ? item.color : 0;
		auto inserted = ctx.db.QueryDatabase(fmt::format(
			"INSERT INTO inventory(character_id,slot_id,item_id,charges,color,augment_one,augment_two,"
			"augment_three,augment_four,augment_five,augment_six,instnodrop,custom_data,ornament_icon,"
			"ornament_idfile,ornament_hero_model,guid) VALUES({},{},{},{},{},0,0,0,0,0,0,0,'',0,0,0,0)",
			req.character, free_slot, req.item_id, stored_charges, stored_color), false);
		if (!inserted.Success()) {
			const bool duplicate = inserted.ErrorNumber() == 1062 ||
				inserted.ErrorMessage().find("Duplicate entry") != std::string::npos;
			if (duplicate) return Conflict("That inventory slot was just taken. Try again.");
			return ItemsUnavailable();
		}
		if (inserted.RowsAffected() != 1) return ItemsUnavailable();
		entry.after = Dump({{"character", req.character}, {"slot", free_slot}, {"item_id", req.item_id},
			{"charges", req.charges}, {"stored_charges", stored_charges}, {"color", stored_color}});
		entry.message = fmt::format("character {} add slot {} item {} charges {}: {}",
			req.character, free_slot, req.item_id, req.charges, req.reason);
		const std::string label = item.name.empty()
			? fmt::format("item #{}", req.item_id)
			: fmt::format("item #{} ({})", req.item_id, item.name);
		return Ok({{"message", fmt::format("Added {} to slot {} of character #{}.", label, free_slot, req.character)},
			{"character", req.character}, {"slot", free_slot}, {"item_id", req.item_id},
			{"charges", req.charges}});
	};
	auto response = change();
	if (response.status != 200) {
		ctx.db.TransactionRollbackStrict();
		entry.result = response.status >= 500 ? "failed" : "denied";
		entry.before.reset();
		entry.after.reset();
		if (!ctx.store->WriteAudit(entry)) return ItemsUnavailable();
		return response;
	}
	if (!ctx.store->WriteAudit(entry)) {
		ctx.db.TransactionRollbackStrict();
		return ItemsUnavailable();
	}
	if (!ctx.db.TransactionCommitStrict().Success()) return ItemsUnavailable();
	return response;
}

namespace {
constexpr const char* inventory_columns[] = {
	"character_id", "slot_id", "item_id", "charges", "color", "augment_one", "augment_two",
	"augment_three", "augment_four", "augment_five", "augment_six", "instnodrop", "custom_data",
	"ornament_icon", "ornament_idfile", "ornament_hero_model", "guid"
};

json InventoryRows(WorkerContext& ctx, uint32_t character, int slot, bool lock)
{
	std::string query = "SELECT ";
	for (const auto* column : inventory_columns) {
		if (query != "SELECT ") query += ',';
		query += column;
	}
	query += fmt::format(" FROM inventory WHERE character_id={}", character);
	if (slot >= 0) query += fmt::format(" AND slot_id={}", slot);
	query += " ORDER BY slot_id";
	if (lock) query += " FOR UPDATE";
	auto stmt = ctx.db.Prepare(query);
	auto opts = stmt.GetOptions();
	opts.sensitive = opts.buffer_results = true;
	stmt.SetOptions(opts);
	stmt.Execute();
	json rows = json::array();
	while (auto row = stmt.Fetch()) {
		json item = json::object();
		for (size_t i = 0; i < std::size(inventory_columns); ++i) {
			auto value = row.GetStr(i);
			item[inventory_columns[i]] = value ? json(*value) : json(nullptr);
		}
		rows.push_back(std::move(item));
	}
	return rows;
}

Response FinishRepair(WorkerContext& ctx, hs::audit::Entry& entry, Response response, Response unavailable = ItemsUnavailable())
{
	if (response.status != 200) {
		ctx.db.TransactionRollbackStrict();
		entry.result = response.status >= 500 ? "failed" : "denied";
		entry.before.reset();
		entry.after.reset();
		if (!ctx.store->WriteAudit(entry)) return unavailable;
		return response;
	}
	if (!ctx.store->WriteAudit(entry)) {
		ctx.db.TransactionRollbackStrict();
		return unavailable;
	}
	if (!ctx.db.TransactionCommitStrict().Success()) return unavailable;
	return response;
}

struct AugmentDefinition {
	int64_t type = 0, restriction = 0, mask = 0, wear = 0, evolving = 0;
	std::array<int64_t, 6> sockets{}, visible{};
};

bool ReadAugmentDefinition(WorkerContext& ctx, uint32_t id, AugmentDefinition& definition)
{
	auto result = ctx.Content().QueryDatabase(fmt::format(
		"SELECT itemtype,augrestrict,augtype,slots,evoitem,"
		"augslot1type,augslot2type,augslot3type,augslot4type,augslot5type,augslot6type,"
		"augslot1visible,augslot2visible,augslot3visible,augslot4visible,augslot5visible,augslot6visible"
		" FROM items WHERE id={}", id), false);
	if (!result.Success() || result.RowCount() != 1) return false;
	auto row = result.begin();
	if (!DbInt(row[0], definition.type) || !DbInt(row[1], definition.restriction) ||
	    !DbInt(row[2], definition.mask) || !DbInt(row[3], definition.wear) ||
	    !DbInt(row[4], definition.evolving)) return false;
	for (int i = 0; i < 6; ++i) {
		if (!DbInt(row[5+i], definition.sockets[i]) || !DbInt(row[11+i], definition.visible[i])) return false;
	}
	return true;
}

} // namespace

http::Response RepairItemsRead(WorkerContext& ctx, uint32_t character, int slot)
{
	if (!ctx.connected) return ItemsUnavailable();
	if (!character || character > INT32_MAX || slot < -1 || slot > INT16_MAX) return Invalid("Check the character and slot.");
	try {
		auto owner = ctx.db.QueryDatabase(fmt::format(
			"SELECT id FROM character_data WHERE id={} AND deleted_at IS NULL", character), false);
		if (!owner.Success()) return ItemsUnavailable();
		if (!owner.RowCount()) return NotFound("Character not found.");
		return Ok({{"rows", InventoryRows(ctx, character, slot, false)}});
	} catch (...) { return ItemsUnavailable(); }
}

http::Response RepairItemEdit(WorkerContext& ctx, const json& input, hs::audit::Entry entry,
	uint32_t holder_dead_s, bool online_in_world)
{
	if (!ctx.connected || !ctx.store) return ItemsUnavailable();
	int64_t character = 0, slot = 0, item_id = 0, charges = 0;
	std::array<int64_t, 6> augment_ids{};
	ContentItem item;
	AugmentDefinition base;
	std::array<ContentItem, 6> augments;
	std::array<AugmentDefinition, 6> definitions;
	bool set_charges = false, set_augments = false, content_ok = false, evolving_augment = false;
	const auto reason = StringField(input, "reason").value_or("");
	const auto parse = [&]() {
		if (!input.is_object() || input.size() != 5 || !ReadInt(input, "character", 1, INT32_MAX, character) ||
		    !ReadInt(input, "slot", 0, INT16_MAX, slot) || !ReasonText(reason) ||
		    !input.contains("expected") || !input["expected"].is_object() ||
		    !input.contains("change") || !input["change"].is_object()) return false;
		const auto& old = input["expected"];
		if (!old.contains("item_id") || !old["item_id"].is_string() ||
		    !DbInt(old["item_id"].get_ref<const std::string&>().c_str(), item_id) || item_id < 1 || item_id > INT32_MAX) return false;
		const auto& change = input["change"];
		set_charges = change.contains("charges");
		set_augments = change.contains("augments");
		if (change.empty() || change.size() != size_t(set_charges) + size_t(set_augments)) return false;
		if (set_charges && !ReadInt(change, "charges", -1, hs::live::kPlayerInventoryMaxFiniteCharges, charges)) return false;
		if (set_augments) {
			if (!change["augments"].is_array() || change["augments"].size() != 6) return false;
			for (size_t i = 0; i < 6; ++i)
				if (!ReadInt(json{{"id", change["augments"][i]}}, "id", 0, INT32_MAX, augment_ids[i])) return false;
		}
		return true;
	};
	const bool parsed = parse();
	if (parsed) {
		entry.target_key = std::to_string(character);
		entry.message = fmt::format("Edit slot {}. Removed or replaced augments are destroyed. {}", slot, reason);
		item = ReadContentItem(ctx, static_cast<uint32_t>(item_id), true);
		if (item.readable && item.found) {
			content_ok = ReadAugmentDefinition(ctx, static_cast<uint32_t>(item_id), base);
			if (set_augments) for (size_t i = 0; i < 6; ++i) {
				const auto& old_id = input["expected"].value(inventory_columns[5+i], json(nullptr));
				int64_t previous = 0;
				if (!old_id.is_string() || !DbInt(old_id.get_ref<const std::string&>().c_str(), previous) ||
				    previous < 0 || previous > INT32_MAX) {
					content_ok = false;
				} else if (previous && previous != augment_ids[i]) {
					AugmentDefinition removed;
					const auto old_item = ReadContentItem(ctx, static_cast<uint32_t>(previous), false);
					if (!old_item.readable) content_ok = false;
					if (old_item.found) {
						if (!ReadAugmentDefinition(ctx, static_cast<uint32_t>(previous), removed)) content_ok = false;
						evolving_augment |= removed.evolving != 0;
					}
				}
				if (!augment_ids[i]) continue;
				augments[i] = ReadContentItem(ctx, static_cast<uint32_t>(augment_ids[i]), true);
				if (augments[i].readable && augments[i].found)
					content_ok &= ReadAugmentDefinition(ctx, static_cast<uint32_t>(augment_ids[i]), definitions[i]);
			}
		}
	}
	if (!ctx.db.TransactionBeginStrict().Success()) return ItemsUnavailable();
	const auto change = [&]() -> Response {
		if (!Transactional(ctx.db, "character_data") || !Transactional(ctx.db, "inventory")) return ItemsUnavailable();
		if (!parsed) return Invalid("Check character, slot, expected row, charges, augments and reason.");
		if (auto refused = LockCharacter(ctx, static_cast<uint32_t>(character), ItemsUnavailable())) return *refused;
		if (auto refused = RefuseOnline(ctx, static_cast<uint32_t>(character), holder_dead_s, online_in_world, "editing inventory")) return *refused;
		auto rows = InventoryRows(ctx, static_cast<uint32_t>(character), -1, true);
		auto found = std::find_if(rows.begin(), rows.end(), [&](const json& row) { return row["slot_id"] == std::to_string(slot); });
		if (found == rows.end() || *found != input["expected"]) return Conflict("Inventory changed. Refresh before editing.");
		if (!item.readable) return ItemsUnavailable();
		if (!item.found || item.retired) return Invalid("Missing or retired item.");
		if (!content_ok) return ItemsUnavailable();
		if (item.itemclass == EQ::item::ItemClassBag || base.evolving || evolving_augment ||
		    (!(*found)["custom_data"].is_null() && (*found)["custom_data"] != ""))
			return Invalid("Containers, evolving items and items with custom data cannot be edited.");
		json after = *found;
		if (set_charges) {
			if (item.stackable) {
				if (charges < 1 || charges > item.stacksize) return Invalid("Charges exceed stack limits.");
			} else if (item.maxcharges == -1) {
				if (charges != -1) return Invalid("Unlimited item requires -1 charges.");
			} else if (item.maxcharges <= 0 || item.maxcharges > hs::live::kPlayerInventoryMaxFiniteCharges || charges < 0 || charges > item.maxcharges) {
				return Invalid("Charges exceed item limits or item has no charges.");
			}
			after["charges"] = std::to_string(charges == -1 ? 32767 : charges);
		}
		if (set_augments) {
			if (item.itemclass != EQ::item::ItemClassCommon) return Invalid("Only common items have augment sockets.");
			for (size_t i = 0; i < 6; ++i) {
				const auto& aug = augments[i];
				const auto& def = definitions[i];
				const auto id = augment_ids[i];
				after[inventory_columns[5+i]] = std::to_string(id);
				if (!id) continue;
				if (!aug.readable) return ItemsUnavailable();
				if (!aug.found || aug.retired || def.evolving || !def.mask || base.sockets[i] < 1 || base.sockets[i] > 32 ||
				    !EQ::item::AugmentTypeFitsSocket(static_cast<uint32_t>(def.mask), static_cast<uint8_t>(base.sockets[i]),
						base.visible[i] != 0, RuleB(Items, AugmentItemAllowInvisibleAugments)) ||
				    !EQ::item::AugmentWearSlotsOverlap(static_cast<uint32_t>(base.wear), static_cast<uint32_t>(def.wear)) ||
				    EQ::item::IsAugmentRestricted(static_cast<uint8_t>(base.type), static_cast<uint32_t>(def.restriction)))
					return Invalid("Augment does not fit this socket or item.");
				if (!RuleB(Inventory, AllowMultipleOfSameAugment) &&
				    std::find(augment_ids.begin(), augment_ids.begin()+i, id) != augment_ids.begin()+i)
					return Invalid("Duplicate augment in the same item.");
			}
			for (size_t i = 0; i < 6; ++i) {
				const auto& lore = augments[i].lore_conflict_ids;
				if (lore.empty()) continue;
				for (const auto& row : rows) {
					const bool current = row["slot_id"] == std::to_string(slot);
					for (size_t column = 2; column <= 10; ++column) {
						if (column == 3 || column == 4 || (current && column == 5+i)) continue;
						const auto& value = (current ? after : row)[inventory_columns[column]];
						int64_t id = 0;
						if (!value.is_string() || !DbInt(value.get_ref<const std::string&>().c_str(), id)) return ItemsUnavailable();
						if (lore.contains(static_cast<uint32_t>(id))) return Conflict("Character already owns a conflicting lore item.");
					}
				}
			}
		}
		if (after == *found) return Invalid("No inventory changes.");
		std::string assignments;
		if (set_charges) assignments = "charges=" + after["charges"].get<std::string>();
		if (set_augments) for (size_t i = 0; i < 6; ++i) {
			if (!assignments.empty()) assignments += ',';
			assignments += fmt::format("{}={}", inventory_columns[5+i], augment_ids[i]);
		}
		// All assigned values are canonical integers read from the database or validated above.
		auto updated = ctx.db.QueryDatabase(fmt::format("UPDATE inventory SET {} WHERE character_id={} AND slot_id={}",
			assignments, character, slot), false);
		if (!updated.Success() || updated.RowsAffected() != 1) return ItemsUnavailable();
		entry.before = Dump(*found);
		entry.after = Dump(after);
		return Ok({{"message", set_augments ? "Inventory item updated. Removed or replaced augments were destroyed." :
			"Inventory item updated."}});
	};
	Response response = ItemsUnavailable();
	try { response = change(); } catch (...) {}
	return FinishRepair(ctx, entry, std::move(response));
}

namespace {
constexpr const char* bucket_scope = " AND account_id=0 AND npc_id=0 AND bot_id=0 AND zone_id=0 AND instance_id=0";

json ProgressRows(WorkerContext& ctx, bool globals, const std::string& where, bool lock)
{
	auto stmt = ctx.db.Prepare(std::string(globals
		? "SELECT name AS `key`,npcid,zoneid,`value`,expdate AS expires FROM quest_globals WHERE "
		: "SELECT `key`,id,`value`,expires FROM data_buckets WHERE ") + where + (lock ? " FOR UPDATE" : ""));
	auto opts = stmt.GetOptions();
	opts.sensitive = opts.buffer_results = true;
	stmt.SetOptions(opts);
	stmt.Execute();
	json rows = json::array();
	while (auto row = stmt.Fetch()) {
		json entry = json::object();
		for (const auto* field : {"key", "value", "expires"}) {
			auto value = row.GetStr(field);
			entry[field] = value ? json(*value) : json(nullptr);
		}
		if (globals) {
			entry["npcid"] = row.GetStr("npcid").value_or("");
			entry["zoneid"] = row.GetStr("zoneid").value_or("");
		} else {
			entry["id"] = row.GetStr("id").value_or("");
		}
		rows.push_back(std::move(entry));
	}
	return rows;
}
} // namespace

http::Response RepairProgressRead(WorkerContext& ctx, uint32_t character)
{
	if (!ctx.connected) return ProgressUnavailable();
	if (!character || character > INT32_MAX) return Invalid("Check the character.");
	try {
		auto owner = ctx.db.QueryDatabase(fmt::format(
			"SELECT id FROM character_data WHERE id={} AND deleted_at IS NULL", character), false);
		if (!owner.Success()) return ProgressUnavailable();
		if (!owner.RowCount()) return NotFound("Character not found.");
		return Ok({{"buckets", ProgressRows(ctx, false, fmt::format("character_id={}{}", character, bucket_scope), false)},
			{"globals", ProgressRows(ctx, true, fmt::format("charid={}", character), false)}});
	} catch (...) { return ProgressUnavailable(); }
}

http::Response RepairProgress(WorkerContext& ctx, const json& input, hs::audit::Entry entry,
	bool globals, bool remove, uint32_t holder_dead_s, bool online_in_world)
{
	if (!ctx.connected || !ctx.store) return ProgressUnavailable();
	if (!ctx.db.TransactionBeginStrict().Success()) return ProgressUnavailable();
	const auto change = [&]() -> Response {
		int64_t character = 0, npc = 0, zone = 0;
		if (!input.is_object() || input.size() != size_t(4 + (globals ? 2 : 0) + (remove ? 0 : 2)) ||
		    !ReadInt(input, "character", 1, INT32_MAX, character) || !input.contains("expected"))
			return Invalid("Choose one character's own quest progress row.");
		const auto reason = StringField(input, "reason").value_or("");
		const auto key = StringField(input, "key").value_or("");
		if (!ReasonText(reason) || key.empty() || (!globals && key.size() > 100) ||
		    key.find('\0') != std::string::npos)
			return Invalid("Check key and reason.");
		if (globals && (!ReadInt(input, "npcid", 0, INT32_MAX, npc) || !ReadInt(input, "zoneid", 0, INT32_MAX, zone)))
			return Invalid("Check the quest global NPC and zone.");
		entry.target_key = std::to_string(character);
		entry.message = reason;
		const std::string table = globals ? "quest_globals" : "data_buckets";
		if (!Transactional(ctx.db, "character_data") || !Transactional(ctx.db, table)) return ProgressUnavailable();
		int64_t value_limit = 65535;
		if (globals) {
			// The legacy quest_globals schema comes from the installed player database.
			const auto& schema = hs::db::Schema(hs::db::TableRole(table));
			const auto target = schema.empty() ? std::string("DATABASE()") : "'" + ctx.db.Escape(schema) + "'";
			auto columns = ctx.db.QueryDatabase(
				"SELECT COLUMN_NAME,CASE WHEN DATA_TYPE IN ('char','varchar') THEN CHARACTER_MAXIMUM_LENGTH "
				"ELSE CHARACTER_OCTET_LENGTH END FROM information_schema.COLUMNS WHERE TABLE_SCHEMA=" + target +
				" AND TABLE_NAME='quest_globals' AND COLUMN_NAME IN ('name','value')", false);
			if (!columns.Success() || columns.RowCount() != 2) return ProgressUnavailable();
			int64_t key_limit = 0;
			value_limit = 0;
			for (auto row = columns.begin(); row != columns.end(); ++row) {
				if (!row[0] || !DbInt(row[1], std::string_view(row[0]) == "name" ? key_limit : value_limit))
					return ProgressUnavailable();
			}
			if (key_limit <= 0 || value_limit <= 0) return ProgressUnavailable();
			if (key.size() > static_cast<size_t>(key_limit)) return Invalid("Key exceeds column byte limit.");
		}
		if (auto refused = LockCharacter(ctx, static_cast<uint32_t>(character), ProgressUnavailable())) return *refused;
		// Client destruction clears its cached character buckets (zone/client.cpp).
		// Offline ownership is necessary before changing saved quest progress.
		if (auto refused = RefuseOnline(ctx, static_cast<uint32_t>(character), holder_dead_s, online_in_world, "editing quest progress")) return *refused;
		const auto& expected = input["expected"];
		if (!expected.is_null() && !expected.is_object()) return Invalid("Check the expected row.");
		const std::string quoted_key = "'" + ctx.db.Escape(key) + "'";
		const std::string where = globals
			? fmt::format("charid={} AND npcid={} AND zoneid={} AND name={}", character, npc, zone, quoted_key)
			: fmt::format("character_id={}{} AND `key`={}", character, bucket_scope, quoted_key);
		if (!globals && !expected.is_null()) {
			uint64_t id = 0;
			if (!expected.contains("id") || !expected["id"].is_string() ||
			    !DbUint64(expected["id"].get_ref<const std::string&>().c_str(), id) || !id)
				return Invalid("Check bucket ID.");
			auto scope = ctx.db.QueryDatabase(fmt::format(
				"SELECT id FROM data_buckets WHERE id={} AND character_id={}{} FOR UPDATE", id, character, bucket_scope), false);
			if (!scope.Success()) return ProgressUnavailable();
			if (!scope.RowCount()) return Conflict("Bucket is missing or outside this character's own scope.");
		}
		auto rows = ProgressRows(ctx, globals, where, true);
		if (rows.size() > 1 || (expected.is_null() ? !rows.empty() : rows.size() != 1 || rows[0] != expected))
			return Conflict("Quest progress changed. Refresh before retrying.");
		if (!rows.empty() && rows[0]["key"] != key) return Conflict("Key spelling differs. Refresh before retrying.");
		const auto metadata = [](const json& row) {
			json data = {{"key", row["key"]}, {"expires", row["expires"]}, {"bytes", row["value"].is_string() ? row["value"].get_ref<const std::string&>().size() : 0}};
			if (row.contains("id")) data["id"] = row["id"];
			else {
				data["npcid"] = row["npcid"];
				data["zoneid"] = row["zoneid"];
			}
			return Dump(data);
		};
		if (!rows.empty()) entry.before = metadata(rows[0]);
		if (remove) {
			if (rows.empty()) return Conflict("Quest progress row is missing.");
			auto deleted = ctx.db.QueryDatabase("DELETE FROM " + table + " WHERE " + where, false);
			if (!deleted.Success() || deleted.RowsAffected() != 1) return ProgressUnavailable();
		} else {
			if (!input.contains("value") || !input["value"].is_string() || !input.contains("expires"))
				return Invalid("Check value and expiry.");
			const auto& value = input["value"].get_ref<const std::string&>();
			if (value.size() > static_cast<size_t>(value_limit)) return Invalid("Value exceeds column byte limit.");
			std::string expiry = "NULL";
			if (!globals || !input["expires"].is_null()) {
				if (!input["expires"].is_string()) return Invalid("Expiry must be a Unix time or permanent.");
				int64_t timestamp = 0;
				const auto& raw = input["expires"].get_ref<const std::string&>();
				if (!DbInt(raw.c_str(), timestamp) || std::to_string(timestamp) != raw ||
				    timestamp < 0 || timestamp > (globals ? int64_t(INT32_MAX) : int64_t(UINT32_MAX)) ||
				    (timestamp != 0 && timestamp <= std::time(nullptr)))
					return Invalid("Expiry must be permanent or a future Unix time.");
				expiry = raw;
			}
			const auto& expiry_column = globals ? "expdate" : "expires";
			// Sensitive values use prepared parameters, including embedded zero bytes.
			std::string query;
			if (!rows.empty()) {
				query = fmt::format("UPDATE {} SET `value`=?, {}={} WHERE {}", table, expiry_column, expiry, where);
			} else if (globals) {
				query = fmt::format("INSERT INTO quest_globals(charid,npcid,zoneid,name,`value`,expdate) VALUES({},{},{},{},?,{})",
					character, npc, zone, quoted_key, expiry);
			} else {
				query = fmt::format("INSERT INTO data_buckets(character_id,account_id,npc_id,bot_id,zone_id,instance_id,`key`,`value`,expires) "
					"VALUES({},0,0,0,0,0,{},?,{})", character, quoted_key, expiry);
			}
			auto stmt = ctx.db.Prepare(query);
			auto opts = stmt.GetOptions();
			opts.sensitive = true;
			stmt.SetOptions(opts);
			stmt.Execute({value});
			auto verified = ProgressRows(ctx, globals, where, true);
			if (verified.size() != 1 || verified[0]["value"] != value || verified[0]["expires"] != input["expires"])
				return ProgressUnavailable();
			entry.after = metadata(verified[0]);
		}
		return Ok({{"message", remove ? "Quest progress row deleted." : "Quest progress row saved."}});
	};
	Response response = ProgressUnavailable();
	try { response = change(); } catch (...) {}
	return FinishRepair(ctx, entry, std::move(response), ProgressUnavailable());
}

namespace {
Response FlagsUnavailable() { return Response::Error(503, "unavailable", "Zone access unavailable."); }

std::optional<std::map<int64_t, json>> ReadZones(WorkerContext& ctx)
{
	if (!ctx.ContentReady()) return std::nullopt;
	auto rows = ctx.Content().QueryDatabase(
		std::string("SELECT zoneidnumber,short_name,long_name,flag_needed FROM zone ORDER BY zoneidnumber,version,id"), false);
	if (!rows.Success()) return std::nullopt;
	std::map<int64_t, json> zones;
	for (auto row = rows.begin(); row != rows.end(); ++row) {
		int64_t id = 0;
		if (!DbInt(row[0], id) || id <= 0 || id > INT32_MAX) continue;
		const std::string flag = row[3] ? row[3] : "";
		const bool required = !flag.empty() && Strings::IsNumber(flag) && Strings::ToBool(flag);
		auto [it, inserted] = zones.try_emplace(id, json{
			{"id", id}, {"short_name", row[1] ? row[1] : ""}, {"long_name", row[2] ? row[2] : ""},
			{"flag_needed", flag}, {"required", required}, {"granted", false}});
		// Flags are keyed by zone number, shared across versions.
		if (!inserted && required) {
			it->second["required"] = true;
			it->second["flag_needed"] = flag;
		}
	}
	return zones;
}

std::optional<std::multiset<int64_t>> ReadFlags(WorkerContext& ctx, uint32_t character, bool lock)
{
	auto rows = ctx.db.QueryDatabase(fmt::format(
		"SELECT zoneID FROM zone_flags WHERE charID={} ORDER BY zoneID{}", character, lock ? " FOR UPDATE" : ""), false);
	if (!rows.Success()) return std::nullopt;
	std::multiset<int64_t> flags;
	for (auto row = rows.begin(); row != rows.end(); ++row) {
		int64_t id = 0;
		if (!DbInt(row[0], id)) return std::nullopt;
		flags.insert(id);
	}
	return flags;
}
}

Response RepairZoneFlagsRead(WorkerContext& ctx, uint32_t character)
{
	if (!character || character > INT32_MAX) return Invalid("Check the character.");
	if (!ctx.connected) return FlagsUnavailable();
	auto owner = ctx.db.QueryDatabase(fmt::format(
		"SELECT id FROM character_data WHERE id={} AND deleted_at IS NULL", character), false);
	if (!owner.Success()) return FlagsUnavailable();
	if (!owner.RowCount()) return NotFound("Character not found.");
	auto flags = ReadFlags(ctx, character, false);
	auto zones = ReadZones(ctx);
	if (!flags || !zones) return FlagsUnavailable();
	for (auto id : *flags) {
		auto [it, inserted] = zones->try_emplace(id, json{
			{"id", id}, {"short_name", ""}, {"long_name", ""}, {"flag_needed", ""},
			{"required", false}});
		it->second["granted"] = true;
	}
	json list = json::array();
	for (auto& [id, zone] : *zones) list.push_back(std::move(zone));
	return Ok({{"character", character}, {"zones", list}});
}

Response RepairZoneFlags(WorkerContext& ctx, const json& input, hs::audit::Entry entry,
	uint32_t holder_dead_s, bool online_in_world)
{
	if (!ctx.connected || !ctx.store) return FlagsUnavailable();
	int64_t character = 0;
	const auto reason = StringField(input, "reason").value_or("");
	const auto ids = input.find("zones");
	const auto grant = input.find("grant");
	bool parsed = input.is_object() && input.size() == 4 &&
		ReadInt(input, "character", 1, INT32_MAX, character) && ReasonText(reason) &&
		ids != input.end() && ids->is_array() && !ids->empty() && ids->size() <= 100 &&
		grant != input.end() && grant->is_boolean();
	std::set<int64_t> requested;
	if (parsed) {
		for (const auto& id : *ids) {
			int64_t value = 0;
			if (!ReadInt(json{{"id", id}}, "id", 1, INT32_MAX, value)) {
				parsed = false;
				break;
			}
			requested.insert(value);
		}
	}
	auto zones = parsed ? ReadZones(ctx) : std::nullopt;
	if (parsed) {
		entry.target_key = std::to_string(character);
		entry.action = grant->get<bool>() ? "repair.zone_flags.grant" : "repair.zone_flags.revoke";
		entry.message = reason;
	}
	if (!ctx.db.TransactionBeginStrict().Success()) return FlagsUnavailable();
	const auto change = [&]() -> Response {
		if (!Transactional(ctx.db, "character_data") || !Transactional(ctx.db, "zone_flags"))
			return FlagsUnavailable();
		if (!parsed) return Invalid("Check the character, reason and list of 1 to 100 zones.");
		if (!zones) return FlagsUnavailable();
		json warnings = json::array();
		for (auto id : requested) {
			const auto it = zones->find(id);
			if (it == zones->end()) return NotFound(fmt::format("Unknown zone #{}.", id));
			if (grant->get<bool>() && !it->second.at("required").get<bool>())
				warnings.push_back(fmt::format("Zone #{} does not require a flag.", id));
		}
		if (auto refused = LockCharacter(ctx, static_cast<uint32_t>(character), FlagsUnavailable())) return *refused;
		if (auto refused = RefuseOnline(ctx, static_cast<uint32_t>(character), holder_dead_s, online_in_world,
			"changing zone access")) return *refused;
		auto before = ReadFlags(ctx, static_cast<uint32_t>(character), true);
		if (!before) return FlagsUnavailable();
		auto after = *before;
		for (auto id : requested) {
			if (grant->get<bool>()) {
				if (after.contains(id)) continue;
				after.insert(id);
				auto inserted = ctx.db.QueryDatabase(fmt::format(
					"INSERT INTO zone_flags(charID,zoneID) VALUES ({},{})", character, id), false);
				if (!inserted.Success() || inserted.RowsAffected() != 1) return FlagsUnavailable();
			} else {
				const auto existing = after.erase(id);
				if (!existing) continue;
				auto removed = ctx.db.QueryDatabase(fmt::format(
					"DELETE FROM zone_flags WHERE charID={} AND zoneID={}", character, id), false);
				if (!removed.Success() || removed.RowsAffected() != existing) return FlagsUnavailable();
			}
		}
		entry.before = Dump({{"zones", *before}, {"requested", requested}});
		entry.after = Dump({{"zones", after}, {"requested", requested}});
		return Ok({{"message", "Zone access saved. Changes apply at next login."}, {"warnings", warnings}});
	};
	auto response = change();
	if (response.status != 200) {
		ctx.db.TransactionRollbackStrict();
		entry.result = response.status >= 500 ? "failed" : "denied";
		entry.before.reset();
		entry.after.reset();
		if (!ctx.store->WriteAudit(entry)) return FlagsUnavailable();
		return response;
	}
	if (!ctx.store->WriteAudit(entry)) {
		ctx.db.TransactionRollbackStrict();
		return FlagsUnavailable();
	}
	if (!ctx.db.TransactionCommitStrict().Success()) return FlagsUnavailable();
	return response;
}

void RegisterRepairItems(http::Router& router, Services& s, const EQEmuConfig* config)
{
	const uint32_t holder_dead_s = config ? config->ClusterLease.holder_dead_s : 15;
	for (const bool progress : {false, true}) {
		router.AddSession("GET", progress ? "repair/progress" : "repair/items",
			progress ? auth::kPlayersRead | auth::kPlayersManage : auth::kPlayersRead,
			[&s, progress](http::Request& req, http::Reply reply) {
				int64_t character = 0, slot = -1;
				const auto raw = req.QueryParam("character");
				const auto raw_slot = req.QueryParam("slot");
				if (!raw || !DbInt(raw->c_str(), character) || character < 1 || character > INT32_MAX ||
				    (raw_slot && (!DbInt(raw_slot->c_str(), slot) || slot < 0 || slot > INT16_MAX)))
					return reply(Invalid("Check character and slot."));
				s.workers.Then<Response>(s.loop, [character, slot, progress](WorkerContext& ctx) {
					return progress ? RepairProgressRead(ctx, static_cast<uint32_t>(character)) :
						RepairItemsRead(ctx, static_cast<uint32_t>(character), static_cast<int>(slot));
				}, reply);
			});
	}
	for (const std::string path : {"repair/item/edit", "repair/bucket/set", "repair/bucket/delete",
	                              "repair/global/set", "repair/global/delete"}) {
		router.AddSession("POST", path, auth::kPlayersManage | auth::kPlayersRead,
			[&s, holder_dead_s, path](http::Request& req, http::Reply reply) {
				auto body = BodyObject(req, reply);
				if (!body) return;
				int64_t character = 0;
				if (!ReadInt(*body, "character", 1, INT32_MAX, character))
					return reply(Invalid("Choose one character's own row."));
				const bool items = path == "repair/item/edit";
				const bool globals = path.find("/global/") != std::string::npos;
				const bool remove = path.ends_with("/delete");
				std::string action = path;
				std::replace(action.begin(), action.end(), '/', '.');
				auto entry = Actor(req, action, items ? "inventory" : globals ? "quest_globals" : "data_buckets", "");
				AskWorldOnline(s, static_cast<uint32_t>(character), reply,
					[&s, input = std::move(*body), entry, holder_dead_s, items, globals, remove, reply](bool online) mutable {
						s.workers.Then<Response>(s.loop, [input = std::move(input), entry, holder_dead_s, items, globals, remove, online](WorkerContext& ctx) {
							return items ? RepairItemEdit(ctx, input, entry, holder_dead_s, online) :
								RepairProgress(ctx, input, entry, globals, remove, holder_dead_s, online);
						}, reply);
					});
			});
	}

	router.AddSession("GET", "repair/zone-flags", auth::kPlayersRead,
		[&s](http::Request& req, http::Reply reply) {
			const auto raw = req.QueryParam("character");
			int64_t character = 0;
			if (!raw || !DbInt(raw->c_str(), character) || character < 1 || character > INT32_MAX)
				return reply(Invalid("Check the character."));
			s.workers.Then<Response>(s.loop, [character](WorkerContext& ctx) {
				return RepairZoneFlagsRead(ctx, static_cast<uint32_t>(character));
			}, reply);
		});
	router.AddSession("POST", "repair/zone-flags", auth::kPlayersRead | auth::kPlayersManage,
		[&s, holder_dead_s](http::Request& req, http::Reply reply) {
			const auto body = BodyObject(req, reply);
			if (!body) return;
			int64_t character = 0;
			const auto reason = StringField(*body, "reason").value_or("");
			if (!ReadInt(*body, "character", 1, INT32_MAX, character) || !ReasonText(reason))
				return reply(Invalid("Check the character and reason."));
			auto entry = Actor(req, "repair.zone_flags", "zone_flags", reason);
			AskWorldOnline(s, static_cast<uint32_t>(character), reply,
				[&s, input = std::move(*body), entry, holder_dead_s, reply](bool online) {
					s.workers.Then<Response>(s.loop, [input, entry, holder_dead_s, online](WorkerContext& ctx) {
						return RepairZoneFlags(ctx, input, entry, holder_dead_s, online);
					}, reply);
				});
		});
	router.AddSession("GET", "repair/keys", auth::kPlayersRead,
		[&s](http::Request& req, http::Reply reply) {
			const auto raw = req.QueryParam("character");
			int64_t character = 0;
			if (!raw || raw->empty() || !DbInt(raw->c_str(), character) ||
			    character < 1 || character > INT32_MAX || std::to_string(character) != *raw)
				return reply(Invalid("Check the character."));
			const uint32_t id = static_cast<uint32_t>(character);
			s.workers.Then<Response>(s.loop, [id](WorkerContext& ctx) {
				return RepairKeysRead(ctx, id);
			}, reply);
		});
	router.AddSession("POST", "repair/keys", auth::kPlayersManage | auth::kPlayersRead,
		[&s, holder_dead_s](http::Request& req, http::Reply reply) {
			const auto body = BodyObject(req, reply);
			if (!body) return;
			const auto reason = StringField(*body, "reason").value_or("");
			if (!ReasonText(reason))
				return reply(Invalid("Provide a reason of up to 200 bytes."));
			int64_t character = 0;
			if (!ReadInt(*body, "character", 1, INT32_MAX, character))
				return reply(Invalid("Check the character."));
			auto entry = Actor(req, "repair.keys", "keyring", reason);
			const uint32_t id = static_cast<uint32_t>(character);
			AskWorldOnline(s, id, reply, [&s, input = std::move(*body), entry, holder_dead_s, reply](bool online) mutable {
				s.workers.Then<Response>(s.loop, [input = std::move(input), entry, holder_dead_s, online](WorkerContext& ctx) {
					return RepairKeys(ctx, input, entry, holder_dead_s, online);
				}, reply);
			});
		});
	router.AddSession("POST", "repair/item/remove", auth::kPlayersManage | auth::kPlayersRead,
		[&s, holder_dead_s](http::Request& req, http::Reply reply) {
			const auto body = BodyObject(req, reply);
			if (!body) return;
			const auto reason = StringField(*body, "reason").value_or("");
			if (!ReasonText(reason))
				return reply(Invalid("Provide a reason of up to 200 bytes."));
			int64_t character = 0;
			if (!ReadInt(*body, "character", 1, INT32_MAX, character))
				return reply(Invalid("Check the character."));
			auto entry = Actor(req, "repair.item.remove", "inventory", reason);
			const uint32_t id = static_cast<uint32_t>(character);
			AskWorldOnline(s, id, reply, [&s, input = std::move(*body), entry, holder_dead_s, reply](bool online) mutable {
				s.workers.Then<Response>(s.loop, [input = std::move(input), entry, holder_dead_s, online](WorkerContext& ctx) {
					return RepairItemRemove(ctx, input, entry, holder_dead_s, online);
				}, reply);
			});
		});
	router.AddSession("POST", "repair/item/add", auth::kPlayersManage | auth::kPlayersRead,
		[&s, holder_dead_s](http::Request& req, http::Reply reply) {
			const auto body = BodyObject(req, reply);
			if (!body) return;
			const auto reason = StringField(*body, "reason").value_or("");
			if (!ReasonText(reason))
				return reply(Invalid("Provide a reason of up to 200 bytes."));
			int64_t character = 0;
			if (!ReadInt(*body, "character", 1, INT32_MAX, character))
				return reply(Invalid("Check the character."));
			auto entry = Actor(req, "repair.item.add", "inventory", reason);
			const uint32_t id = static_cast<uint32_t>(character);
			AskWorldOnline(s, id, reply, [&s, input = std::move(*body), entry, holder_dead_s, reply](bool online) mutable {
				s.workers.Then<Response>(s.loop, [input = std::move(input), entry, holder_dead_s, online](WorkerContext& ctx) {
					return RepairItemAdd(ctx, input, entry, holder_dead_s, online);
				}, reply);
			});
		});
}

} // namespace hs::control::api
