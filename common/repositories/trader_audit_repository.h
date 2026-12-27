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

#include "common/database.h"
#include "common/strings.h"

#include <optional>
#include <string>
#include <vector>

class TraderAuditRepository {
public:
	struct TraderAudit {
		std::string time;
		std::string seller;
		std::string buyer;
		std::string itemname;
		int         quantity;
		int         totalcost;
		int8        trantype;
	};

	// An audit trail is append-only. DBcore routes this unqualified name to Logs.
	static std::string TableName() { return "trader_audit"; }

	static std::optional<std::vector<TraderAudit>> Latest(Database& db, uint32_t limit)
	{
		if (limit == 0 || limit > 1000) return std::nullopt;
		auto result = db.QueryDatabase(fmt::format(
			"SELECT `time`, seller, buyer, itemname, quantity, totalcost, trantype FROM {} "
			"ORDER BY `time` DESC LIMIT {}", TableName(), limit));
		if (!result.Success()) return std::nullopt;
		std::vector<TraderAudit> rows;
		for (auto row : result) {
			rows.push_back({
				row[0] ? row[0] : "", row[1] ? row[1] : "", row[2] ? row[2] : "", row[3] ? row[3] : "",
				Strings::ToInt(row[4] ? row[4] : "0"), Strings::ToInt(row[5] ? row[5] : "0"),
				static_cast<int8>(Strings::ToInt(row[6] ? row[6] : "0"))
			});
		}
		return rows;
	}
};
