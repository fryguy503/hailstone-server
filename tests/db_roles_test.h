#pragma once

// The four databases' table roles and the SQL qualifier (common/database/db_roles.h).

#include "common/database/bucket_split.h"
#include "common/database/db_roles.h"
#include "cppunit/cpptest.h"

#include <string>

class DbRolesTest : public Test::Suite {
public:
	DbRolesTest()
	{
		TEST_ADD(DbRolesTest::RolesTest);
		TEST_ADD(DbRolesTest::PhysicalNamesTest);
		TEST_ADD(DbRolesTest::NotSplitTest);
		TEST_ADD(DbRolesTest::V1Test);
		TEST_ADD(DbRolesTest::QualifyTest);
		TEST_ADD(DbRolesTest::LeftAloneTest);
		TEST_ADD(DbRolesTest::BucketScopeTest);
		TEST_ADD(DbRolesTest::BucketMoveTest);
		TEST_ADD(DbRolesTest::BucketFailuresTest);
	}

	~DbRolesTest() override { hs::db::Configure("", ""); }

private:
	static std::string Q(const std::string& sql)
	{
		std::string out;
		return hs::db::QualifyTables(sql, out) ? out : sql;
	}

	void RolesTest()
	{
		TEST_ASSERT(hs::db::TableRole("respawn_times") == hs::db::Role::Runtime);
		TEST_ASSERT(hs::db::TableRole("instance_list_player") == hs::db::Role::Runtime);
		TEST_ASSERT(hs::db::TableRole("player_event_logs") == hs::db::Role::Logs);
		TEST_ASSERT(hs::db::TableRole("petitions") == hs::db::Role::Logs);
		TEST_ASSERT(hs::db::TableRole("hs_event_summaries") == hs::db::Role::Logs); // D5-14 (step5-plan.md 1.6)
		TEST_ASSERT(hs::db::TableRole("hs_process_events") == hs::db::Role::Logs); // H5-6 (step5-plan.md 1.6)
		TEST_ASSERT(hs::db::TableRole("hs_zone_incidents") == hs::db::Role::Logs);
		TEST_ASSERT(hs::db::TableRole("hs_zone_hosts") == hs::db::Role::Runtime); // H5-7 (step5-plan.md 1.6)
		TEST_ASSERT(hs::db::TableRole("hs_zone_placement") == hs::db::Role::Runtime); // H5-7
		TEST_ASSERT(hs::db::TableRole("hs_reload_generations") == hs::db::Role::Runtime); // D5-8 (step5-plan.md 1.6)
		// Items, money and progress stay with the player.
		TEST_ASSERT(hs::db::TableRole("character_data") == hs::db::Role::Player);
		TEST_ASSERT(hs::db::TableRole("world_container_items") == hs::db::Role::Player);
		TEST_ASSERT(hs::db::TableRole("zone_flags") == hs::db::Role::Player);
		TEST_ASSERT(hs::db::TableRole("trader") == hs::db::Role::Player);
	}

	void PhysicalNamesTest()
	{
		using namespace hs::db;
		Configure("runtime", "logs");
		TEST_ASSERT_EQUALS(PhysicalName("character_data"), std::string("character_data"));
		Configure("runtime", "logs", true);
		TEST_ASSERT_EQUALS(PhysicalName("character_data"), std::string("characters"));
		TEST_ASSERT_EQUALS(PhysicalName("character_alt_currency"), std::string("alt_currency"));
		TEST_ASSERT_EQUALS(PhysicalName("character_spells"), std::string("spellbook"));
		TEST_ASSERT_EQUALS(PhysicalName("spells_new"), std::string("spells"));
		TEST_ASSERT_EQUALS(PhysicalName("character_inventory"), std::string("legacy_inventory"));
		TEST_ASSERT_EQUALS(PhysicalName("inventory"), std::string("inventory"));
		TEST_ASSERT_EQUALS(PhysicalName("character_extension"), std::string("character_extension"));
		TEST_ASSERT_EQUALS(PhysicalName("character_id"), std::string("character_id"));
		Configure("", "");
		TEST_ASSERT_EQUALS(PhysicalName("spells_new"), std::string("spells_new"));
	}

	void NotSplitTest()
	{
		hs::db::Configure("", "");
		std::string out;
		TEST_ASSERT(!hs::db::Split());
		TEST_ASSERT(!hs::db::QualifyTables("SELECT * FROM respawn_times", out));
		TEST_ASSERT_EQUALS(hs::db::Table("respawn_times"), std::string("respawn_times"));
	}

	void V1Test()
	{
		using namespace hs::db;
		Configure("rt", "log", true, "player", "PLAYER");
		TEST_ASSERT(!V1Configured());
		Configure("rt", "log", true, "player", "content");
		TEST_ASSERT(V1Configured());
		TEST_ASSERT_EQUALS(Table("spells"), std::string("`content`.`spells`"));
		TEST_ASSERT_EQUALS(Table("merchantlist"), std::string("`content`.`merchant_stock`"));
		TEST_ASSERT_EQUALS(Table("merchantlist_temp"), std::string("`rt`.`merchant_resale_stock`"));
		TEST_ASSERT_EQUALS(Table("merc_inventory"), std::string("`content`.`merc_equipment_templates`"));
		TEST_ASSERT_EQUALS(Table("sharedbank"), std::string("shared_bank"));
		TEST_ASSERT_EQUALS(Table("object_contents"), std::string("world_container_items"));
		TEST_ASSERT_EQUALS(Table("spawn_event_schedules"), std::string("`rt`.`spawn_event_schedules`"));
		TEST_ASSERT_EQUALS(Table("qs_player_speech"), std::string("`log`.`qs_player_speech`"));
		TEST_ASSERT_EQUALS(Table("trader_audit"), std::string("`log`.`trader_audit`"));
		TEST_ASSERT_EQUALS(Table("qs_player_aa_rate_hourly"), std::string("`log`.`qs_player_aa_rate_hourly`"));
		TEST_ASSERT_EQUALS(Q("SELECT zone, a.name FROM characters a JOIN zone z ON z.zoneidnumber=a.zone_id "
		                     "JOIN instance_list i ON i.id=a.instance_id LEFT JOIN player_event_logs l ON l.id=a.id"),
			std::string("SELECT zone, a.name FROM characters a JOIN `content`.`zone` z ON z.zoneidnumber=a.zone_id "
			            "JOIN `rt`.`instance_list` i ON i.id=a.instance_id LEFT JOIN `log`.`player_event_logs` l ON l.id=a.id"));
		TEST_ASSERT_EQUALS(Q("INSERT INTO instance_list (zone) VALUES (?) ON DUPLICATE KEY UPDATE zone=VALUES(zone)"),
			std::string("INSERT INTO `rt`.`instance_list` (zone) VALUES (?) ON DUPLICATE KEY UPDATE zone=VALUES(zone)"));
		TEST_ASSERT_EQUALS(Q("SELECT 'FROM items', zone FROM (SELECT zone FROM instance_list) items, spells /* JOIN zone */"),
			std::string("SELECT 'FROM items', zone FROM (SELECT zone FROM `rt`.`instance_list`) items, `content`.`spells` /* JOIN zone */"));
		std::string out;
		TEST_ASSERT(QualifyTables("SELECT 1 FROM merchant_stock, merchant_resale_stock, shared_bank, world_container_items",
		                          out, "content"));
		TEST_ASSERT_EQUALS(out, std::string("SELECT 1 FROM merchant_stock, `rt`.`merchant_resale_stock`, "
		                                    "`player`.`shared_bank`, `player`.`world_container_items`"));
		TEST_ASSERT(QualifyTables("SELECT 1 FROM spells, characters WHERE spells.id=?", out, "content"));
		TEST_ASSERT_EQUALS(out, std::string("SELECT 1 FROM spells, `player`.`characters` WHERE spells.id=?"));
		TEST_ASSERT(!QualifyTables("SELECT items, zone FROM `other`.`spells` WHERE id=?", out, "player"));
		Configure("", "");
	}

	void QualifyTest()
	{
		hs::db::Configure("peq_runtime", "peq_logs");
		TEST_ASSERT_EQUALS(hs::db::Table("respawn_times"), std::string("`peq_runtime`.`respawn_times`"));
		TEST_ASSERT_EQUALS(hs::db::Table("character_data"), std::string("character_data"));
		TEST_ASSERT_EQUALS(Q("SELECT start, duration FROM respawn_times WHERE id = 5"),
		                   std::string("SELECT start, duration FROM `peq_runtime`.`respawn_times` WHERE id = 5"));
		TEST_ASSERT_EQUALS(Q("INSERT INTO `player_event_logs` (a) VALUES (1)"),
		                   std::string("INSERT INTO `peq_logs`.`player_event_logs` (a) VALUES (1)"));
		// A comma list, a join with a player table, and column references by the table's own name.
		TEST_ASSERT_EQUALS(
			Q("SELECT instance_list.id FROM instance_list, instance_list_player, character_data WHERE "
			  "instance_list.id = instance_list_player.id"),
			std::string("SELECT instance_list.id FROM `peq_runtime`.`instance_list`, `peq_runtime`.`instance_list_player`, "
			            "character_data WHERE instance_list.id = instance_list_player.id"));
		// Multi-table delete: the target names the table too.
		TEST_ASSERT_EQUALS(Q("DELETE dynamic_zone_members FROM dynamic_zone_members INNER JOIN dynamic_zones ON "
		                     "dynamic_zone_members.dynamic_zone_id = dynamic_zones.id"),
		                   std::string("DELETE `peq_runtime`.`dynamic_zone_members` FROM `peq_runtime`.`dynamic_zone_members` "
		                               "INNER JOIN `peq_runtime`.`dynamic_zones` ON "
		                               "dynamic_zone_members.dynamic_zone_id = dynamic_zones.id"));
		// A subquery's alias or an AS alias with a table's name is not the table.
		TEST_ASSERT_EQUALS(Q("SELECT 1 FROM dynamic_zones LEFT JOIN (SELECT dynamic_zone_id FROM dynamic_zone_members) "
		                     "dynamic_zone_members ON dynamic_zone_members.dynamic_zone_id = dynamic_zones.id"),
		                   std::string("SELECT 1 FROM `peq_runtime`.`dynamic_zones` LEFT JOIN (SELECT dynamic_zone_id FROM "
		                               "`peq_runtime`.`dynamic_zone_members`) dynamic_zone_members ON "
		                               "dynamic_zone_members.dynamic_zone_id = dynamic_zones.id"));
		TEST_ASSERT_EQUALS(Q("SELECT COUNT(*) AS reports FROM character_data"),
		                   std::string("SELECT COUNT(*) AS reports FROM character_data"));
		// Upper case is still the table.
		TEST_ASSERT_EQUALS(Q("UPDATE PETITIONS SET x = 1"), std::string("UPDATE `peq_logs`.`petitions` SET x = 1"));
	}

	void LeftAloneTest()
	{
		hs::db::Configure("peq_runtime", "");
		std::string out;
		// Names inside string literals and comments, already-qualified names, and longer words.
		TEST_ASSERT(!hs::db::QualifyTables("SHOW TABLES LIKE 'respawn_times'", out));
		TEST_ASSERT(!hs::db::QualifyTables("SELECT 1 FROM `peq_runtime`.`respawn_times`", out));
		TEST_ASSERT(!hs::db::QualifyTables("SELECT 1 FROM peq.respawn_times_old", out));
		TEST_ASSERT(!hs::db::QualifyTables("SELECT 1 -- respawn_times\nFROM character_data", out));
		TEST_ASSERT(!hs::db::QualifyTables("SELECT \"it's respawn_times\" FROM character_data", out));
		// A logs table with no logs schema stays bare.
		TEST_ASSERT(!hs::db::QualifyTables("SELECT * FROM petitions", out));
		hs::db::Configure("", "");
	}

	void BucketScopeTest()
	{
		using hs::db::bucket_split::PlayerScoped;
		TEST_ASSERT(PlayerScoped(1, 0, 2, 0));
		TEST_ASSERT(PlayerScoped(0, 1, 2, 0));
		TEST_ASSERT(PlayerScoped(0, 0, 0, 1));
		TEST_ASSERT(!PlayerScoped(0, 0, 1, 1));
		TEST_ASSERT(!PlayerScoped(0, 0, 1, 0));
		TEST_ASSERT(!PlayerScoped(0, 0, 0, 0));
	}

	// Faults can be injected at every step, including success with the wrong affected-row count.
	struct BucketDb {
		struct Result {
			bool     ok;
			uint32_t rows;
			bool Success() const { return ok; }
			uint32_t RowCount() const { return rows; }
			uint32_t RowsAffected() const { return rows; }
		};
		std::string              fail;
		std::vector<std::string> sent;
		uint32_t                 pending = 1;
		uint32_t                 engines = 2;
		uint32_t                 copied = 3;
		uint32_t                 removed = 3;

		std::string Escape(const std::string& name) { return name; }
		Result TransactionBeginStrict() { return Send("BEGIN", 0); }
		Result TransactionCommitStrict() { return Send("COMMIT", 0); }
		void TransactionRollbackStrict() { Send("ROLLBACK", 0); }

		Result Send(const std::string& sql, uint32_t rows)
		{
			sent.push_back(Q(sql));
			return {fail.empty() || sql.find(fail) == std::string::npos, rows};
		}

		Result QueryDatabase(const std::string& sql, bool retry)
		{
			if (retry) return {false, 0};
			if (sql.ends_with("LIMIT 1")) return Send(sql, pending);
			if (sql.find("information_schema") != std::string::npos) return Send(sql, engines);
			if (sql.ends_with("FOR UPDATE")) return Send(sql, 3);
			if (sql.starts_with("INSERT")) return Send(sql, copied);
			if (sql.starts_with("DELETE")) return Send(sql, removed);
			return Send(sql, 0);
		}
	};

	void BucketMoveTest()
	{
		using namespace hs::db::bucket_split;
		for (const std::string schema : {"", "peq_runtime"}) {
			hs::db::Configure(schema, "peq_logs");
			BucketDb db;
			auto result = MoveRuntimeRows(db);
			TEST_ASSERT(result.error.empty());
			TEST_ASSERT_EQUALS(result.moved, 3u);
			TEST_ASSERT_EQUALS(db.sent.size(), size_t(8));
			if (db.sent.size() != 8) continue;
			TEST_ASSERT_EQUALS(db.sent[1], std::string("BEGIN"));
			TEST_ASSERT(db.sent[3].find(schema.empty() ? "TABLE_SCHEMA=DATABASE() AND TABLE_NAME='runtime_data_buckets'"
			                                         : "TABLE_SCHEMA='peq_runtime' AND TABLE_NAME='runtime_data_buckets'") != std::string::npos);
			TEST_ASSERT(db.sent[4].ends_with("FOR UPDATE"));
			TEST_ASSERT(db.sent[5].starts_with(schema.empty() ? "INSERT INTO runtime_data_buckets" :
			                                                   "INSERT INTO `peq_runtime`.`runtime_data_buckets`"));
			TEST_ASSERT(db.sent[5].find("ON DUPLICATE KEY") == std::string::npos);
			TEST_ASSERT(db.sent[5].ends_with(RuntimeRows));
			TEST_ASSERT_EQUALS(db.sent[6], std::string("DELETE FROM data_buckets WHERE ") + RuntimeRows);
			TEST_ASSERT_EQUALS(db.sent[7], std::string("COMMIT"));

			db.pending = 0;
			db.sent.clear();
			TEST_ASSERT(MoveRuntimeRows(db).error.empty());
			TEST_ASSERT_EQUALS(db.sent.size(), size_t(1));
		}
		hs::db::Configure("", "");
	}

	void BucketFailuresTest()
	{
		using hs::db::bucket_split::MoveRuntimeRows;
		for (const std::string failure : {"LIMIT 1", "BEGIN", "CROSS JOIN", "information_schema", "FOR UPDATE",
		                                  "INSERT", "DELETE", "COMMIT", "engine", "copy count", "removal count"}) {
			BucketDb db;
			db.fail = failure;
			if (failure == "engine") db.engines = 1;
			if (failure == "copy count") db.copied = 2;
			if (failure == "removal count") db.removed = 4;
			auto result = MoveRuntimeRows(db);
			TEST_ASSERT(!result.error.empty());
			TEST_ASSERT_EQUALS(result.moved, 0u);
			if (failure == "LIMIT 1" || failure == "BEGIN" || failure == "COMMIT") {
				TEST_ASSERT(db.sent.back().ends_with(failure));
			} else {
				TEST_ASSERT_EQUALS(db.sent.back(), std::string("ROLLBACK"));
			}
		}
	}
};
