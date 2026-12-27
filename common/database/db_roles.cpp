#include "common/database/db_roles.h"
#include "common/database_schema.h"

#include <set>

#include <algorithm>
#include <map>

namespace hs::db {

namespace {

// docs/server/databases.md "Which tables". zone_flags (a character's zone access) stays Player: losing it loses
// progress. Data buckets are split by scope: data_buckets (character, account, bot) is Player and
// runtime_data_buckets (global, zone, NPC) is Runtime; add-on hs.state is per zone, so it is Runtime too.
const std::vector<std::string> kRuntime = {
	"dynamic_zone_lockouts",
	"dynamic_zone_members",
	"dynamic_zones",
	"hailstone_addon_state",
	"hs_admin_sessions",
	"hs_reload_generations",
	"hs_zone_hosts",
	"hs_zone_placement",
	"instance_list",
	"instance_list_player",
	"merchant_resale_stock",
	"respawn_times",
	"runtime_data_buckets",
	"spawn2_disabled",
	"spawn_condition_values",
	"spawn_event_schedules",
	"zone_state_spawns",
};

const std::vector<std::string> kLogs = {
	"bug_reports",
	"bugs",
	"hs_audit_log",
	"hs_event_summaries",
	"hs_process_events",
	"hs_zone_incidents",
	"petitions",
	"player_event_aa_purchase",
	"player_event_killed_named_npc",
	"player_event_killed_npc",
	"player_event_killed_raid_npc",
	"player_event_log_settings",
	"player_event_logs",
	"player_event_loot_items",
	"player_event_merchant_purchase",
	"player_event_merchant_sell",
	"player_event_npc_handin",
	"player_event_npc_handin_entries",
	"player_event_speech",
	"player_event_trade",
	"player_event_trade_entries",
	"qs_player_aa_rate_hourly",
	"reports",
	"trader_audit",
};

// Additional histories written by QueryServ or external tools. Separate from
// the engine list so that granting the game access does not expose Spire tables.
const std::vector<std::string> kExternalLogs = {
	"dynamic_zone_resume_history",
	"logs",
	"qs_merchant_transaction_log",
	"qs_merchant_transaction_record",
	"qs_merchant_transaction_record_entries",
	"qs_player_aa_purchase_log",
	"qs_player_delete_record",
	"qs_player_delete_record_entries",
	"qs_player_drop_record",
	"qs_player_drop_record_entries",
	"qs_player_events",
	"qs_player_handin_log",
	"qs_player_handin_record",
	"qs_player_handin_record_entries",
	"qs_player_item_delete_log",
	"qs_player_item_move_log",
	"qs_player_killed_by_log",
	"qs_player_loot_records_log",
	"qs_player_move_record",
	"qs_player_move_record_entries",
	"qs_player_npc_kill_log",
	"qs_player_npc_kill_record",
	"qs_player_npc_kill_record_entries",
	"qs_player_qglobal_updates_log",
	"qs_player_speech",
	"qs_player_trade_log",
	"qs_player_trade_record",
	"qs_player_trade_record_entries",
	"qs_player_ts_event_log",
	"spire_analytic_event_counts",
	"spire_analytic_events",
	"spire_crash_reports",
	"spire_user_event_log",
};

// The offline converter reads this literal map too (utils/db/hs_names.py). Keep targets unique
// across all roles. A name may still be in use by a compatibility view in the Character schema.
// In particular, inventory and character_inventory can both exist, as can tasks and character_tasks.
const std::map<std::string, std::string, std::less<>> kCompactNames = {
	{"aa_actions", "archive_aa_actions"},
	{"aa_effects", "archive_aa_effects"},
	{"achievement_components__pre_pr5119", "archive_achievement_components__pre_pr5119"},
	{"achievements__pre_pr5119", "archive_achievements__pre_pr5119"},
	{"altadv_vars", "archive_altadv_vars"},
	{"char_recipe_list", "learned_recipes"},
	{"character_achievement_pending_mutations", "achievement_pending_mutations"},
	{"character_achievement_pending_updates", "achievement_pending_updates"},
	{"character_achievement_progress", "achievement_progress"},
	{"character_achievement_progress__pre_pr5119", "archive_achievement_progress__pre_pr5119"},
	{"character_achievement_reward_selections", "achievement_reward_selections"},
	{"character_achievement_reward_selections__pre_pr5119", "archive_achievement_reward_selections__pre_pr5119"},
	{"character_achievement_rewards", "achievement_reward_claims"},
	{"character_achievement_rewards__pre_pr5119", "archive_achievement_reward_claims__pre_pr5119"},
	{"character_achievements", "earned_achievements"},
	{"character_achievements__pre_pr5119", "archive_earned_achievements__pre_pr5119"},
	{"character_activities", "task_activity_progress"},
	{"character_alt_currency", "alt_currency"},
	{"character_alternate_abilities", "alternate_abilities"},
	{"character_alternate_abilities_old", "archive_alternate_abilities_old"},
	{"character_auras", "active_auras"},
	{"character_backup", "backups"},
	{"character_bandolier", "bandolier"},
	{"character_bind", "bind_points"},
	{"character_buffs", "buffs"},
	{"character_consent", "consent"},
	{"character_corpse_items", "corpse_items"},
	{"character_corpses", "corpses"},
	{"character_currency", "currency"},
	{"character_data", "characters"},
	{"character_data_legacy", "legacy_characters"},
	{"character_disciplines", "disciplines"},
	{"character_dynamic_zone_resume", "dynamic_zone_resume_points"},
	{"character_enabledtasks", "enabled_tasks"},
	{"character_evolving_items", "evolving_items"},
	{"character_exp_modifiers", "exp_modifiers"},
	{"character_expedition_lockouts", "expedition_lockouts"},
	{"character_faction_values", "legacy_faction_values"},
	{"character_fellowship_vitality", "fellowship_vitality"},
	{"character_inspect_messages", "inspect_messages"},
	{"character_instance_safereturns", "instance_safe_returns"},
	{"character_inventory", "legacy_inventory"},
	{"character_item_recast", "item_recast"},
	{"character_keyring", "legacy_keyring"},
	{"character_languages", "languages"},
	{"character_leadership_abilities", "leadership_abilities"},
	{"character_legacy_items", "legacy_items"},
	{"character_lookup", "name_lookup"},
	{"character_material", "armor_tints"},
	{"character_memmed_spells", "memorized_spells"},
	{"character_offline_transactions", "offline_transactions"},
	{"character_parcel_kinbound", "parcel_kinbound"},
	{"character_parcels", "parcel_deliveries"},
	{"character_parcels_containers", "parcel_contents"},
	{"character_peqzone_flags", "peqzone_flags"},
	{"character_pet_buffs", "pet_buffs"},
	{"character_pet_info", "pet_info"},
	{"character_pet_inventory", "pet_inventory"},
	{"character_pet_inventory_items", "pet_inventory_items"},
	{"character_pet_name", "pet_names"},
	{"character_potionbelt", "potion_belt"},
	{"character_shroud_bank", "shroud_bank"},
	{"character_shroud_stash_aa", "shroud_stash_aa"},
	{"character_shroud_stash_inventory", "shroud_stash_inventory"},
	{"character_shroud_stash_skills", "shroud_stash_skills"},
	{"character_shroud_state", "shroud_state"},
	{"character_shroud_unlocks", "shroud_unlocks"},
	{"character_skills", "skills"},
	{"character_spells", "spellbook"},
	{"character_stats_record", "stats_record"},
	{"character_task_reward_instances", "task_reward_instances"},
	{"character_task_reward_selections", "task_reward_selections"},
	{"character_task_reward_selections__pre_pr5119", "archive_task_reward_selections__pre_pr5119"},
	{"character_task_rewards", "task_reward_claims"},
	{"character_task_rewards__pre_pr5119", "archive_task_reward_claims__pre_pr5119"},
	{"character_task_timers", "task_timers"},
	{"character_tasks", "task_progress"},
	{"character_timers", "legacy_timers"},
	{"character_tribute", "tribute"},
	{"character_trophy_tribute", "trophy_tribute"},
	{"character_trophy_tribute_slots", "trophy_tribute_slots"},
	{"character_zone_flags", "legacy_zone_flags"},
	{"hs_releases", "releases"},
	{"hs_deploys", "deployments"},
	{"hs_deploy_steps", "deployment_steps"},
	{"hs_migrations_applied", "schema_migrations"},
	{"merc_inventory", "merc_equipment_templates"},
	{"merchantlist", "merchant_stock"},
	{"merchantlist_temp", "merchant_resale_stock"},
	{"object_contents", "world_container_items"},
	{"sharedbank", "shared_bank"},
	{"spells_new", "spells"},
};

bool g_compact_names = false;
bool g_v1 = false;
std::string g_character_schema;
std::string g_content_schema;

const std::set<std::string, std::less<>>& ContentTables()
{
	static const auto tables = [] {
		std::set<std::string, std::less<>> result;
		for (const auto& list : {DatabaseSchema::GetContentTables(), DatabaseSchema::GetExtraContentTables(),
		                         DatabaseSchema::GetMercTables()}) {
			result.insert(list.begin(), list.end());
		}
		return result;
	}();
	return tables;
}

bool CharacterTable(std::string_view name)
{
	static const auto tables = [] {
		std::set<std::string, std::less<>> result;
		for (const auto& list : {DatabaseSchema::GetPlayerTables(), DatabaseSchema::GetServerTables(),
		                         DatabaseSchema::GetLoginTables(), DatabaseSchema::GetVersionTables(),
		                         DatabaseSchema::GetBotTables(), DatabaseSchema::GetStateTables()}) {
			result.insert(list.begin(), list.end());
		}
		for (const auto& [old_name, physical] : kCompactNames) {
			if (TableRole(physical) == Role::Player) result.insert(physical);
		}
		return result;
	}();
	return tables.contains(name);
}
const std::vector<std::string> kNone;

std::string g_runtime_schema;
std::string g_logs_schema;
const std::string kEmpty;

bool In(const std::vector<std::string>& list, std::string_view table)
{
	return std::binary_search(list.begin(), list.end(), table, [](const auto& a, const auto& b) {
		return std::string_view(a) < std::string_view(b);
	});
}

} // namespace

Role TableRole(std::string_view table)
{
	if (In(kRuntime, table)) return Role::Runtime;
	if (In(kLogs, table) || (g_v1 && In(kExternalLogs, table))) return Role::Logs;
	if (g_v1 && ContentTables().contains(table)) return Role::Content;
	return Role::Player;
}

const char* RoleName(Role role)
{
	switch (role) {
	case Role::Player: return "player";
	case Role::Content: return "content";
	case Role::Runtime: return "runtime";
	case Role::Logs: return "logs";
	}
	return "player";
}

const std::vector<std::string>& ExternalLogs()
{
	return g_v1 ? kExternalLogs : kNone;
}

const std::vector<std::string>& RoleTables(Role role)
{
	if (role == Role::Runtime) return kRuntime;
	if (role == Role::Logs) return kLogs;
	return kNone;
}

std::string PhysicalName(std::string_view logical)
{
	if (g_compact_names) {
		const auto it = kCompactNames.find(logical);
		if (it != kCompactNames.end()) return it->second;
	}
	return std::string(logical);
}

bool V1Configured()
{
	return g_v1;
}

void Configure(std::string runtime_schema, std::string logs_schema, bool compact_names,
               std::string character_schema, std::string content_schema)
{
	std::set<std::string> schemas;
	for (const auto& schema : {runtime_schema, logs_schema, character_schema, content_schema}) {
		if (!schema.empty() && schema.size() <= 64 &&
		    schema.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") == std::string::npos) {
			auto key = schema;
			for (auto& c : key) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
			if (key != "mysql" && key != "sys" && key != "information_schema" && key != "performance_schema") {
				schemas.insert(std::move(key));
			}
		}
	}
	g_compact_names = compact_names;
	g_v1 = compact_names && schemas.size() == 4;
	g_character_schema = std::move(character_schema);
	g_content_schema   = std::move(content_schema);
	g_runtime_schema = std::move(runtime_schema);
	g_logs_schema    = std::move(logs_schema);
}

const std::string& Schema(Role role)
{
	if (role == Role::Content && g_v1) return g_content_schema;
	if (role == Role::Runtime) return g_runtime_schema;
	if (role == Role::Logs) return g_logs_schema;
	return kEmpty;
}

bool Split()
{
	return !g_runtime_schema.empty() || !g_logs_schema.empty();
}

namespace {

bool IdentChar(char c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '$';
}

std::string Lower(std::string_view s)
{
	std::string out(s);
	for (auto& c : out) {
		if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
	}
	return out;
}

// A cheap test first: most queries name none of the moved tables (any case: SQL names are not case-sensitive here).
bool MayName(std::string_view sql)
{
	const std::string lower = Lower(sql);
	for (const auto* list : {&kRuntime, &kLogs}) {
		for (const auto& t : *list) {
			if (lower.find(t) != std::string::npos) return true;
		}
	}
	return false;
}

} // namespace

bool QualifyTables(std::string_view sql, std::string& out, std::string_view connection)
{
	if (!Split() || (!g_v1 && !MayName(sql))) return false;
	// A v1 name can also be a column (zone, name) or alias. Qualify table
	// operands only. Quoted strings, explicit schemas and field names stay intact.
	bool expect_table = false;
	bool from_list = false;
	std::vector<bool> nesting;
	std::string result;
	result.reserve(sql.size() + 64);
	bool changed   = false;
	std::size_t i  = 0;
	const auto n   = sql.size();
	auto prev_sig  = [&]() -> char { // the last character written that is not a space
		for (auto it = result.rbegin(); it != result.rend(); ++it) {
			if (*it != ' ' && *it != '\t' && *it != '\n' && *it != '\r') return *it;
		}
		return 0;
	};
	while (i < n) {
		const char c = sql[i];
		// string literals: copied as they are
		if (c == '\'' || c == '"') {
			std::size_t j = i + 1;
			while (j < n && sql[j] != c) {
				if (sql[j] == '\\' && j + 1 < n) ++j;
				++j;
			}
			j = j < n ? j + 1 : n;
			result.append(sql.substr(i, j - i));
			i = j;
			continue;
		}
		// comments
		if (c == '#' || (c == '-' && i + 1 < n && sql[i + 1] == '-')) {
			std::size_t j = sql.find('\n', i);
			j = j == std::string_view::npos ? n : j;
			result.append(sql.substr(i, j - i));
			i = j;
			continue;
		}
		if (c == '/' && i + 1 < n && sql[i + 1] == '*') {
			std::size_t j = sql.find("*/", i + 2);
			j = j == std::string_view::npos ? n : j + 2;
			result.append(sql.substr(i, j - i));
			i = j;
			continue;
		}
		// identifiers: `name` or a bare word
		std::size_t start = i, end = i;
		std::string_view name;
		if (c == '`') {
			std::size_t j = sql.find('`', i + 1);
			if (j == std::string_view::npos) {
				result.append(sql.substr(i));
				break;
			}
			name = sql.substr(i + 1, j - i - 1);
			end  = j + 1;
		} else if (IdentChar(c) && !(c >= '0' && c <= '9')) {
			std::size_t j = i;
			while (j < n && IdentChar(sql[j])) ++j;
			name = sql.substr(i, j - i);
			end  = j;
		} else {
			if (g_v1) {
				if (c == '(') {
					nesting.push_back(from_list);
					from_list = expect_table = false;
				} else if (c == ')') {
					from_list = !nesting.empty() && nesting.back();
					if (!nesting.empty()) nesting.pop_back();
					expect_table = false;
				} else if (c == ',') {
					expect_table = from_list;
				} else if (c == ';') {
					from_list = expect_table = false;
				} else if (c == '.') {
					expect_table = false;
				}
			}
			result.push_back(c);
			++i;
			continue;
		}
		// part of a dotted name (schema.table, table.column): left alone
		std::size_t k = end;
		while (k < n && (sql[k] == ' ' || sql[k] == '\t' || sql[k] == '\n' || sql[k] == '\r')) ++k;
		const bool dotted = (k < n && sql[k] == '.') || prev_sig() == '.';
		if (g_v1) {
			const auto word = Lower(name);
			const bool keyword = c != '`' && !dotted;
			if (expect_table && keyword && (word == "if" || word == "not" || word == "exists" ||
			    word == "ignore" || word == "low_priority" || word == "table")) {
				// Keep waiting through DDL and write modifiers.
			} else if (expect_table) {
				expect_table = false;
				const auto role = TableRole(word);
				const auto& target = role == Role::Player && connection == g_content_schema && CharacterTable(word)
				                     ? g_character_schema : Schema(role);
				if (!dotted && !(k < n && sql[k] == '=') && !target.empty() && target != connection) {
					result += "`" + target + "`.`" + word + "`";
					changed = true;
					i = end;
					continue;
				}
			} else if (keyword) {
				if (word == "from" || word == "join" || word == "straight_join") {
					from_list = expect_table = true;
				} else if (word == "into" || word == "table" || word == "update" || word == "truncate" ||
				           word == "describe" || word == "references") {
					expect_table = true;
				} else if (word == "where" || word == "on" || word == "group" || word == "order" ||
				           word == "set" || word == "values" || word == "union" || word == "limit" || word == "for") {
					from_list = false;
				}
			}
			result.append(sql.substr(start, end - start));
			i = end;
			continue;
		}
		// an alias: after a subquery's ")" or after AS
		bool alias = prev_sig() == ')';
		if (!alias && result.size() >= 2) {
			std::size_t e = result.size();
			while (e > 0 && (result[e - 1] == ' ' || result[e - 1] == '\t' || result[e - 1] == '\n' || result[e - 1] == '\r')) --e;
			std::size_t b = e;
			while (b > 0 && IdentChar(result[b - 1])) --b;
			alias = Lower(std::string_view(result).substr(b, e - b)) == "as";
		}
		if (!dotted && !alias) {
			const std::string table = Lower(name);
			const Role role         = TableRole(table);
			if ((role == Role::Runtime || role == Role::Logs) && !Schema(role).empty()) {
				result += "`" + Schema(role) + "`.`" + table + "`";
				changed = true;
				i       = end;
				continue;
			}
		}
		result.append(sql.substr(start, end - start));
		i = end;
	}
	if (!changed) return false;
	out = std::move(result);
	return true;
}

std::string Table(std::string_view table)
{
	const auto physical = PhysicalName(table);
	const std::string& schema = Schema(TableRole(physical));
	if (schema.empty()) return physical;
	return "`" + schema + "`.`" + physical + "`";
}

} // namespace hs::db
