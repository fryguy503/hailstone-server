#pragma once

#include "common/database/database_update.h"
#include "common/database/db_roles.h"
#include "common/database_schema.h"
#include "common/rulesys.h"
#include "world/worlddb.h"

#include <cstdlib>
#include <set>

namespace hs::cli {

enum class Feature { Bots, Mercenaries };

// A compatibility view in Character cannot prove that the physical table is
// installed in the right database. Inspect each connection's own base tables.
inline std::set<std::string> BaseTables(Database& db)
{
	auto result = db.QueryDatabase(
		"SELECT TABLE_NAME FROM information_schema.TABLES "
		"WHERE TABLE_SCHEMA=DATABASE() AND TABLE_TYPE='BASE TABLE'");
	std::set<std::string> tables;
	if (result.Success()) {
		for (auto row : result) {
			if (row[0]) tables.emplace(row[0]);
		}
	}
	return tables;
}

inline void SetEnabled(Feature feature, bool enable)
{
	if (!DatabaseUpdate::HasBaseline(database)) {
		LogError("This command requires the converted Hailstone v1 database");
		std::exit(1);
	}

	const bool bots = feature == Feature::Bots;
	if (enable) {
		auto required = bots ? DatabaseSchema::GetBotTables() : DatabaseSchema::GetMercTables();
		if (bots) {
			required.push_back("bot_starting_items");
		} else {
			required.push_back("mercs");
			required.push_back("merc_buffs");
		}
		const auto character = BaseTables(database);
		const auto content = BaseTables(content_db);
		for (const auto& name : required) {
			const bool in_content = hs::db::TableRole(name) == hs::db::Role::Content;
			if (!(in_content ? content : character).contains(name)) {
				LogError("Missing or inaccessible {} table [{}]. Check permissions or include the feature's tables "
				         "in the restore before conversion", in_content ? "Content" : "Character", name);
				std::exit(1);
			}
		}
	}

	auto* rules = RuleManager::Instance();
	const auto* rule = bots ? "Bots:Enabled" : "Mercs:AllowMercs";
	const auto* value = enable ? "true" : "false";
	if (!rules->LoadRules(&database, "default") || !rules->SetRule(rule, value, &database, true, true)) {
		LogError("Unable to update the default ruleset for [{}]", rule);
		std::exit(1);
	}
	// RuleManager's setter checks the rule name but does not return the write result.
	auto saved = database.QueryDatabase(fmt::format(
		"SELECT 1 FROM rule_values WHERE ruleset_id={} AND rule_name='{}' AND rule_value='{}'",
		rules->GetActiveRulesetID(), rule, value));
	if (!saved.Success() || saved.RowCount() != 1) {
		LogError("Could not verify the saved value of [{}]", rule);
		std::exit(1);
	}
	LogInfo("Set [{}] to [{}]. Existing tables and rows were preserved", rule, value);
}

} // namespace hs::cli
