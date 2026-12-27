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

class BaseAccountFlagsRepository {
public:
	struct AccountFlags {
		uint32_t    p_accid;
		std::string p_flag;
		std::string p_value;
	};

	static std::vector<std::string> Columns()
	{
		return {
			"p_accid",
			"p_flag",
			"p_value",
		};
	}

	static std::vector<std::string> SelectColumns()
	{
		return {
			"p_accid",
			"p_flag",
			"p_value",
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
		return std::string("account_flags");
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

	static AccountFlags NewEntity()
	{
		AccountFlags e{};

		e.p_accid = 0;
		e.p_flag  = "";
		e.p_value = "";

		return e;
	}

	static std::string KeyFilter(const AccountFlags& key)
	{
		return fmt::format("`p_accid` = {} AND `p_flag` = '{}'", key.p_accid, Strings::Escape(key.p_flag));
	}

	static AccountFlags GetAccountFlags(const std::vector<AccountFlags>& rows, const AccountFlags& key)
	{
		for (const auto& row : rows) {
			if (row.p_accid == key.p_accid && row.p_flag == key.p_flag) return row;
		}
		return NewEntity();
	}

	static AccountFlags FindOne(Database& db, const AccountFlags& key)
	{
		auto rows = GetWhere(db, KeyFilter(key) + " LIMIT 1");
		return rows.empty() ? NewEntity() : rows.front();
	}

	static int DeleteOne(Database& db, const AccountFlags& key)
	{
		return DeleteWhere(db, KeyFilter(key));
	}

	static int UpdateOne(
		Database& db,
		const AccountFlags &e
	)
	{
		std::vector<std::string> v;

		auto columns = Columns();

		v.push_back(columns[2] + " = '" + Strings::Escape(e.p_value) + "'");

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

	static AccountFlags InsertOne(
		Database& db,
		AccountFlags e
	)
	{
		std::vector<std::string> v;

		v.push_back(std::to_string(e.p_accid));
		v.push_back("'" + Strings::Escape(e.p_flag) + "'");
		v.push_back("'" + Strings::Escape(e.p_value) + "'");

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
		const std::vector<AccountFlags> &entries
	)
	{
		std::vector<std::string> insert_chunks;

		for (auto &e: entries) {
			std::vector<std::string> v;

			v.push_back(std::to_string(e.p_accid));
			v.push_back("'" + Strings::Escape(e.p_flag) + "'");
			v.push_back("'" + Strings::Escape(e.p_value) + "'");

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

	static std::vector<AccountFlags> All(Database& db)
	{
		std::vector<AccountFlags> all_entries;

		auto results = db.QueryDatabase(
			fmt::format(
				"{}",
				BaseSelect()
			)
		);

		all_entries.reserve(results.RowCount());

		for (auto row = results.begin(); row != results.end(); ++row) {
			AccountFlags e{};

			e.p_accid = row[0] ? static_cast<uint32_t>(strtoul(row[0], nullptr, 10)) : 0;
			e.p_flag  = row[1] ? row[1] : "";
			e.p_value = row[2] ? row[2] : "";

			all_entries.push_back(e);
		}

		return all_entries;
	}

	static std::vector<AccountFlags> GetWhere(Database& db, const std::string &where_filter)
	{
		std::vector<AccountFlags> all_entries;

		auto results = db.QueryDatabase(
			fmt::format(
				"{} WHERE {}",
				BaseSelect(),
				where_filter
			)
		);

		all_entries.reserve(results.RowCount());

		for (auto row = results.begin(); row != results.end(); ++row) {
			AccountFlags e{};

			e.p_accid = row[0] ? static_cast<uint32_t>(strtoul(row[0], nullptr, 10)) : 0;
			e.p_flag  = row[1] ? row[1] : "";
			e.p_value = row[2] ? row[2] : "";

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
		const AccountFlags &e
	)
	{
		std::vector<std::string> v;

		v.push_back(std::to_string(e.p_accid));
		v.push_back("'" + Strings::Escape(e.p_flag) + "'");
		v.push_back("'" + Strings::Escape(e.p_value) + "'");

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
		const std::vector<AccountFlags> &entries
	)
	{
		std::vector<std::string> insert_chunks;

		for (auto &e: entries) {
			std::vector<std::string> v;

			v.push_back(std::to_string(e.p_accid));
			v.push_back("'" + Strings::Escape(e.p_flag) + "'");
			v.push_back("'" + Strings::Escape(e.p_value) + "'");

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
