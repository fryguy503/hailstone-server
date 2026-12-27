#pragma once

#include "common/database/db_roles.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace hs::db::maintenance {

// Keep the old tables and the newly inserted rows on one session. In an existing
// zone unit a strict failure aborts the entire unit. Never replay an ambiguous commit.
template<class Db>
class Transaction {
public:
	explicit Transaction(Db& db) : db_(db), active_(db.TransactionBeginStrict().Success()) {}
	Transaction(const Transaction&) = delete;
	Transaction& operator=(const Transaction&) = delete;
	~Transaction() { if (active_) db_.TransactionRollbackStrict(); }
	explicit operator bool() const { return active_; }
	bool Commit()
	{
		if (!active_) return false;
		active_ = false;
		return db_.TransactionCommitStrict().Success();
	}
private:
	Db& db_;
	bool active_;
};

// Caller supplies registry constants, never user input. Pin table definitions
// before inspecting engines. A nontransactional table makes rollback unsafe.
template<class Db>
bool PinTables(Db& db, const std::vector<std::string>& tables)
{
	std::map<std::string, std::vector<std::string>> by_schema;
	for (const auto& logical : tables) {
		by_schema[Schema(TableRole(logical))].push_back(PhysicalName(logical));
	}
	for (const auto& [schema, names] : by_schema) {
		std::string list, joins;
		size_t count = 0;
		for (const auto& name : names) {
			list += (list.empty() ? "'" : ",'") + name + "'";
			if (!joins.empty()) joins += " CROSS JOIN ";
			joins += schema.empty() ? "`" + name + "`" : Table(name);
			// Some installations have more character tables than a single JOIN permits.
			if (++count % 16 == 0 || count == names.size()) {
				if (!db.QueryDatabase("SELECT 1 FROM " + joins + " WHERE 0 FOR UPDATE", false).Success()) return false;
				joins.clear();
			}
		}
		const std::string target = schema.empty() ? "DATABASE()" : "'" + db.Escape(schema) + "'";
		auto engines = db.QueryDatabase(
			"SELECT TABLE_NAME FROM information_schema.TABLES WHERE TABLE_TYPE='BASE TABLE' AND ENGINE='InnoDB' "
			"AND TABLE_SCHEMA=" + target + " AND TABLE_NAME IN (" + list + ")", false);
		if (!engines.Success() || engines.RowCount() != names.size()) return false;
	}
	return true;
}

// Every child ID is local to the parent table. A character ID must never be
// compared with a parcel, corpse, guild or instance ID.
template<class Db>
bool DeleteChildren(Db& db, uint32_t character)
{
	if (!character) return false;
	const std::string id = std::to_string(character);
	const auto remove = [&](const std::string& sql) { return db.QueryDatabase(sql, false).Success(); };
	return remove("DELETE FROM corpse_items WHERE corpse_id IN "
	              "(SELECT id FROM corpses WHERE charid=" + id + ")") &&
	       remove("DELETE FROM parcel_contents WHERE parcels_id IN "
	              "(SELECT id FROM parcel_deliveries WHERE char_id=" + id + ")");
}

// Copy training and permanent learnings only. In particular, do not duplicate
// paid balances, pending rewards, corpses, parcels, item GUIDs or snapshots.
struct TrainingTable {
	const char* name;
	const char* owner;
	const char* columns;
	const char* projection = nullptr;
};
inline constexpr TrainingTable kTraining[] = {
	{"learned_recipes", "char_id", "recipe_id,madecount"},
	{"bind_points", "id", "slot,zone_id,instance_id,x,y,z,heading", "slot,zone_id,0,x,y,z,heading"},
	{"disciplines", "id", "slot_id,disc_id"},
	{"languages", "id", "lang_id,value"},
	{"memorized_spells", "id", "slot_id,spell_id"},
	{"skills", "id", "skill_id,value"},
	{"spellbook", "id", "slot_id,spell_id"},
};

template<class Db>
bool CopyTraining(Db& db, uint32_t source, uint32_t destination)
{
	if (!source || !destination || source == destination) return false;
	for (const auto& t : kTraining) {
		const auto name = "`" + PhysicalName(t.name) + "`";
		const std::string cols = t.columns;
		const std::string where = " FROM " + name + " WHERE " + t.owner + "=" + std::to_string(source);
		auto locked = db.QueryDatabase("SELECT 1" + where + " FOR UPDATE", false);
		if (!locked.Success()) return false;
		if (!locked.RowCount()) continue;
		auto inserted = db.QueryDatabase(
			"INSERT INTO " + name + " (" + t.owner + "," + cols + ") SELECT " + std::to_string(destination) +
			"," + (t.projection ? t.projection : t.columns) + where, false);
		if (!inserted.Success() || inserted.RowsAffected() != locked.RowCount()) return false;
	}
	return true;
}

struct SnapshotOwner {
	uint32_t character;
	uint32_t account;
	bool     require_lease;
	uint64_t token;
	std::string holder;
	uint64_t epoch;
};

inline std::string SaveSnapshotSql(uint32_t character, uint32_t timestamp)
{
	return "INSERT INTO inventory_snapshots (time_index,charid,slotid,itemid,charges,color,"
	       "augslot1,augslot2,augslot3,augslot4,augslot5,augslot6,instnodrop,custom_data,"
	       "ornamenticon,ornamentidfile,ornament_hero_model,guid) SELECT " + std::to_string(timestamp) +
	       ",character_id,slot_id,item_id,charges,color,augment_one,augment_two,augment_three,augment_four,"
	       "augment_five,augment_six,instnodrop,custom_data,ornament_icon,ornament_idfile,ornament_hero_model,guid "
	       "FROM inventory WHERE character_id=" + std::to_string(character);
}

// The pre-restore capture belongs to the same transaction as the replacement.
// Both source and target are locked and every affected row count is checked.
template<class Db>
bool RestoreSnapshot(Db& db, const SnapshotOwner& owner, uint32_t timestamp, uint32_t now)
{
	if (!owner.character || !owner.account || !timestamp || !now || timestamp >= now) return false;
	const auto id = std::to_string(owner.character);
	const auto account = std::to_string(owner.account);
	const auto snapshot = " WHERE charid=" + id + " AND time_index=" + std::to_string(timestamp);
	const auto current = " WHERE character_id=" + id;

	Transaction tx(db);
	if (!tx || !PinTables(db, {"inventory", "inventory_snapshots", "characters", "shared_bank"})) return false;
	if (owner.require_lease) {
		if (!owner.token || !owner.epoch || owner.holder.empty()) return false;
		auto lease = db.QueryDatabase(
			"SELECT 1 FROM hs_character_online c JOIN hs_holders h ON h.holder_id=c.holder_id "
			"AND h.epoch=c.holder_epoch WHERE c.character_id=" + id + " AND c.account_id=" + account +
			" AND c.state=1 AND c.holder_id=BINARY '" + db.Escape(owner.holder) +
			"' AND c.holder_epoch=" + std::to_string(owner.epoch) +
			" AND c.lease_token=" + std::to_string(owner.token) + " FOR UPDATE", false);
		if (!lease.Success() || lease.RowCount() != 1) return false;
	}
	auto identity = db.QueryDatabase(
		"SELECT id FROM characters WHERE id=" + id + " AND account_id=" + account +
		" AND deleted_at IS NULL FOR UPDATE", false);
	if (!identity.Success() || identity.RowCount() != 1) return false;
	auto source = db.QueryDatabase("SELECT slotid FROM inventory_snapshots" + snapshot + " FOR UPDATE", false);
	if (!source.Success() || !source.RowCount()) return false;
	auto target = db.QueryDatabase("SELECT slot_id FROM inventory" + current + " FOR UPDATE", false);
	if (!target.Success()) return false;

	// A snapshot might predate a trade. Refuse a nonzero GUID another inventory now owns.
	auto conflict = db.QueryDatabase(
		"SELECT 1 FROM inventory_snapshots s JOIN inventory i ON i.guid=s.guid "
		"WHERE s.charid=" + id + " AND s.time_index=" + std::to_string(timestamp) +
		" AND s.guid<>0 AND i.character_id<>s.charid LIMIT 1 FOR UPDATE", false);
	if (!conflict.Success() || conflict.RowCount()) return false;
	auto bank = db.QueryDatabase(
		"SELECT 1 FROM inventory_snapshots s JOIN shared_bank b ON b.guid=s.guid "
		"WHERE s.charid=" + id + " AND s.time_index=" + std::to_string(timestamp) +
		" AND s.guid<>0 LIMIT 1 FOR UPDATE", false);
	if (!bank.Success() || bank.RowCount()) return false;
	auto duplicates = db.QueryDatabase("SELECT guid FROM inventory_snapshots" + snapshot +
		" AND guid<>0 GROUP BY guid HAVING COUNT(*)>1 LIMIT 1", false);
	if (!duplicates.Success() || duplicates.RowCount()) return false;

	auto backup = db.QueryDatabase(SaveSnapshotSql(owner.character, now), false);
	if (!backup.Success() || backup.RowsAffected() != target.RowCount()) return false;
	auto removed = db.QueryDatabase("DELETE FROM inventory" + current, false);
	if (!removed.Success() || removed.RowsAffected() != target.RowCount()) return false;
	auto inserted = db.QueryDatabase(
		"INSERT INTO inventory (character_id,slot_id,item_id,charges,color,augment_one,augment_two,"
		"augment_three,augment_four,augment_five,augment_six,instnodrop,custom_data,ornament_icon,"
		"ornament_idfile,ornament_hero_model,guid) SELECT charid,slotid,itemid,charges,color,augslot1,"
		"augslot2,augslot3,augslot4,augslot5,augslot6,instnodrop,custom_data,ornamenticon,ornamentidfile,"
		"ornament_hero_model,guid FROM inventory_snapshots" + snapshot, false);
	if (!inserted.Success() || inserted.RowsAffected() != source.RowCount()) return false;
	return tx.Commit();
}

} // namespace hs::db::maintenance
