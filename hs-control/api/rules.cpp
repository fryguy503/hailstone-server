#include "hs-control/api/transactional.h"
#include "hs-control/api/definitions.h"
#include "hs-control/world_link.h"
#include "hs-control/auth/crypto.h"
#include "common/hs_live_ops.h"
#include "common/strings.h"
#include <map>
#include <optional>
#include "fmt/format.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <string_view>

namespace hs::control::api {
namespace {
using http::Response;

struct Rule {
	const char* name;
	const char* type;
	const char* notes;
	std::string builtin;
};

// Use the exact rules compiled into this build. Never offer arbitrary rule
// configuration through the dashboard, even if an older world sends it.
const Rule catalog[] = {
#define RULE_INT(cat, name, value, notes) {#cat ":" #name, "int", notes, fmt::format("{}", static_cast<int>(value))},
#define RULE_REAL(cat, name, value, notes) {#cat ":" #name, "real", notes, fmt::format("{}", static_cast<float>(value))},
#define RULE_BOOL(cat, name, value, notes) {#cat ":" #name, "bool", notes, value ? "true" : "false"},
#define RULE_STRING(cat, name, value, notes) {#cat ":" #name, "string", notes, value},
#include "common/ruletypes.h"
};

constexpr size_t kMaxStringRuleBytes = 65535; // rule_values.rule_value is TEXT

Response InvalidRule() { return Response::Error(400, "invalid", "Check rule type, ruleset, selection and reason."); }
Response Offline() { return Response::Error(503, "unavailable", "Rule state unavailable. Refresh before retrying."); }
Response Changed() { return Response::Error(409, "conflict", "Rule or ruleset changed. Refresh and review the current value."); }

bool TypedValue(std::string_view type, std::string_view value)
{
	if (type == "string") {
		return value.size() <= kMaxStringRuleBytes &&
			std::none_of(value.begin(), value.end(), [](unsigned char c) {
				return (c < 32 && c != '\n' && c != '\r' && c != '\t') || c == 127;
			});
	}
	if (value.empty() || value.size() > 48) return false;
	if (type == "bool") return value == "true" || value == "false";
	const auto end = value.data() + value.size();
	if (type == "int") {
		int32_t n = 0;
		auto r = std::from_chars(value.data(), end, n);
		return r.ec == std::errc{} && r.ptr == end;
	}
	if (type != "real") return false;
	float n = 0;
	auto r = std::from_chars(value.data(), end, n);
	return r.ec == std::errc{} && r.ptr == end && std::isfinite(n);
}

bool IsCompiledStringRule(std::string_view name)
{
	return std::any_of(std::begin(catalog), std::end(catalog), [&](const Rule& rule) {
		return name == rule.name && std::string_view(rule.type) == "string";
	});
}

bool ValidReason(const std::string& reason);

std::string ValueDigest(const json& value)
{
	const auto bytes = value.is_null() ? std::string("null") : "text:" + value.get<std::string>();
	return auth::Hex(auth::Sha256(bytes));
}

bool ValidRule(const json& body)
{
	if (!body.is_object() || body.size() < 5 || body.size() > 7 ||
	    (body.contains("set_name") && !body.at("set_name").is_string()) || !body.contains("id") || !body.at("id").is_number_integer() ||
	    body.at("id") < 0 || body.at("id") > 255 || (body.contains("before") == body.contains("before_digest")) ||
	    (body.contains("before") && !body.at("before").is_null() && !body.at("before").is_string()) ||
	    (body.contains("before_digest") && (!body.at("before_digest").is_string() ||
	     body.at("before_digest").get_ref<const std::string&>().size() != 64)) ||
	    (body.contains("confirm") && (!body.at("confirm").is_boolean() || body.at("confirm") != true))) return false;
	for (auto it = body.begin(); it != body.end(); ++it) {
		if (it.key() != "id" && it.key() != "name" && it.key() != "before" && it.key() != "value" &&
		    it.key() != "reason" && it.key() != "confirm" && it.key() != "set_name" && it.key() != "before_digest") return false;
	}
	const auto name = StringField(body, "name").value_or("");
	const auto value = StringField(body, "value").value_or("");
	const auto reason = StringField(body, "reason").value_or("");
	if (!ValidReason(reason)) return false;
	for (const auto& spec : catalog) {
		if (name == spec.name) return body.contains("value") &&
			(body.at("value").is_null() ? body.contains("before_digest") || body.at("before").is_string() :
			 body.contains("before") && body.at("value").is_string() && TypedValue(spec.type, value));
	}
	return false;
}

bool RestartRule(std::string_view name)
{
	return name == "World:ExpansionSettings" || name == "World:UseClientBasedExpansionSettings";
}

std::string EffectiveText(const Rule& rule, const std::string& value)
{
	const std::string_view type = rule.type;
	if (type == "int") return fmt::format("{}", Strings::ToInt(value));
	if (type == "real") return fmt::format("{}", Strings::ToFloat(value));
	if (type == "bool") return Strings::ToBool(value) ? "true" : "false";
	return value;
}

struct RulesetState {
	std::map<int, std::string> sets;
	std::map<int, std::map<std::string, std::optional<std::string>>> values;
	int defaults = -1;
	std::string active = "default";
	json variable = nullptr;
	uint32_t variable_id = 0;
};

bool ReadRulesets(Database& db, RulesetState& state, bool lock)
{
	const std::string suffix = lock ? " FOR UPDATE" : "";
	auto sets = db.QueryDatabase("SELECT ruleset_id,name FROM rule_sets ORDER BY ruleset_id" + suffix, false);
	if (!sets.Success()) return false;
	for (auto row : sets) {
		if (!row[0] || !row[1]) return false;
		const int id = std::stoi(row[0]);
		state.sets[id] = row[1];
		if (Strings::EqualFold(row[1], "default")) state.defaults = id;
	}
	auto variable = db.QueryDatabase("SELECT id,value FROM variables WHERE LOWER(varname)='ruleset'" + suffix, false);
	if (!variable.Success() || variable.RowCount() > 1) return false;
	if (variable.RowCount()) {
		if (!variable.begin()[0] || !live::Number(variable.begin()[0], state.variable_id) || !state.variable_id)
			return false;
		if (variable.begin()[1]) {
			state.variable = variable.begin()[1];
			if (!state.variable.get_ref<const std::string&>().empty()) state.active = state.variable.get<std::string>();
		}
	}
	auto values = db.QueryDatabase("SELECT ruleset_id,rule_name,HEX(CONVERT(rule_value USING utf8mb4)) FROM rule_values ORDER BY ruleset_id,rule_name" + suffix, false);
	if (!values.Success()) return false;
	for (auto row : values) {
		if (!row[0] || !row[1]) return false;
		auto value = row[2] ? auth::Unhex(row[2]) : std::nullopt;
		if (row[2] && !value) return false;
		state.values[std::stoi(row[0])][row[1]] = std::move(value);
	}
	return state.defaults >= 0;
}

json Effective(const RulesetState& state, int id, const Rule& rule)
{
	json result = {{"name", rule.name}, {"type", rule.type}, {"notes", rule.notes},
		{"value", rule.builtin}, {"source", "built-in default"}, {"override", nullptr},
		{"overridden", false}, {"restart", RestartRule(rule.name)}};
	for (const int layer : {state.defaults, id}) {
		const auto set = state.values.find(layer);
		if (set == state.values.end()) continue;
		const auto value = set->second.find(rule.name);
		if (value == set->second.end()) continue;
		if (layer == id) {
			result["overridden"] = true;
			if (value->second && (TypedValue(rule.type, *value->second) ||
			    (std::string_view(rule.type) == "bool" && (*value->second == "1" || *value->second == "0"))))
				result["override"] = *value->second;
			else result["before_digest"] = ValueDigest(value->second ? json(*value->second) : json(nullptr));
		}
		// SetRule ignores empty strings, including stored empty string overrides.
		if (!value->second || value->second->empty()) continue;
		// The runtime repository constructs rule values from NUL-terminated DB text.
		const std::string runtime_value(value->second->c_str());
		if (runtime_value.empty()) continue;
		result["value"] = EffectiveText(rule, runtime_value);
		result["source"] = layer == id ? "override" : "default";
	}
	return result;
}

int ConfiguredId(const RulesetState& state)
{
	for (const auto& [id, name] : state.sets) {
		if (Strings::EqualFold(name, state.active)) return id;
	}
	return -1;
}

json DisplayValue(const Rule& rule, const json& value)
{
	if (std::string_view(rule.type) == "string" && !TypedValue(rule.type, value.get_ref<const std::string&>()))
		return "Hidden";
	return value;
}

json Differences(const RulesetState& state, int from, int to)
{
	json differences = json::array();
	for (const auto& rule : catalog) {
		const auto before = Effective(state, from, rule).at("value");
		const auto after = Effective(state, to, rule).at("value");
		if (before != after) differences.push_back({{"name", rule.name}, {"before", DisplayValue(rule, before)},
			{"after", DisplayValue(rule, after)}, {"restart", RestartRule(rule.name)},
			{"digest", auth::Hex(auth::Sha256(Dump(json::array({before, after}))))}});
	}
	return differences;
}

bool ValidReason(const std::string& reason)
{
	return reason.size() <= 200 && reason.find_first_not_of(' ') != std::string::npos &&
		std::none_of(reason.begin(), reason.end(), [](unsigned char c) { return c < 32 || c == 127; });
}

bool ValidSetName(const std::string& name)
{
	return !name.empty() && name.size() <= 63 &&
		name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-. ") == std::string::npos &&
		name.front() != ' ' && name.back() != ' ';
}

Response InvalidCatalog()
{
	return Response::Error(400, "invalid", "Check the rule search, ruleset ID and offset.");
}

bool CatalogFilter(const json& input)
{
	if (!input.is_object()) return false;
	for (auto it = input.begin(); it != input.end(); ++it) {
		if (!it.value().is_string()) return false;
		const auto& text = it.value().get_ref<const std::string&>();
		if (it.key() == "q") {
			if (text.size() > 80 || std::any_of(text.begin(), text.end(),
				[](unsigned char c) { return c < 32 || c == 127; })) return false;
		} else if (it.key() == "set" || it.key() == "offset") {
			uint32_t value = 0;
			if (!text.empty() && (!live::Number(text, value) || text != std::to_string(value) ||
				value > (it.key() == "set" ? 255u : 1000000u))) return false;
		} else return false;
	}
	return true;
}
} // namespace

Response RuleCatalog(WorkerContext& ctx, const json& input)
{
	if (!CatalogFilter(input)) return InvalidCatalog();
	if (!ctx.connected) return Offline();
	const auto query = input.value("q", "");
	const auto set = input.value("set", "");
	const auto page = input.value("offset", "");
	// Only exact compiled identifiers. The macro arguments are C++ identifiers;
	// a binary comparison excludes custom case variants.
	static const std::string allowed = [] {
		std::string names;
		for (const auto& rule : catalog) {
			if (!names.empty()) names += ',';
			names += fmt::format("'{}'", rule.name);
		}
		return names;
	}();
	static const std::string allowed_strings = [] {
		std::string names;
		for (const auto& rule : catalog) {
			if (std::string_view(rule.type) != "string") continue;
			if (!names.empty()) names += ',';
			names += fmt::format("'{}'", rule.name);
		}
		return names;
	}();
	// Apply the same projection to search and display. Do not let a search
	// match text that was suppressed. The set list includes empty sets and
	// stored IDs without a rule_sets row, without returning custom labels.
	std::string sql =
		"WITH visible AS (SELECT ruleset_id,rule_name,"
		"CASE WHEN BINARY rule_name IN (" + allowed_strings + ") AND OCTET_LENGTH(rule_value)<=65535 THEN rule_value "
		"WHEN OCTET_LENGTH(rule_value)<=48 AND (rule_value NOT REGEXP '[^0-9eE.+-]' "
		"OR BINARY rule_value IN ('true','false')) "
		"THEN rule_value END AS candidate,"
		"CASE WHEN notes IS NULL THEN '' WHEN OCTET_LENGTH(notes)<=1024 AND LOWER(notes) NOT REGEXP "
		"'[[:cntrl:]]|://|@|pass(word|wd|phrase)|secret|credential|webhook|bearer|authorization|"
		"(api|private|access|shared)[ _-]*key|token|(^|[^a-z])(pwd|key|auth|user(name)?)[[:space:]]*[:=]|"
		"[a-z0-9_+/=-]{32,}|private[ _-]' "
		"THEN notes END AS description FROM rule_values WHERE ruleset_id BETWEEN 0 AND 255 "
		"AND BINARY rule_name IN (" + allowed + ")";
	if (!set.empty()) sql += " AND ruleset_id=" + set;
	sql += "), matched AS (SELECT * FROM visible";
	if (!query.empty()) {
		const auto q = ctx.db.Escape(query);
		sql += fmt::format(" WHERE LOCATE(LOWER('{}'),LOWER(rule_name))>0 OR LOCATE(LOWER('{}'),LOWER(description))>0", q, q);
	}
	sql += " ORDER BY ruleset_id,rule_name LIMIT 51 OFFSET " + (page.empty() ? std::string("0") : page) +
		") SELECT ruleset_id, NULL AS rule_name,NULL AS candidate,NULL AS description FROM "
		"(SELECT ruleset_id FROM rule_sets UNION SELECT ruleset_id FROM rule_values) AS ids "
		"WHERE ruleset_id BETWEEN 0 AND 255 UNION ALL SELECT * FROM matched ORDER BY ruleset_id,rule_name";
	auto result = ctx.db.QueryDatabase(sql);
	if (!result.Success()) return Offline();
	json sets = json::array(), rows = json::array();
	bool more = false;
	for (auto row = result.begin(); row != result.end(); ++row) {
		if (!row[1]) {
			sets.push_back(row[0]);
			continue;
		}
		if (rows.size() >= 50) {
			more = true;
			continue;
		}
		const std::string_view name(row[1]);
		const auto spec = std::find_if(std::begin(catalog), std::end(catalog), [&](const Rule& r) { return name == r.name; });
		if (spec == std::end(catalog)) return Offline();
		const std::string_view value(row[2] ? row[2] : "");
		const bool boolean = std::string_view(spec->type) == "bool" && (value == "1" || value == "0");
		const bool valid_value = row[2] && (boolean || TypedValue(spec->type, value));
		rows.push_back({{"id", row[0]}, {"name", spec->name}, {"type", spec->type},
			{"value", valid_value ? json(row[2]) : json(nullptr)},
			{"notes", row[3] ? row[3] : ""}, {"notesHidden", !row[3]}});
	}
	return Ok({{"sets", sets}, {"rows", rows}, {"more", more}});
}

void DescribeRules(json& body)
{
	json types = json::object(), notes = json::object(), values = json::object();
	for (const auto& rule : catalog) {
		// Runtime rule values can contain free-form text. World reports their
		// compiled names separately so they can be validated without exposing
		// the stored or active text through this projection.
		if (std::string_view(rule.type) == "string") continue;
		const auto current = body.at("values").find(rule.name);
		if (current == body.at("values").end()) continue;
		types[rule.name] = rule.type;
		notes[rule.name] = rule.notes;
		values[rule.name] = *current;
	}
	const auto strings = body.find("string_names");
	if (strings != body.end() && strings->is_array()) {
		for (const auto& name : *strings) {
			if (!name.is_string()) continue;
			const auto found = std::find_if(std::begin(catalog), std::end(catalog), [&](const Rule& rule) {
				return name.get_ref<const std::string&>() == rule.name && std::string_view(rule.type) == "string";
			});
			if (found == std::end(catalog)) continue;
			types[found->name] = found->type;
			notes[found->name] = found->notes;
		}
	}
	body["types"] = std::move(types);
	body["notes"] = std::move(notes);
	body["values"] = std::move(values);
}

Response SaveRule(WorkerContext& ctx, const json& body, const std::string& active, int active_id,
	              hs::audit::Entry entry)
{
	if (!ValidRule(body)) return InvalidRule();
	auto& db = ctx.db;
	if (!ctx.connected || !ctx.store || !db.TransactionBeginStrict().Success()) return Offline();
	auto abort = [&](Response r) { db.TransactionRollbackStrict(); return r; };
	if (!Transactional(db, "rule_values") || !Transactional(db, "rule_sets")) return abort(Offline());
	const auto id = body.at("id").get<int>();
	const auto name = body.at("name").get<std::string>();
	const auto value = body.at("value");
	auto all_sets = db.QueryDatabase(std::string("SELECT ruleset_id FROM rule_sets ORDER BY ruleset_id FOR UPDATE"), false);
	if (!all_sets.Success()) return abort(Offline());
	auto set = db.QueryDatabase(fmt::format("SELECT name FROM rule_sets WHERE ruleset_id={} FOR UPDATE", id), false);
	if (!set.Success()) return abort(Offline());
	if (set.RowCount() != 1 || !set.begin()[0] ||
	    (id == active_id && active != set.begin()[0]) ||
	    (body.contains("set_name") && body.at("set_name") != set.begin()[0]) ||
	    (id != active_id && (!body.contains("confirm") || body.at("confirm") != true)))
		return abort(Changed());
	const auto where = fmt::format("ruleset_id={} AND BINARY rule_name='{}'", id, db.Escape(name));
	const auto query = "SELECT HEX(CONVERT(rule_value USING utf8mb4)) FROM rule_values WHERE " + where + " FOR UPDATE";
	auto current = db.QueryDatabase(query, false);
	if (!current.Success()) return abort(Offline());
	if (current.RowCount() > 1) return abort(Changed());
	const bool exists = current.RowCount() == 1;
	const auto decoded = exists && current.begin()[0] ? auth::Unhex(current.begin()[0]) : std::nullopt;
	if (exists && current.begin()[0] && !decoded) return abort(Offline());
	const json before = decoded ? json(*decoded) : json(nullptr);
	if (body.contains("before_digest")) {
		if (!exists || body.at("before_digest") != ValueDigest(before)) return abort(Changed());
	} else if ((exists && before.is_null()) || before != body.at("before") || before == value) {
		return abort(Changed());
	}
	const auto sql = value.is_null() ? "DELETE FROM rule_values WHERE " + where : before.is_null()
		? fmt::format("INSERT INTO rule_values(ruleset_id,rule_name,rule_value,notes) VALUES({},'{}','{}','')", id, db.Escape(name), db.Escape(value.get<std::string>()))
		: fmt::format("UPDATE rule_values SET rule_value='{}' WHERE {}", db.Escape(value.get<std::string>()), where);
	if (!db.QueryDatabase(sql, false).Success()) return abort(Offline());
	auto saved = db.QueryDatabase(query, false);
	if (!saved.Success() || (value.is_null() ? saved.RowCount() != 0 : saved.RowCount() != 1 || !saved.begin()[0]))
		return abort(Offline());
	if (!value.is_null()) {
		const auto verified = auth::Unhex(saved.begin()[0]);
		if (!verified || value != *verified) return abort(Offline());
	}
	json effective = nullptr;
	if (value.is_null()) {
		RulesetState state;
		if (!ReadRulesets(db, state, false)) return abort(Offline());
		if (id == state.defaults && state.values[id].empty())
			return abort(Response::Error(409, "conflict", "The default ruleset must contain at least one stored rule."));
		for (const auto& spec : catalog) {
			if (name != spec.name) continue;
			effective = Effective(state, id, spec);
			effective["value"] = DisplayValue(spec, effective.at("value"));
		}
		entry.action = "rules.reset";
	}
	if (!value.is_null()) entry.action = "rules.save";
	entry.target_type = "rule_values";
	entry.target_key = fmt::format("{}/{}", id, name);
	entry.before = Dump(before.is_null() && exists ? json{{"stored", nullptr}} : before);
	entry.after = Dump(body.at("value"));
	entry.message = body.at("reason").get<std::string>();
	if (!ctx.store->WriteAudit(entry)) return abort(Offline());
	if (!db.TransactionCommitStrict().Success()) return Offline();
	const bool startup = RestartRule(name);
	if (value.is_null()) return Ok({{"effective", effective}, {"message",
		fmt::format("Override removed. {} applies in this ruleset after {}. Zone overlays may inherit global values.", effective.at("source").get<std::string>(),
			startup ? "restart" : "Rules reload")}});
	return Ok({{"effective", effective}, {"message", startup ? "Stored. This expansion rule requires a restart." :
		"Stored. Use Cluster → Server reloads → Rules for World and zones. Restart UCS and QueryServ to apply their changes."}});
}

Response ReadRuleSets(WorkerContext& ctx, int id)
{
	if (!ctx.connected || !ctx.db.TransactionBeginStrict().Success()) return Offline();
	RulesetState state;
	const bool read = ReadRulesets(ctx.db, state, false);
	ctx.db.TransactionRollbackStrict();
	if (!read) return Offline();
	json sets = json::array(), rows = json::array();
	for (const auto& [key, name] : state.sets) {
		sets.push_back({{"id", key}, {"name", name}, {"default", key == state.defaults}});
	}
	if (id < 0) id = ConfiguredId(state);
	if (!state.sets.count(id)) return Changed();
	for (const auto& rule : catalog) {
		auto row = Effective(state, id, rule);
		row["value"] = DisplayValue(rule, row.at("value"));
		rows.push_back(std::move(row));
	}
	return Ok({{"sets", sets}, {"id", id}, {"configured", ConfiguredId(state)}, {"rows", rows}});
}

Response ManageRuleSets(WorkerContext& ctx, const json& body, int runtime_id, hs::audit::Entry entry)
{
	const auto action = StringField(body, "action").value_or("");
	const auto name = StringField(body, "name").value_or("");
	const auto reason = StringField(body, "reason").value_or("");
	if (action != "create" && action != "copy" && action != "rename" && action != "delete" &&
	    action != "preview" && action != "switch") return InvalidRule();
	if (action != "preview" && !ValidReason(reason)) return InvalidRule();
	if ((action == "create" || action == "copy" || action == "rename") && !ValidSetName(name)) return InvalidRule();
	int id = -1;
	if (action != "create") {
		if (!body.contains("id") || !body.at("id").is_number_integer() || body.at("id") < 0 || body.at("id") > 255)
			return InvalidRule();
		id = body.at("id").get<int>();
	}
	auto& db = ctx.db;
	if (!ctx.connected || !ctx.store || !db.TransactionBeginStrict().Success()) return Offline();
	bool content_locked = false;
	auto abort = [&](Response response) {
		db.TransactionRollbackStrict();
		if (content_locked) ctx.Content().TransactionRollbackStrict();
		return response;
	};
	if (!Transactional(db, "rule_sets") || !Transactional(db, "rule_values") || !Transactional(db, "variables"))
		return abort(Offline());
	RulesetState state;
	// Serialize all ruleset operations, including ID allocation and switch previews.
	if (!ReadRulesets(db, state, true)) return abort(Offline());
	const int configured = ConfiguredId(state);
	if (action != "create" && !state.sets.count(id)) return abort(Changed());
	const auto selected = id >= 0 ? state.sets.at(id) : std::string();
	if (action != "create" && action != "preview" && StringField(body, "before").value_or("") != selected)
		return abort(Changed());
	if (action == "preview" || action == "switch") {
		if (configured < 0 || state.values[state.defaults].empty()) return abort(Changed());
		if (runtime_id != configured) return abort(Response::Error(409, "conflict",
			"World is running a different ruleset. Restart World and refresh before switching again."));
		const auto changes = Differences(state, configured, id);
		if (action == "preview") return abort(Ok({{"from", configured}, {"id", id}, {"name", selected},
			{"count", changes.size()}, {"changes", changes}}));
		if (name != selected || id == configured || !body.contains("from") || body.at("from") != configured ||
		    !body.contains("changes") || body.at("changes") != changes) return abort(Changed());
		const auto escaped = db.Escape(selected);
		const auto sql = state.variable_id
			? fmt::format("UPDATE variables SET value='{}',ts=NOW() WHERE id={}", escaped, state.variable_id)
			: fmt::format("INSERT INTO variables(varname,value,information,ts) VALUES('RuleSet','{}','Active ruleset',NOW())", escaped);
		if (!db.QueryDatabase(sql, false).Success()) return abort(Offline());
		entry.target_type = "variables";
		entry.target_key = "RuleSet";
		entry.before = Dump(state.variable);
		entry.after = Dump(json(selected));
	} else {
		json before = nullptr, after = nullptr;
		if (action == "rename" || action == "delete") {
			if (id == state.defaults || id == configured || id == runtime_id)
				return abort(Response::Error(409, "conflict", "The default and active rulesets are protected."));
			before = {{"id", id}, {"name", selected}, {"values", state.values[id].size()}};
		}
		if (action == "create" || action == "copy" || action == "rename") {
			auto duplicate = db.QueryDatabase(fmt::format("SELECT ruleset_id FROM rule_sets WHERE name='{}' FOR UPDATE",
				db.Escape(name)), false);
			if (!duplicate.Success()) return abort(Offline());
			if (duplicate.RowCount()) return abort(Changed());
		}
		if (action == "create" || action == "copy") {
			const int source = id;
			// The repository stores IDs as uint8_t. Never reuse an orphaned value's ID.
			for (id = 1; id <= 255 && (state.sets.count(id) || state.values.count(id)); ++id) {}
			if (id > 255) return abort(Response::Error(409, "conflict", "No ruleset IDs are available."));
			if (!db.QueryDatabase(fmt::format("INSERT INTO rule_sets(ruleset_id,name) VALUES({},'{}')",
				id, db.Escape(name)), false).Success()) return abort(Offline());
			if (action == "copy" && !db.QueryDatabase(fmt::format(
				"INSERT INTO rule_values(ruleset_id,rule_name,rule_value,notes) "
				"SELECT {},rule_name,rule_value,notes FROM rule_values WHERE ruleset_id={}", id, source), false).Success())
				return abort(Offline());
			after = {{"id", id}, {"name", name}, {"values", action == "copy" ? state.values[source].size() : 0}};
			if (action == "copy") after["copied_from"] = source;
		} else if (action == "rename") {
			if (!db.QueryDatabase(fmt::format("UPDATE rule_sets SET name='{}' WHERE ruleset_id={}", db.Escape(name), id), false).Success())
				return abort(Offline());
			after = {{"id", id}, {"name", name}, {"values", state.values[id].size()}};
		} else {
			if (!ctx.ContentReady()) return abort(Offline());
			auto& content = ctx.Content();
			if (ctx.content_own) {
				if (!content.TransactionBeginStrict().Success()) return abort(Offline());
				content_locked = true;
			}
			// Keep the content reference check locked until the ruleset deletion commits.
			auto zones = content.QueryDatabase(fmt::format(
				"SELECT zoneidnumber,short_name,version FROM zone WHERE ruleset={} ORDER BY zoneidnumber,version LIMIT 21 FOR UPDATE", id), false);
			if (!zones.Success()) return abort(Offline());
			auto engine = content.QueryDatabase(std::string("SELECT ENGINE FROM information_schema.TABLES "
				"WHERE TABLE_SCHEMA=DATABASE() AND TABLE_NAME='zone' AND ENGINE='InnoDB'"), false);
			if (!engine.Success() || engine.RowCount() != 1) return abort(Offline());
			if (zones.RowCount()) {
				std::string message = "Ruleset is used by zones: ";
				int count = 0;
				for (auto row : zones) {
					if (count++ == 20) { message += ", …"; break; }
					if (count > 1) message += ", ";
					message += fmt::format("{} (#{}, version {})", row[1] ? row[1] : "", row[0], row[2]);
				}
				return abort(Response::Error(409, "conflict", message));
			}
			if (!db.QueryDatabase(fmt::format("DELETE FROM rule_values WHERE ruleset_id={}", id), false).Success() ||
			    !db.QueryDatabase(fmt::format("DELETE FROM rule_sets WHERE ruleset_id={}", id), false).Success())
				return abort(Offline());
		}
		entry.target_type = "rule_sets";
		entry.target_key = std::to_string(id);
		entry.before = Dump(before);
		entry.after = Dump(after);
	}
	entry.action = "ruleset." + action;
	entry.message = reason;
	if (!ctx.store->WriteAudit(entry)) return abort(Offline());
	const bool committed = db.TransactionCommitStrict().Success();
	if (content_locked) ctx.Content().TransactionRollbackStrict();
	if (!committed) return Offline();
	return Ok({{"id", id}, {"message", action == "switch"
		? "Stored. Restart World, UCS and QueryServ. Refresh Variables and reload Rules in zones, or restart zone hosts. Verify zone overrides and restart-only settings."
		: "Ruleset saved. Running rules are unchanged."}});
}

void RegisterRuleWrites(http::Router& router, Services& s)
{
	router.AddSession("GET", "rule-sets", auth::kRulesRead, [&s](http::Request& req, http::Reply reply) {
		int id = -1;
		if (!req.query.empty()) {
			const std::string_view query = req.query;
			uint32_t parsed = 0;
			if (!query.starts_with("id=") || !live::Number(std::string(query.substr(3)), parsed) || parsed > 255)
				return reply(InvalidCatalog());
			id = static_cast<int>(parsed);
		}
		s.workers.Then<Response>(s.loop, [id](WorkerContext& ctx) { return ReadRuleSets(ctx, id); }, reply);
	});
	router.AddSession("POST", "rule-sets", auth::kRulesRead | auth::kClusterManage, [&s](http::Request& req, http::Reply reply) {
		const auto input = BodyObject(req, reply);
		if (!input) return;
		if (!s.world || !s.world->Connected()) return reply(Offline());
		hs::audit::Entry entry;
		entry.source = req.caller->AuditSource();
		entry.admin_id = req.caller->admin_id;
		entry.admin_name = req.caller->name;
		entry.role = auth::RoleName(req.caller->role);
		entry.request_id = req.request_id;
		s.world->Request("rules.list", json::object(), [&s, body = *input, entry, reply](WorldLink::Result r) {
			if (!r.answered || r.status != protocol::Status::Ok || !r.body.contains("id") ||
			    !r.body.at("id").is_number_integer()) return reply(Offline());
			const int runtime_id = r.body.at("id").get<int>();
			s.workers.Then<Response>(s.loop, [body, runtime_id, entry](WorkerContext& ctx) {
				return ManageRuleSets(ctx, body, runtime_id, entry);
			}, reply);
		}, 5000);
	});
	router.AddSession("GET", "rule-zones", auth::kRulesRead, [&s](http::Request&, http::Reply reply) {
		if (!s.world || !s.world->Connected()) return reply(Offline());
		s.world->Request(protocol::op::kResumeMetrics, json::object(), [reply](WorldLink::Result r) {
			if (!r.answered || r.status != protocol::Status::Ok || !r.body.contains("zones") || !r.body["zones"].is_array())
				return reply(Offline());
			json zones = json::array();
			for (const auto& z : r.body["zones"]) {
				if (!z.is_object()) continue;
				zones.push_back(json{
					{"zone", z.value("zone", "")}, {"zone_id", z.value("zone_id", 0)},
					{"instance_id", z.value("instance_id", 0)},
					{"ruleset_id", z.value("ruleset_id", json(nullptr))},
					{"age_s", z.value("age_s", 0)},
				});
			}
			reply(Ok(json{{"zones", std::move(zones)}}));
		}, 5000);
	});
	router.AddSession("GET", "rule-catalog", auth::kRulesRead, [&s](http::Request& req, http::Reply reply) {
		json input = json::object();
		std::string_view query = req.query;
		while (!query.empty()) {
			const auto split = query.find('&');
			const auto param = query.substr(0, split);
			const auto eq = param.find('=');
			const auto key = http::PercentDecode(param.substr(0, eq), true);
			const auto value = http::PercentDecode(eq == param.npos ? "" : param.substr(eq + 1), true);
			if (!key || !value || input.contains(*key)) return reply(InvalidCatalog());
			input[*key] = *value;
			if (split == query.npos) break;
			query.remove_prefix(split + 1);
		}
		if (!CatalogFilter(input)) return reply(InvalidCatalog());
		s.workers.Then<Response>(s.loop, [input = std::move(input)](WorkerContext& ctx) {
			return RuleCatalog(ctx, input);
		}, reply);
	});
	router.AddSession("POST", "rules", auth::kRulesRead | auth::kClusterManage, [&s](http::Request& req, http::Reply reply) {
		const auto input = BodyObject(req, reply);
		if (!input) return;
		if (!ValidRule(*input)) return reply(InvalidRule());
		if (!s.world || !s.world->Connected()) return reply(Offline());
		hs::audit::Entry entry;
		entry.source = req.caller->AuditSource();
		entry.admin_id = req.caller->admin_id;
		entry.admin_name = req.caller->name;
		entry.role = auth::RoleName(req.caller->role);
		entry.request_id = req.request_id;
		entry.action = "rules.save";
		s.world->Request("rules.list", json::object(), [&s, entry, body = *input, reply](WorldLink::Result r) {
			if (!r.answered || r.status != protocol::Status::Ok || !r.body.contains("id") ||
			    !r.body.contains("values") || !r.body.contains("name") || !r.body.at("name").is_string()) return reply(Offline());
			if (!r.body.at("id").is_number_integer()) return reply(Offline());
			const int active_id = r.body.at("id").get<int>();
			const auto rule_name = body.at("name").get<std::string>();
			bool world_reports_string = false;
			const auto strings = r.body.find("string_names");
			if (IsCompiledStringRule(rule_name) && strings != r.body.end() && strings->is_array()) {
				world_reports_string = std::find(strings->begin(), strings->end(), rule_name) != strings->end();
			}
			if ((active_id == body.at("id") && !r.body.at("values").contains(rule_name) && !world_reports_string) ||
			    (active_id != body.at("id") &&
			     (!body.contains("confirm") || body.at("confirm") != true )))
				return reply(Changed());
			auto save = [&s, body, entry, reply](std::string active, int active_id) {
				s.workers.Then<Response>(s.loop, [body, entry, active = std::move(active), active_id](WorkerContext& ctx) {
					return SaveRule(ctx, body, active, active_id, entry);
				}, reply);
			};
			// Recheck the active set after the database worker is ready. If world changes rulesets
			// between this response and the transaction, the previous confirmation is no longer valid.
			if (active_id != body.at("id").get<int>()) {
				const auto first_world_since = s.world->GetState().since;
				s.world->Request("rules.list", json::object(), [&s, body, save, reply, first_world_since](WorldLink::Result latest) {
					if (!latest.answered || latest.status != protocol::Status::Ok ||
					    !latest.body.contains("id") || !latest.body.at("id").is_number_integer() ||
					    !latest.body.contains("name") || !latest.body.at("name").is_string() ||
					    latest.body.at("id") == body.at("id") || !s.world->Connected() ||
					    s.world->GetState().since != first_world_since) return reply(Changed());
					save(latest.body.at("name").get<std::string>(), latest.body.at("id").get<int>());
				}, 5000);
				return;
			}
			save(r.body.at("name").get<std::string>(), active_id);
		}, 5000);
	});
}
} // namespace hs::control::api
