#pragma once

// The four databases (docs/server/databases.md): every table belongs to one role, by how it behaves.
//
//   Player   accounts, characters, inventory, money, corpses, bazaar, parcels, lockouts ... (losing it is unacceptable)
//   Content  NPCs, items, spells, loot, spawns, zones, quests (rebuilt from the git export; content_db)
//   Runtime  respawn timers, spawn conditions, temporary merchant stock, instances, dynamic zones (losing it resets
//            them)
//   Logs     player events, petitions, bug reports (losing it loses history only)
//
// Version 1 uses four schemas on one MariaDB server. Character and Content have separate default
// connections. A single connection can join or transact across roles through qualified SQL.
// utils/db/hs_layout.py imports a stopped restore and stages the matching configuration.

#include <string>
#include <string_view>
#include <vector>

namespace hs::db {

enum class Role { Player, Content, Runtime, Logs };

// The role of a table; Player for every table not listed elsewhere (the safe default: strictest durability).
Role TableRole(std::string_view table);
const char* RoleName(Role role);

// The tables of a role that move to their own schema (Runtime, Logs); empty for Player and Content.
const std::vector<std::string>& RoleTables(Role role);
// External history follows the Logs role without acquiring game account privileges.
const std::vector<std::string>& ExternalLogs();

// Where each role's tables live: an empty schema is the player schema (not split).
void Configure(std::string runtime_schema, std::string logs_schema, bool compact_names = false,
               std::string character_schema = {}, std::string content_schema = {});
bool V1Configured();

// Catalog queries and operations that require a real base table must use its physical name.
// Accept a historical identifier at the import boundary. Native repositories use physical names.
std::string PhysicalName(std::string_view logical);
const std::string& Schema(Role role);
bool Split();

// A table's name for SQL: schema-qualified when its role has its own schema, else the bare name.
std::string Table(std::string_view table);

// Route known table operands on the selected connection. Field names, quoted data and explicit schemas
// stay intact. Qualify complex SQL and metadata queries explicitly. False leaves out unchanged.
bool QualifyTables(std::string_view sql, std::string& out, std::string_view connection = {});

} // namespace hs::db
