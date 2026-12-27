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

class InventoryVersionsRepository {
public:
	struct InventoryVersions {
		int version;
		int step;
		int bot_step;
	};

	// Version rows have no public row identity. Use a read-only projection.
	static std::string TableName() { return "inventory_versions"; }

	static std::optional<std::vector<InventoryVersions>> All(Database& db)
	{
		auto result = db.QueryDatabase("SELECT version, step, bot_step FROM " + TableName());
		if (!result.Success()) return std::nullopt;
		std::vector<InventoryVersions> rows;
		for (auto row : result) {
			rows.push_back({
				Strings::ToInt(row[0] ? row[0] : "0"),
				Strings::ToInt(row[1] ? row[1] : "0"),
				Strings::ToInt(row[2] ? row[2] : "0")
			});
		}
		return rows;
	}
};
