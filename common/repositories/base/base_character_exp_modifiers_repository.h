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
/**
 * DO NOT MODIFY THIS FILE
 *
 * This repository was automatically generated and is NOT to be modified directly.
 * Any repository modifications are meant to be made to the repository extending the base.
 * Any modifications to base repositories are to be made by the generator only
 *
 * @generator ./utils/scripts/generators/repository-generator.pl
 * @docs https://docs.eqemu.dev/developer/repositories
 */

#pragma once

#include "common/database.h"
#include "common/strings.h"

#include <ctime>

class BaseCharacterExpModifiersRepository {
public:
	struct CharacterExpModifiers {
		int32_t character_id;
		int32_t zone_id;
		int32_t instance_version;
		float   aa_modifier;
		float   exp_modifier;
	};

	static std::vector<std::string> Columns()
	{
		return {
			"character_id",
			"zone_id",
			"instance_version",
			"aa_modifier",
			"exp_modifier",
		};
	}

	static std::vector<std::string> SelectColumns()
	{
		return {
			"character_id",
			"zone_id",
			"instance_version",
			"aa_modifier",
			"exp_modifier",
		};
	}

	static std::string ColumnsRaw()
	{
		return std::string(Strings::Implode(", ", Columns()));
	}

	static std::string SelectColumnsRaw()
	{
		return std::string(Strings::Implode(", ", SelectColumns()));
	}

	static std::string TableName()
	{
		return std::string("exp_modifiers");
	}

	static std::string BaseSelect()
	{
		return fmt::format(
			"SELECT {} FROM {}",
			SelectColumnsRaw(),
			TableName()
		);
	}

	static std::string BaseInsert()
	{
		return fmt::format(
			"INSERT INTO {} ({}) ",
			TableName(),
			ColumnsRaw()
		);
	}

	static CharacterExpModifiers NewEntity()
	{
		CharacterExpModifiers e{};

		e.character_id     = 0;
		e.zone_id          = 0;
		e.instance_version = -1;
		e.aa_modifier      = 1;
		e.exp_modifier     = 1;

		return e;
	}

	static std::string KeyFilter(const CharacterExpModifiers& key)
	{
		return fmt::format("`character_id` = {} AND `zone_id` = {} AND `instance_version` = {}", key.character_id, key.zone_id, key.instance_version);
	}

	static CharacterExpModifiers GetCharacterExpModifiers(const std::vector<CharacterExpModifiers>& rows, const CharacterExpModifiers& key)
	{
		for (const auto& row : rows) {
			if (row.character_id == key.character_id && row.zone_id == key.zone_id && row.instance_version == key.instance_version) return row;
		}
		return NewEntity();
	}

	static CharacterExpModifiers FindOne(Database& db, const CharacterExpModifiers& key)
	{
		auto rows = GetWhere(db, KeyFilter(key) + " LIMIT 1");
		return rows.empty() ? NewEntity() : rows.front();
	}

	static int DeleteOne(Database& db, const CharacterExpModifiers& key)
	{
		return DeleteWhere(db, KeyFilter(key));
	}

	static int UpdateOne(
		Database& db,
		const CharacterExpModifiers &e
	)
	{
		std::vector<std::string> v;

		auto columns = Columns();

		v.push_back(columns[3] + " = " + std::to_string(e.aa_modifier));
		v.push_back(columns[4] + " = " + std::to_string(e.exp_modifier));

		auto results = db.QueryDatabase(
			fmt::format(
				"UPDATE {} SET {} WHERE {}",
				TableName(),
				Strings::Implode(", ", v),
				KeyFilter(e)
			)
		);

		return (results.Success() ? results.RowsAffected() : 0);
	}

	static CharacterExpModifiers InsertOne(
		Database& db,
		CharacterExpModifiers e
	)
	{
		std::vector<std::string> v;

		v.push_back(std::to_string(e.character_id));
		v.push_back(std::to_string(e.zone_id));
		v.push_back(std::to_string(e.instance_version));
		v.push_back(std::to_string(e.aa_modifier));
		v.push_back(std::to_string(e.exp_modifier));

		auto results = db.QueryDatabase(
			fmt::format(
				"{} VALUES ({})",
				BaseInsert(),
				Strings::Implode(",", v)
			)
		);

		if (results.Success()) {
			return e;
		}

		e = NewEntity();

		return e;
	}

	static int InsertMany(
		Database& db,
		const std::vector<CharacterExpModifiers> &entries
	)
	{
		std::vector<std::string> insert_chunks;

		for (auto &e: entries) {
			std::vector<std::string> v;

			v.push_back(std::to_string(e.character_id));
			v.push_back(std::to_string(e.zone_id));
			v.push_back(std::to_string(e.instance_version));
			v.push_back(std::to_string(e.aa_modifier));
			v.push_back(std::to_string(e.exp_modifier));

			insert_chunks.push_back("(" + Strings::Implode(",", v) + ")");
		}

		std::vector<std::string> v;

		auto results = db.QueryDatabase(
			fmt::format(
				"{} VALUES {}",
				BaseInsert(),
				Strings::Implode(",", insert_chunks)
			)
		);

		return (results.Success() ? results.RowsAffected() : 0);
	}

	static std::vector<CharacterExpModifiers> All(Database& db)
	{
		std::vector<CharacterExpModifiers> all_entries;

		auto results = db.QueryDatabase(
			fmt::format(
				"{}",
				BaseSelect()
			)
		);

		all_entries.reserve(results.RowCount());

		for (auto row = results.begin(); row != results.end(); ++row) {
			CharacterExpModifiers e{};

			e.character_id     = row[0] ? static_cast<int32_t>(atoi(row[0])) : 0;
			e.zone_id          = row[1] ? static_cast<int32_t>(atoi(row[1])) : 0;
			e.instance_version = row[2] ? static_cast<int32_t>(atoi(row[2])) : -1;
			e.aa_modifier      = row[3] ? strtof(row[3], nullptr) : 1;
			e.exp_modifier     = row[4] ? strtof(row[4], nullptr) : 1;

			all_entries.push_back(e);
		}

		return all_entries;
	}

	static std::vector<CharacterExpModifiers> GetWhere(Database& db, const std::string &where_filter)
	{
		std::vector<CharacterExpModifiers> all_entries;

		auto results = db.QueryDatabase(
			fmt::format(
				"{} WHERE {}",
				BaseSelect(),
				where_filter
			)
		);

		all_entries.reserve(results.RowCount());

		for (auto row = results.begin(); row != results.end(); ++row) {
			CharacterExpModifiers e{};

			e.character_id     = row[0] ? static_cast<int32_t>(atoi(row[0])) : 0;
			e.zone_id          = row[1] ? static_cast<int32_t>(atoi(row[1])) : 0;
			e.instance_version = row[2] ? static_cast<int32_t>(atoi(row[2])) : -1;
			e.aa_modifier      = row[3] ? strtof(row[3], nullptr) : 1;
			e.exp_modifier     = row[4] ? strtof(row[4], nullptr) : 1;

			all_entries.push_back(e);
		}

		return all_entries;
	}

	static int DeleteWhere(Database& db, const std::string &where_filter)
	{
		auto results = db.QueryDatabase(
			fmt::format(
				"DELETE FROM {} WHERE {}",
				TableName(),
				where_filter
			)
		);

		return (results.Success() ? results.RowsAffected() : 0);
	}

	static int Truncate(Database& db)
	{
		auto results = db.QueryDatabase(
			fmt::format(
				"TRUNCATE TABLE {}",
				TableName()
			)
		);

		return (results.Success() ? results.RowsAffected() : 0);
	}

	static int64 Count(Database& db, const std::string &where_filter = "")
	{
		auto results = db.QueryDatabase(
			fmt::format(
				"SELECT COUNT(*) FROM {} {}",
				TableName(),
				(where_filter.empty() ? "" : "WHERE " + where_filter)
			)
		);

		return (results.Success() && results.begin()[0] ? strtoll(results.begin()[0], nullptr, 10) : 0);
	}

	static std::string BaseReplace()
	{
		return fmt::format(
			"REPLACE INTO {} ({}) ",
			TableName(),
			ColumnsRaw()
		);
	}

	static int ReplaceOne(
		Database& db,
		const CharacterExpModifiers &e
	)
	{
		std::vector<std::string> v;

		v.push_back(std::to_string(e.character_id));
		v.push_back(std::to_string(e.zone_id));
		v.push_back(std::to_string(e.instance_version));
		v.push_back(std::to_string(e.aa_modifier));
		v.push_back(std::to_string(e.exp_modifier));

		auto results = db.QueryDatabase(
			fmt::format(
				"{} VALUES ({})",
				BaseReplace(),
				Strings::Implode(",", v)
			)
		);

		return (results.Success() ? results.RowsAffected() : 0);
	}

	static int ReplaceMany(
		Database& db,
		const std::vector<CharacterExpModifiers> &entries
	)
	{
		std::vector<std::string> insert_chunks;

		for (auto &e: entries) {
			std::vector<std::string> v;

			v.push_back(std::to_string(e.character_id));
			v.push_back(std::to_string(e.zone_id));
			v.push_back(std::to_string(e.instance_version));
			v.push_back(std::to_string(e.aa_modifier));
			v.push_back(std::to_string(e.exp_modifier));

			insert_chunks.push_back("(" + Strings::Implode(",", v) + ")");
		}

		std::vector<std::string> v;

		auto results = db.QueryDatabase(
			fmt::format(
				"{} VALUES {}",
				BaseReplace(),
				Strings::Implode(",", insert_chunks)
			)
		);

		return (results.Success() ? results.RowsAffected() : 0);
	}
};
