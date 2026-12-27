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
#pragma once

#include <map>
#include <string>
#include <vector>

namespace DatabaseSchema {

	/**
	 * Character-specific tables
	 *
	 * Excludes shared tables such as guilds and accounts, and indirect child rows.
	 * @return
	 */
	static std::map<std::string, std::string> GetCharacterTables()
	{
		return {
			{"adventure_stats",                      "player_id"},
			{"learned_recipes",                      "char_id"},
			{"achievement_pending_updates",          "character_id"},
			{"achievement_progress",                 "character_id"},
			{"achievement_reward_selections",        "character_id"},
			{"achievement_reward_claims",            "character_id"},
			{"earned_achievements",                  "character_id"},
			{"task_activity_progress",               "charid"},
			{"alt_currency",                         "char_id"},
			{"alternate_abilities",                  "id"},
			{"active_auras",                         "id"},
			{"bandolier",                            "id"},
			{"bind_points",                          "id"},
			{"buffs",                                "character_id"},
			{"corpses",                              "charid"},
			{"currency",                             "id"},
			{"characters",                           "id"},
			{"disciplines",                          "id"},
			{"enabled_tasks",                        "charid"},
			{"expedition_lockouts",                  "character_id"},
			{"exp_modifiers",                        "character_id"},
			{"evolving_items",                       "character_id"},
			{"inspect_messages",                     "id"},
			{"instance_safe_returns",                "character_id"},
			{"item_recast",                          "id"},
			{"languages",                            "id"},
			{"leadership_abilities",                 "id"},
			{"armor_tints",                          "id"},
			{"memorized_spells",                     "id"},
			{"parcel_deliveries",                    "char_id"},
			// Parcel contents and corpse items are reached via their parents, never via a character ID.
			{"pet_buffs",                            "character_id"},
			{"pet_info",                             "char_id"},
			{"pet_inventory",                        "char_id"},
			{"pet_names",                            "character_id"},
			{"peqzone_flags",                        "id"},
			{"potion_belt",                          "id"},
			{"skills",                               "id"},
			{"spellbook",                            "id"},
			{"stats_record",                         "character_id"},
			{"task_reward_instances",                "character_id"},
			{"task_reward_selections",               "character_id"},
			{"task_reward_claims",                   "character_id"},
			{"task_timers",                          "character_id"},
			{"task_progress",                        "charid"},
			{"tribute",                              "character_id"},
			{"completed_tasks",                      "charid"},
			{"data_buckets",                         "character_id"},
			{"faction_values",                       "char_id"},
			{"friends",                              "charid"},
			{"guild_members",                        "char_id"},
			{"instance_list_player",                 "charid"},
			{"inventory",                            "character_id"},
			{"inventory_snapshots",                  "charid"},
			{"keyring",                              "char_id"},
			{"mail",                                 "charid"},
			{"player_titlesets",                     "char_id"},
			{"quest_globals",                        "charid"},
			{"timers",                               "char_id"},
			{"trader",                               "char_id"},
			{"zone_flags",                     "charID"}
		};
	}

	/**
	 * @description Gets all player and meta-data tables
	 * @note These tables have no content in the PEQ daily dump
	 *
	 * @return
	 */
	static std::vector<std::string> GetPlayerTables()
	{
		return {
			"account",
			"account_ip",
			"account_flags",
                    "account_soulmarks",
			"account_rewards",
			"adventure_details",
			"adventure_stats",
			"buyer",
			"buyer_buy_lines",
			"buyer_trade_items",
			"learned_recipes",
			"achievement_pending_updates",
			"achievement_progress",
			"achievement_reward_selections",
			"achievement_reward_claims",
			"earned_achievements",
			"task_activity_progress",
			"alt_currency",
			"alternate_abilities",
			"active_auras",
			"bandolier",
			"bind_points",
			"buffs",
			"corpse_items",
			"corpses",
			"currency",
			"characters",
			"disciplines",
			"enabled_tasks",
			"expedition_lockouts",
			"exp_modifiers",
			"evolving_items",
			"inspect_messages",
			"instance_safe_returns",
			"item_recast",
			"languages",
			"leadership_abilities",
			"armor_tints",
			"memorized_spells",
			"parcel_deliveries",
			"parcel_contents",
			"pet_buffs",
			"pet_info",
			"pet_inventory",
			"pet_names",
			"peqzone_flags",
			"potion_belt",
			"skills",
			"spellbook",
			"stats_record",
			"task_reward_instances",
			"task_reward_selections",
			"task_reward_claims",
			"task_timers",
			"task_progress",
			"tribute",
			"completed_tasks",
			"data_buckets",
			"discovered_items",
			"faction_values",
			"friends",
			"guild_bank",
			"guild_banner_planted",
			"guild_banner_settings",
			"guild_members",
			"guild_permissions",
			"guild_ranks",
			"guild_relations",
			"guild_tributes",
			"guilds",
			"instance_list_player",
			"inventory",
			"inventory_snapshots",
			"keyring",
			"mail",
			"petitions",
			"player_titlesets",
			"quest_globals",
			"shared_bank",
			"spell_buckets",
			"spell_globals",
			"timers",
			"trader",
			"trader_audit",
			"world_container_items",
			"zone_flags"
		};
	}

	/**
	 * Gets content tables
	 *
	 * @return
	 */
	static std::vector<std::string> GetContentTables()
	{
		return {
			"aa_ability",
			"aa_rank_effects",
			"aa_rank_prereqs",
			"aa_ranks",
			"adventure_template",
			"adventure_template_entry",
			"adventure_template_entry_flavor",
			"achievement_associations",
			"achievement_cast_requirements",
			"achievement_categories",
			"achievement_category_associations",
			"achievement_components",
			"achievement_criteria",
			"achievements",
			"alternate_currency",
			"auras",
			"base_data",
			"blocked_spells",
			"books",
			"char_create_combinations",
			"char_create_point_allocations",
			"damageshieldtypes",
			"db_str",
			"doors",
			"dynamic_zone_templates",
			"faction_association",
			"faction_base_data",
			"faction_list",
			"faction_list_mod",
			"fishing",
			"forage",
			"global_loot",
			"graveyard",
			"grid",
			"grid_entries",
			"ground_spawns",
			"horses",
			"items",
			"items_evolving_details",
			"ldon_trap_entries",
			"ldon_trap_templates",
			"lootdrop",
			"lootdrop_entries",
			"loottable",
			"loottable_entries",
			"merchant_stock",
			"npc_emotes",
			"npc_faction",
			"npc_faction_entries",
			"npc_scale_global_base",
			"npc_spells",
			"npc_spells_effects",
			"npc_spells_effects_entries",
			"npc_spells_entries",
			"npc_types",
			"npc_types_tint",
			"object",
			"pets",
			"pets_beastlord_data",
			"pets_equipmentset",
			"pets_equipmentset_entries",
			"reward_option_entries",
			"reward_options",
			"reward_sets",
			"reward_source_entries",
			"reward_sources",
			"rewards",
			"skill_caps",
			"spawn2",
			"spawn_conditions",
			"spawn_events",
			"spawnentry",
			"spawngroup",
			"spells",
			"start_zones",
			"starting_items",
			"task_activities",
			"tasks",
			"tasksets",
			"tradeskill_recipe",
			"tradeskill_recipe_entries",
			"traps",
			"tribute_levels",
			"tributes",
			"veteran_reward_templates",
			"zone",
			"zone_points",
		};
	}

	// Installed additions to Content. Some are absent on a stock server, so do not
	// put them in the mandatory list used by database:dump. ReaderTables() and
	// utils/db/content_split.py share these names. Keep character-owned bot
	// settings and inventories in Player, even when static bot data moves.
	static std::vector<std::string> GetExtraContentTables()
	{
		return {
			"bot_spells_entries",
			"bot_starting_items",
			"find_locations",
			"first_use_alerts",
			"hs_change_set_rows",
			"hs_change_sets",
			"hs_client_policy",
			"hs_content_feed",
			"hs_content_history",
			"hs_content_holds",
			"hs_content_meta",
			"hs_content_versions",
			"hs_fellowship_kit_categories",
			"hs_fellowship_kits",
			"hs_quest",
			"hs_quest_action",
			"hs_quest_cond",
			"hs_quest_handin",
			"hs_quest_keyword",
			"hs_quest_published",
			"hs_quest_rule",
			"quest_scripts",
			"shroud_branches",
			"shroud_progressions",
			"shroud_task_templates",
			"shroud_template_abilities",
			"shroud_template_items",
			"shroud_templates",
		};
	}

	/**
	 * Gets server tables
	 *
	 * @return
	 */
	static std::vector<std::string> GetServerTables()
	{
		return {
			"chatchannels",
			"chatchannel_reserved_names",
			"command_settings",
			"command_subsettings",
			"content_flags",
			"eqtime",
			"launcher",
			"launcher_zones",
			"spawn_condition_values",
			"level_exp_mods",
			"logsys_categories",
			"name_filter",
			"perl_event_export_settings",
			"profanity_list",
			"rule_sets",
			"titles",
			"rule_values",
			"variables",
		};
	}

	/**
	 * Gets state tables
	 * Tables that keep track of server state
	 *
	 * @return
	 */
	static std::vector<std::string> GetStateTables()
	{
		return {
			"spawn_event_schedules",
			"adventure_members",
			"banned_ips",
			"bug_reports",
			"bugs",
			"buyer",
			"buyer_buy_lines",
			"buyer_trade_items",
			"completed_shared_task_activity_state",
			"completed_shared_task_members",
			"completed_shared_tasks",
			"discord_webhooks",
			"dynamic_zone_lockouts",
			"dynamic_zone_members",
			"dynamic_zones",
			"gm_ips",
			"group_id",
			"group_leaders",
			"instance_list",
			"ip_exemptions",
			"lfguild",
			"merc_buffs",
			"merchant_resale_stock",
			"mercs",
			"raid_details",
			"raid_leaders",
			"raid_members",
			"reports",
			"respawn_times",
			"runtime_data_buckets",
			"saylink",
			"server_scheduled_events",
			"spawn2_disabled",
			"player_event_aa_purchase",
			"player_event_killed_npc",
			"player_event_killed_named_npc",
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
			"shared_task_activity_state",
			"shared_task_dynamic_zones",
			"shared_task_members",
			"shared_tasks",
			"zone_state_spawns",
		};
	}

	/**
	 * Gets login tables
	 *
	 * @return
	 */
	static std::vector<std::string> GetLoginTables()
	{
		return {
			"login_accounts",
			"login_api_tokens",
			"login_server_admins",
			"login_server_list_types",
			"login_world_servers",
		};
	}

	/**
	 * Gets login tables
	 *
	 * @return
	 */
	static std::vector<std::string> GetVersionTables()
	{
		return {
			"db_version",
			"schema_migrations",
			"inventory_versions",
		};
	}

	/**
	 * @description Gets all player bot tables
	 * @note These tables have no content in the PEQ daily dump
	 *
	 * @return
	 */
	static std::vector<std::string> GetBotTables()
	{
		return {
			"bot_blocked_buffs",
			"bot_buffs",
			"bot_command_settings",
			"bot_create_combinations",
			"bot_data",
			"bot_heal_rotation_members",
			"bot_heal_rotation_targets",
			"bot_heal_rotations",
			"bot_inspect_messages",
			"bot_inventories",
			"bot_owner_options",
			"bot_pet_buffs",
			"bot_pet_inventories",
			"bot_pets",
			"bot_settings",
			"bot_spell_casting_chances",
			"bot_spell_settings",
			"bot_spells_entries",
			"bot_stances",
			"bot_timers"
		};
	}

	static std::vector<std::string> GetMercTables()
	{
		return {
			"merc_armorinfo",
			"merc_equipment_templates",
			"merc_merchant_entries",
			"merc_merchant_template_entries",
			"merc_merchant_templates",
			"merc_name_types",
			"merc_npc_types",
			"merc_spell_list_entries",
			"merc_spell_lists",
			"merc_stance_entries",
			"merc_stats",
			"merc_subtypes",
			"merc_templates",
			"merc_types",
			"merc_weaponinfo"
		};
	}

}
