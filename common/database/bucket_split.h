#pragma once

#include "common/database/db_roles.h"

#include <cstdint>
#include <string>

namespace hs::db::bucket_split {

// Match DataBucket::SetData: character, account, NPC, bot, zone, global. A row with both an NPC
// and a bot belongs to the NPC, unless a character or account wins first.
constexpr bool PlayerScoped(uint64_t character, uint64_t account, uint32_t npc, uint32_t bot)
{
	return character != 0 || account != 0 || (npc == 0 && bot != 0);
}

// Legacy account_id is nullable. Repository reads treat NULL as zero.
inline constexpr const char* RuntimeRows =
	"character_id = 0 AND COALESCE(account_id, 0) = 0 AND (npc_id > 0 OR bot_id = 0)";

struct MoveResult {
	std::string error;
	uint32_t    moved = 0;
};

// One connection, including when the runtime table is on another schema. Keep DDL outside
// this transaction. The connection can also be a scripted one for the offline failure tests.
template<class Db>
MoveResult MoveRuntimeRows(Db& db)
{
	// On ordinary boots there is nothing to move. Avoid locking player rows on this path.
	const std::string pending = std::string("SELECT 1 FROM data_buckets WHERE ") + RuntimeRows;
	auto probe = db.QueryDatabase(pending + " LIMIT 1", false);
	if (!probe.Success()) return {"cannot inspect legacy data buckets"};
	if (!probe.RowCount()) return {};

	if (!db.TransactionBeginStrict().Success()) return {"cannot start a strict bucket transaction"};
	auto fail = [&](const char* why) -> MoveResult {
		db.TransactionRollbackStrict();
		return {why};
	};

	// Pin both table definitions before checking engines. Without InnoDB a rollback could leave
	// a copy in both tables or remove a row from Player before the new copy is durable.
	auto opened = db.QueryDatabase(std::string("SELECT 1 FROM data_buckets CROSS JOIN runtime_data_buckets WHERE 0"), false);
	if (!opened.Success()) return fail("cannot open both bucket tables");
	const auto& runtime = Schema(Role::Runtime);
	const std::string schema = runtime.empty() ? "DATABASE()" : "'" + db.Escape(runtime) + "'";
	auto engines = db.QueryDatabase(
		"SELECT TABLE_NAME FROM information_schema.TABLES WHERE TABLE_TYPE='BASE TABLE' AND ENGINE='InnoDB' "
		"AND ((TABLE_SCHEMA=DATABASE() AND TABLE_NAME='data_buckets') OR "
		"(TABLE_SCHEMA=" + schema + " AND TABLE_NAME='runtime_data_buckets'))", false);
	if (!engines.Success() || engines.RowCount() != 2) return fail("both bucket tables must be InnoDB base tables");

	// Lock the selected rows before copying. Never overwrite a possibly newer runtime bucket.
	// If another writer inserts a matching row under READ COMMITTED, the counts must still agree.
	auto locked = db.QueryDatabase(pending + " FOR UPDATE", false);
	if (!locked.Success()) return fail("cannot lock legacy runtime buckets");
	auto copied = db.QueryDatabase(
		std::string("INSERT INTO runtime_data_buckets (`key`, `value`, expires, account_id, character_id, npc_id, "
		            "bot_id, zone_id, instance_id) SELECT `key`, `value`, expires, COALESCE(account_id, 0), "
		            "character_id, npc_id, bot_id, zone_id, instance_id FROM data_buckets WHERE ") + RuntimeRows, false);
	if (!copied.Success()) return fail("cannot copy legacy runtime buckets, check for conflicting keys");
	if (copied.RowsAffected() != locked.RowCount()) return fail("bucket count changed during copy");

	auto removed = db.QueryDatabase(std::string("DELETE FROM data_buckets WHERE ") + RuntimeRows, false);
	if (!removed.Success() || removed.RowsAffected() != locked.RowCount()) return fail("bucket removal failed or count changed");
	if (!db.TransactionCommitStrict().Success()) return {"bucket commit unconfirmed, check both tables before retrying"};
	return {"", removed.RowsAffected()};
}

} // namespace hs::db::bucket_split
