// Included by definitions_db_test.cpp after its helpers (Check, the fixture database).
// Database checks for hs::content::changes::CheckZoneRows.
#pragma once

#include "common/content_changes.h"

inline void TestZoneRows(DBcore& db)
{
	using namespace hs::content::changes;
	const auto sql = [&](const std::string& statement) {
		Check(db.QueryDatabase(statement).Success(), "zone rows fixture statement");
	};
	// temporary tables shadow the fixture's own zone and spawn2 for this connection only
	sql("CREATE TEMPORARY TABLE zone(id INT PRIMARY KEY, zoneidnumber INT, short_name VARCHAR(32), version INT)");
	sql("CREATE TEMPORARY TABLE spawn2(id INT PRIMARY KEY, zone VARCHAR(32), version INT)");
	for (const char* table : {"doors","traps","zone_points"})
		sql(std::string("CREATE TEMPORARY TABLE ") + table + "(id INT PRIMARY KEY,zone VARCHAR(32),version INT)");
	for (const char* table : {"ground_spawns","object"})
		sql(std::string("CREATE TEMPORARY TABLE ") + table + "(id INT PRIMARY KEY,zoneid INT,version INT)");
	sql("ALTER TABLE doors ADD doorid INT, ADD dest_zone VARCHAR(32), ADD triggerdoor INT");
	sql("INSERT INTO zone VALUES(1,10,'alpha',0),(2,10,'alpha',1),(3,20,'beta',0)");
	sql("INSERT INTO spawn2 VALUES(1,'alpha',1)");

	const auto row = [](const char* zone, const char* name, const char* version) {
		return std::string("{\"short_name\":\"") + name + "\",\"version\":\"" + version + "\",\"zoneidnumber\":\"" + zone +
		       "\"}";
	};
	const auto check = [&](const char* id, Op op, std::optional<std::string> before, std::optional<std::string> after) {
		RowChange c;
		c.table    = "zone";
		c.key      = std::string("{\"id\":\"") + id + "\"}";
		c.op       = op;
		c.base_row = std::move(before);
		c.new_row  = std::move(after);
		return CheckZoneRows(db, {c});
	};
	const auto added = [&](const char* values, const char* id) {
		sql(std::string("INSERT INTO zone VALUES(") + values + ")");
		auto result = check(id, Op::Insert, std::nullopt, std::string("{}"));
		sql(std::string("DELETE FROM zone WHERE id=") + id);
		return result;
	};

	Check(added("4,10,'alpha',2", "4").errors.empty(), "a new version of a zone is accepted");
	Check(added("4,10,'alpha',1", "4").errors.size() == 1, "a version the zone already has is refused");
	Check(added("4,30,'gamma',1", "4").errors.size() == 1, "a version without version 0 is refused");
	Check(added("4,30,'alpha',2", "4").errors.size() == 1, "another zone number for a short name is refused");
	Check(added("4,10,'gamma',2", "4").errors.size() == 1, "another short name for a zone number is refused");
	const auto fresh = added("4,30,'gamma',0", "4");
	Check(fresh.errors.empty() && fresh.warnings.size() == 1, "a new zone is accepted with a warning");

	Check(check("1", Op::Update, row("10", "alpha", "0"), row("10", "alpha", "0")).errors.empty(), "other edits pass");
	Check(check("1", Op::Update, row("10", "alpha", "0"), row("11", "gamma", "3")).errors.size() == 3,
		"number, name and version cannot change");
	Check(check("1", Op::Delete, row("10", "alpha", "0"), std::nullopt).errors.size() == 1, "version 0 stays");
	Check(check("2", Op::Delete, row("10", "alpha", "1"), std::nullopt).errors.size() == 1,
		"a version with spawn points stays");
	sql("DELETE FROM spawn2");
	Check(check("2", Op::Delete, row("10", "alpha", "1"), std::nullopt).errors.empty(), "an unused version can go");

	sql("INSERT INTO doors VALUES(1,'alpha',1,5,'NONE',0)");
	Check(!check("2",Op::Delete,row("10","alpha","1"),std::nullopt).errors.empty(),"placement prevents zone version deletion");
	std::string error;
	const auto install = [&](const char* table, std::vector<std::string> names, std::vector<std::string> keys) {
		std::vector<ColumnInfo> columns;
		for (const auto& name : names) {
			ColumnInfo c;
			c.name = name;
			c.data_type = c.column_type = "int";
			columns.push_back(c);
		}
		Check(InstallColumns(table,columns,keys,error),"install placement test descriptor");
	};
	install("doors",{"id","zone","version","doorid","dest_zone","triggerdoor"},{"id"});
	const auto placement_row = [&](const char* table, RowValues key, Op op = Op::Insert, RowValues before = {}) {
		RowChange c;
		c.table=table;
		c.key=CanonicalJson(key);
		c.op=op;
		if (op != Op::Insert) c.base_row=CanonicalJson(before);
		if (op != Op::Delete) c.new_row="{}";
		return CheckPlacementRows(db,{c});
	};
	const auto placement = [&](const char* id) { return placement_row("doors",{{"id",id}}); };
	Check(placement("1").errors.empty(),"valid door");
	sql("INSERT INTO doors VALUES(2,'alpha',1,5,'NONE',0)");
	Check(!placement("2").errors.empty(),"duplicate door number refused");
	sql("UPDATE doors SET doorid=6,dest_zone='missing' WHERE id=2");
	Check(!placement("2").errors.empty(),"missing destination refused");
	sql("UPDATE doors SET dest_zone='beta',version=99 WHERE id=2");
	Check(!placement("2").errors.empty(),"missing zone version refused");
	sql("UPDATE doors SET version=1,triggerdoor=99 WHERE id=2");
	Check(placement("2").errors.empty() && !placement("2").warnings.empty(),"missing trigger warns");
	sql("ALTER TABLE doors ADD min_expansion INT DEFAULT -1, ADD max_expansion INT DEFAULT -1");
	install("doors",{"id","zone","version","doorid","dest_zone","triggerdoor","min_expansion","max_expansion"},{"id"});
	sql("UPDATE doors SET min_expansion=0,max_expansion=2 WHERE id=1");
	sql("UPDATE doors SET doorid=5,min_expansion=3,max_expansion=4 WHERE id=2");
	Check(placement("2").errors.empty() && !placement("2").warnings.empty(),"disjoint expansion duplicates warn");
	sql("ALTER TABLE doors ADD content_flags VARCHAR(64) DEFAULT '', ADD content_flags_disabled VARCHAR(64) DEFAULT '', ADD keyitem INT DEFAULT 0");
	install("doors",{"id","zone","version","doorid","dest_zone","triggerdoor","min_expansion","max_expansion",
		"content_flags","content_flags_disabled","keyitem"},{"id"});
	sql("UPDATE doors SET min_expansion=-1,max_expansion=-1,content_flags='summer' WHERE id=1");
	sql("UPDATE doors SET min_expansion=-1,max_expansion=-1,content_flags_disabled='summer' WHERE id=2");
	Check(placement("2").errors.empty() && !placement("2").warnings.empty(),"opposing content flags separate doors");
	sql("CREATE TEMPORARY TABLE items(id INT PRIMARY KEY)");
	sql("UPDATE doors SET keyitem=1 WHERE id=2");
	Check(!placement("2").errors.empty(),"missing key item refused");
	sql("INSERT INTO items VALUES(1)");
	Check(placement("2").errors.empty(),"existing key item accepted");
	sql("DROP TEMPORARY TABLE items");
	sql("CREATE TEMPORARY TABLE dynamic_zone_templates(id INT PRIMARY KEY,zone_id INT,zone_version INT,return_zone_id INT,compass_zone_id INT)");
	install("dynamic_zone_templates",{"id","zone_id","zone_version","return_zone_id","compass_zone_id"},{"id"});
	sql("INSERT INTO dynamic_zone_templates VALUES(1,10,1,20,99)");
	Check(!placement_row("dynamic_zone_templates",{{"id","1"}}).errors.empty(),"missing compass zone refused");
	sql("UPDATE dynamic_zone_templates SET compass_zone_id=0,return_zone_id=99 WHERE id=1");
	Check(!placement_row("dynamic_zone_templates",{{"id","1"}}).errors.empty(),"missing return zone refused");
	sql("UPDATE dynamic_zone_templates SET return_zone_id=20 WHERE id=1");
	Check(placement_row("dynamic_zone_templates",{{"id","1"}}).errors.empty(),"valid template accepted");
	sql("DROP TEMPORARY TABLE dynamic_zone_templates");
	sql("ALTER TABLE zone_points ADD number INT, ADD target_zone_id INT");
	install("zone_points",{"id","zone","version","number","target_zone_id"},{"id"});
	sql("INSERT INTO zone_points VALUES(1,'alpha',1,1,0),(2,'alpha',1,1,20)");
	Check(!placement_row("zone_points",{{"id","2"}}).errors.empty(),"duplicate zone point refused");
	sql("UPDATE zone_points SET number=2,target_zone_id=999 WHERE id=2");
	Check(!placement_row("zone_points",{{"id","2"}}).errors.empty(),"missing target zone refused");
	sql("UPDATE zone_points SET target_zone_id=0 WHERE id=2");
	Check(placement_row("zone_points",{{"id","2"}}).errors.empty(),"zero target accepted");
	install("ground_spawns",{"id","zoneid","version"},{"id"});
	for (int i=1;i<=51;++i) sql("INSERT INTO ground_spawns VALUES("+std::to_string(i)+",10,1)");
	Check(!placement_row("ground_spawns",{{"id","51"}}).errors.empty(),"ground spawn capacity refused");
	sql("DELETE FROM ground_spawns WHERE id=51");
	Check(placement_row("ground_spawns",{{"id","50"}}).errors.empty(),"50 ground spawns accepted");
	sql("ALTER TABLE object ADD type INT");
	install("object",{"id","zoneid","version","type"},{"id"});
	sql("INSERT INTO object VALUES(1,10,1,17)");
	sql("CREATE TEMPORARY TABLE world_container_items(zoneid INT,parentid INT,bagidx INT)");
	sql("INSERT INTO world_container_items VALUES(10,1,0)");
	const RowValues object_before{{"id","1"},{"zoneid","10"},{"type","17"}};
	Check(!placement_row("object",{{"id","1"}},Op::Delete,object_before).errors.empty(),"container with items cannot be deleted");
	Check(!placement_row("object",{{"id","1"}},Op::Update,object_before).errors.empty(),"container with items cannot be changed");
	sql("DELETE FROM world_container_items");
	Check(placement_row("object",{{"id","1"}},Op::Delete,object_before).errors.empty(),"empty container may be deleted");
	sql("DROP TEMPORARY TABLE world_container_items");
	sql("CREATE TEMPORARY TABLE pets_equipmentset(set_id INT PRIMARY KEY,nested_set INT)");
	sql("CREATE TEMPORARY TABLE pets(id INT PRIMARY KEY,equipmentset INT)");
	install("pets_equipmentset",{"set_id","nested_set"},{"set_id"});
	sql("INSERT INTO pets_equipmentset VALUES(1,2),(2,1)");
	Check(!placement_row("pets_equipmentset",{{"set_id","1"}}).errors.empty(),"nested set cycle refused");
	sql("UPDATE pets_equipmentset SET nested_set=-1 WHERE set_id=2");
	Check(placement_row("pets_equipmentset",{{"set_id","1"}}).errors.empty(),"acyclic nesting accepted");
	sql("INSERT INTO pets VALUES(1,1)");
	Check(!placement_row("pets_equipmentset",{{"set_id","1"}},Op::Delete,{{"set_id","1"}}).errors.empty(),"used set cannot be deleted");
	sql("DROP TEMPORARY TABLE pets_equipmentset");
	sql("DROP TEMPORARY TABLE pets");
	sql("CREATE TEMPORARY TABLE spawn_conditions(zone VARCHAR(32),id INT,PRIMARY KEY(zone,id))");
	sql("CREATE TEMPORARY TABLE spawn_events(id INT PRIMARY KEY,zone VARCHAR(32),cond_id INT)");
	install("spawn_events",{"id","zone","cond_id"},{"id"});
	sql("INSERT INTO spawn_events VALUES(1,'alpha',1)");
	Check(!placement_row("spawn_events",{{"id","1"}}).errors.empty(),"missing condition refused");
	sql("INSERT INTO spawn_conditions VALUES('alpha',1)");
	Check(placement_row("spawn_events",{{"id","1"}}).errors.empty(),"condition in same zone accepted");
	sql("ALTER TABLE spawn2 ADD `_condition` INT");
	sql("INSERT INTO spawn2 VALUES(1,'alpha',1,1)");
	Check(!placement_row("spawn_conditions",{{"zone","alpha"},{"id","1"}},Op::Delete,
		{{"zone","alpha"},{"id","1"}}).errors.empty(),"used condition cannot be deleted");
	sql("DROP TEMPORARY TABLE spawn_conditions");
	sql("DROP TEMPORARY TABLE spawn_events");
	for (const char* table : {"doors","traps","zone_points","ground_spawns","object"})
		sql(std::string("DROP TEMPORARY TABLE ") + table);

	sql("DROP TEMPORARY TABLE zone");
	sql("DROP TEMPORARY TABLE spawn2");
}
