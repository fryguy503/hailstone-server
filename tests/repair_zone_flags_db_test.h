#pragma once

#include "hs-control/api/repair.h"
#include "hs-control/api/guilds.h"

inline void TestRepairZoneFlags(hs::control::WorkerContext& ctx)
{
	using namespace hs::control::api;
	const auto sql = [&](const std::string& statement) {
		Check(ctx.db.QueryDatabase(statement).Success(), "zone flags fixture SQL");
	};
	sql("ALTER TABLE zone ADD COLUMN id INT DEFAULT 0, ADD COLUMN version INT DEFAULT 0,"
		"ADD COLUMN short_name VARCHAR(32), ADD COLUMN long_name VARCHAR(100), ADD COLUMN flag_needed VARCHAR(64)");
	sql("INSERT INTO zone(zoneidnumber,id,short_name,long_name,flag_needed) VALUES"
		"(9301,9301,'flagged','Flagged Zone','1'),(9302,9302,'open','Open Zone','0')");
	sql("INSERT INTO character_data(id,name) VALUES(9301,'FlagHero')");
	sql("CREATE TABLE zone_flags(charID INT NOT NULL,zoneID INT NOT NULL,PRIMARY KEY(charID,zoneID)) ENGINE=InnoDB");
	const auto call = [&](bool grant, json zones, bool online = false) {
		hs::audit::Entry entry;
		entry.action = "repair.zone_flags";
		entry.target_type = "zone_flags";
		entry.admin_id = 1;
		entry.admin_name = "fixture";
		entry.role = "admin";
		entry.request_id = "zone-flags-fixture";
		return RepairZoneFlags(ctx, {{"character",9301},{"zones",zones},{"grant",grant},{"reason","access request"}},
			entry, 15, online);
	};
	const auto count = [&]() {
		auto rows = ctx.db.QueryDatabase("SELECT COUNT(*) FROM zone_flags WHERE charID=9301");
		Check(rows.Success() && rows.RowCount() == 1, "flag count");
		return std::string(rows.begin()[0]);
	};
	json oversized = json::array();
	for (int i = 0; i < 101; ++i) oversized.push_back(9301);
	Check(call(true, oversized).status == 400 && count() == "0", "zone flag batch limit");
	Check(call(true, {9301}, true).status == 409 && count() == "0", "world online refusal");
	sql("INSERT INTO hs_holders(holder_id,kind,epoch,machine,pid,build,started_at,heartbeat_at) "
		"VALUES('flag-fixture',2,1,'fixture',1,'fixture',NOW(3),NOW(3))");
	sql("INSERT INTO hs_character_online(character_id,account_id,state,holder_id,holder_epoch,lease_token,"
		"zone_id,instance_id,session_id,acquired_at,updated_at) VALUES(9301,42,1,'flag-fixture',1,1,9301,0,1,NOW(3),NOW(3))");
	Check(call(true, {9301}).status == 409 && count() == "0", "live lease refusal");
	sql("DELETE FROM hs_character_online WHERE character_id=9301");
	sql("DELETE FROM hs_holders WHERE holder_id='flag-fixture'");
	Check(call(true, {9301,999999}).status == 404 && count() == "0", "unknown zone rejects entire batch");
	Check(call(false, {999999}).status == 404 && count() == "0", "unknown revoke refused");
	const auto grant = call(true, {9301,9301,9302});
	Check(grant.status == 200 && count() == "2" && json::parse(grant.body).at("warnings").size() == 1, "grant with duplicate and warning");
	Check(call(true,{9301}).status == 200 && count() == "2", "duplicate grant is idempotent");
	const auto read = RepairZoneFlagsRead(ctx, 9301);
	Check(read.status == 200, "read zone access");
	bool found = false;
	const auto read_body = json::parse(read.body);
	for (const auto& zone : read_body.at("zones")) {
		if (zone.at("id") == 9301) found = zone.at("granted") == true && zone.at("required") == true &&
			zone.at("long_name") == "Flagged Zone";
	}
	Check(found, "read flagged zone and names");
	Check(call(false,{9301}).status == 200 && count() == "1", "revoke granted zone");
	Check(call(false,{9301}).status == 200 && count() == "1", "revoke missing flag is idempotent");
	auto audits = ctx.db.QueryDatabase("SELECT `before`,`after`,message FROM hs_audit_log WHERE "
		"action='repair.zone_flags.grant' AND target_key='9301' AND result='ok' ORDER BY id");
	Check(audits.Success() && audits.RowCount() == 2, "both grants audited");
	Check(json::parse(audits.begin()[0]).at("zones").empty() &&
		json::parse(audits.begin()[1]).at("zones").size() == 2 &&
		std::string(audits.begin()[2]) == "access request", "grant audit before after and reason");
	auto denied = ctx.db.QueryDatabase("SELECT COUNT(*) FROM hs_audit_log WHERE target_key='9301' "
		"AND action='repair.zone_flags.grant' AND result='denied'");
	Check(denied.Success() && std::string(denied.begin()[0]) == "3", "refusals audited");
	sql("DROP TABLE zone_flags");
	sql("DELETE FROM character_data WHERE id=9301");
	sql("DELETE FROM zone WHERE zoneidnumber IN (9301,9302)");
	sql("ALTER TABLE zone DROP COLUMN id, DROP COLUMN version, DROP COLUMN short_name,"
		"DROP COLUMN long_name, DROP COLUMN flag_needed");
}

inline void TestGuildView(hs::control::WorkerContext& ctx)
{
	using namespace hs::control::api;
	const auto sql = [&](const std::string& statement) {
		Check(ctx.db.QueryDatabase(statement).Success(), "guild fixture SQL");
	};
	sql("ALTER TABLE character_data ADD COLUMN level INT DEFAULT 1, ADD COLUMN `class` INT DEFAULT 1,"
		"ADD COLUMN last_login INT UNSIGNED DEFAULT 0");
	sql("INSERT INTO character_data(id,name,level,`class`,last_login) VALUES(9301,'GuildHero',50,2,12345)");
	sql("CREATE TABLE guilds(id INT PRIMARY KEY,name VARCHAR(64),leader INT,motd TEXT,tribute INT,favor INT)");
	sql("CREATE TABLE guild_members(char_id INT PRIMARY KEY,guild_id INT,`rank` INT,total_tribute INT,tribute_enable INT,public_note TEXT)");
	sql("CREATE TABLE guild_ranks(guild_id INT,`rank` INT,title VARCHAR(64))");
	sql("CREATE TABLE guild_permissions(guild_id INT,perm_id INT,permission INT)");
	sql("CREATE TABLE guild_bank(guild_id INT,item_id INT)");
	sql("CREATE TABLE guild_tributes(guild_id INT PRIMARY KEY,tribute_id_1 INT,tribute_id_1_tier INT,"
		"tribute_id_2 INT,tribute_id_2_tier INT,time_remaining INT,enabled INT)");
	sql("INSERT INTO guilds VALUES(9301,'Guild_One',9301,'Public message',1,99),(9302,'GuildXOne',0,'',0,0)");
	sql("INSERT INTO guild_members VALUES(9301,9301,1,50,1,'private note')");
	sql("INSERT INTO guild_ranks VALUES(9301,1,'Leader')");
	sql("INSERT INTO guild_permissions VALUES(9301,7,128)");
	sql("INSERT INTO guild_bank VALUES(9301,123),(9301,124)");
	sql("INSERT INTO guild_tributes VALUES(9301,5,1,6,2,100,1)");
	auto response = GuildSearch(ctx, "_", 0);
	Check(response.status == 200 && json::parse(response.body).at("guilds").size() == 1, "guild LIKE escapes underscore");
	response = GuildDetail(ctx, 9301, 0);
	Check(response.status == 200, "guild detail");
	const auto body = json::parse(response.body);
	Check(body.at("bank_count") == 2 && body.at("leader_name") == "GuildHero" && body.at("favor") == 99 && body.at("active_tribute").at("id_1") == 5 &&
		body.at("members").at(0).at("last_login") == 12345 && body.at("permissions").at(0).at("name") == "Invite members" &&
		response.body.find("private note") == std::string::npos && response.body.find("item_id") == std::string::npos,
		"guild detail includes public metadata only");
	Check(json::parse(CharacterGuild(ctx,9301).body).at("id") == 9301, "character guild lookup");
	Check(GuildDetail(ctx,999999,0).status == 404, "unknown guild");
	for (int id = 9400; id < 9501; ++id)
		sql(fmt::format("INSERT INTO guild_members(char_id,guild_id,`rank`) VALUES({},9301,1)", id));
	response = GuildDetail(ctx,9301,0);
	Check(response.status == 200 && json::parse(response.body).at("members").size() == 100 &&
		json::parse(response.body).at("more") == true, "guild members first page");
	response = GuildDetail(ctx,9301,100);
	Check(response.status == 200 && json::parse(response.body).at("members").size() == 2 &&
		json::parse(response.body).at("more") == false, "guild members last page");
	sql("DROP TABLE guild_members,guilds,guild_ranks,guild_permissions,guild_bank,guild_tributes");
	sql("DELETE FROM character_data WHERE id=9301");
	sql("ALTER TABLE character_data DROP COLUMN level,DROP COLUMN `class`,DROP COLUMN last_login");
}
