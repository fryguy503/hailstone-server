#pragma once

#include "common/database/character_maintenance.h"
#include "common/database_schema.h"
#include "cppunit/cpptest.h"

#include <algorithm>
#include <string>
#include <vector>

class CharacterMaintenanceTest : public Test::Suite {
public:
	CharacterMaintenanceTest()
	{
		TEST_ADD(CharacterMaintenanceTest::Ownership);
		TEST_ADD(CharacterMaintenanceTest::Training);
		TEST_ADD(CharacterMaintenanceTest::Restore);
		TEST_ADD(CharacterMaintenanceTest::RestoreFailure);
		TEST_ADD(CharacterMaintenanceTest::LostCommit);
	}

private:
	struct Result {
		bool ok = true;
		uint32_t count = 0;
		bool Success() const { return ok; }
		uint32_t RowCount() const { return count; }
		uint32_t RowsAffected() const { return count; }
	};
	struct Session {
		bool begin = true;
		bool commit = true;
		int commits = 0;
		int rollbacks = 0;
		std::string fail_at;
		std::string override_at;
		uint32_t override_count = 0;
		std::vector<std::string> statements;

		Result TransactionBeginStrict() { return {begin}; }
		Result TransactionCommitStrict() { ++commits; return {commit}; }
		void TransactionRollbackStrict() { ++rollbacks; }
		std::string Escape(const std::string& value) { return value; }

		Result QueryDatabase(const std::string& sql, bool retry)
		{
			statements.push_back(sql);
			auto has = [&](const std::string& part) { return sql.find(part) != std::string::npos; };
			if (retry || (!fail_at.empty() && has(fail_at))) return {false};
			if (!override_at.empty() && has(override_at)) return {true, override_count};
			if (has("information_schema.TABLES")) {
				return {true, 1u + static_cast<uint32_t>(std::count(sql.begin(), sql.end(), ','))};
			}
			if (has("s.guid<>0") || has("HAVING COUNT(*)>1")) return {true, 0};
			if (has("SELECT slotid") || has("INSERT INTO inventory (")) return {true, 3};
			if (has("SELECT slot_id") || has("DELETE FROM inventory") || has("INSERT INTO inventory_snapshots")) {
				return {true, 2};
			}
			return {true, 1};
		}
		bool Saw(const std::string& needle) const
		{
			for (const auto& statement : statements) {
				if (statement.find(needle) != std::string::npos) return true;
			}
			return false;
		}
	};

	static hs::db::maintenance::SnapshotOwner Owner()
	{
		return {7, 13, true, 17, "zone", 3};
	}

	void Ownership()
	{
		namespace m = hs::db::maintenance;
		auto keys = DatabaseSchema::GetCharacterTables();
		TEST_ASSERT(keys.at("corpses") == "charid");
		TEST_ASSERT(keys.at("pet_buffs") == "character_id");
		TEST_ASSERT(keys.at("instance_list_player") == "charid");
		TEST_ASSERT(!keys.contains("guilds"));
		TEST_ASSERT(!keys.contains("parcel_contents"));
		TEST_ASSERT(!keys.contains("corpse_items"));
		Session db;
		TEST_ASSERT(m::DeleteChildren(db, 7));
		TEST_ASSERT(db.Saw("corpse_id IN (SELECT id FROM corpses WHERE charid=7)"));
		TEST_ASSERT(db.Saw("parcels_id IN (SELECT id FROM parcel_deliveries WHERE char_id=7)"));
		Session failed;
		failed.fail_at = "parcels_id IN";
		{
			m::Transaction tx(failed);
			TEST_ASSERT(!m::DeleteChildren(failed, 7));
		}
		TEST_ASSERT(failed.rollbacks == 1 && failed.commits == 0);
	}

	void Training()
	{
		namespace m = hs::db::maintenance;
		Session db;
		TEST_ASSERT(!m::CopyTraining(db, 7, 7));
		TEST_ASSERT(m::CopyTraining(db, 7, 91));
		TEST_ASSERT(db.Saw("SELECT 91,slot_id,spell_id"));
		TEST_ASSERT(db.Saw("WHERE id=7 FOR UPDATE"));
		for (const auto* forbidden : {"DELETE", "REPLACE", "inventory", "currency", "corpse", "parcel",
		                              "alternate_abilities", "guild", "reward", "account"}) {
			TEST_ASSERT(!db.Saw(forbidden));
		}
		Session failed;
		failed.fail_at = "INSERT INTO";
		{
			m::Transaction tx(failed);
			TEST_ASSERT(!m::CopyTraining(failed, 7, 91));
		}
		TEST_ASSERT(failed.rollbacks == 1 && failed.commits == 0);
	}

	void Restore()
	{
		Session db;
		TEST_ASSERT(hs::db::maintenance::RestoreSnapshot(db, Owner(), 100, 200));
		TEST_ASSERT(db.commits == 1 && db.rollbacks == 0);
		TEST_ASSERT(db.Saw("c.character_id=7 AND c.account_id=13"));
		TEST_ASSERT(db.Saw("c.holder_epoch=3 AND c.lease_token=17 FOR UPDATE"));
		TEST_ASSERT(db.Saw("WHERE charid=7 AND time_index=100 FOR UPDATE"));
		TEST_ASSERT(db.Saw("SELECT 200,character_id"));
		TEST_ASSERT(db.Saw("DELETE FROM inventory WHERE character_id=7"));
		TEST_ASSERT(db.Saw("guid FROM inventory_snapshots WHERE charid=7 AND time_index=100"));
	}

	void RestoreFailure()
	{
		namespace m = hs::db::maintenance;
		for (const auto* failure : {"information_schema.TABLES", "hs_character_online", "SELECT id FROM",
		                            "SELECT slotid", "SELECT slot_id", "INSERT INTO inventory_snapshots",
		                            "DELETE FROM inventory", "INSERT INTO inventory ("}) {
			Session db;
			db.fail_at = failure;
			TEST_ASSERT(!m::RestoreSnapshot(db, Owner(), 100, 200));
			TEST_ASSERT(db.commits == 0 && db.rollbacks == 1);
		}
		for (const auto* field : {"hs_character_online", "SELECT id FROM", "SELECT slotid", "information_schema.TABLES",
		                          "INSERT INTO inventory_snapshots", "DELETE FROM inventory", "INSERT INTO inventory ("}) {
			Session db;
			db.override_at = field;
			TEST_ASSERT(!m::RestoreSnapshot(db, Owner(), 100, 200));
			TEST_ASSERT(db.commits == 0 && db.rollbacks == 1);
		}
		for (const auto* conflict : {"JOIN inventory i", "JOIN shared_bank", "HAVING COUNT(*)>1"}) {
			Session db;
			db.override_at = conflict;
			db.override_count = 1;
			TEST_ASSERT(!m::RestoreSnapshot(db, Owner(), 100, 200));
			TEST_ASSERT(!db.Saw("DELETE FROM inventory"));
		}
		Session db;
		db.begin = false;
		TEST_ASSERT(!m::RestoreSnapshot(db, Owner(), 100, 200));
		TEST_ASSERT(db.statements.empty() && db.commits == 0 && db.rollbacks == 0);
	}

	void LostCommit()
	{
		Session db;
		db.commit = false;
		TEST_ASSERT(!hs::db::maintenance::RestoreSnapshot(db, Owner(), 100, 200));
		TEST_ASSERT(db.commits == 1 && db.rollbacks == 0);
	}
};
