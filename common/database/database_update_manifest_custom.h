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

#include "common/database/database_update.h"

// The converter installs version 1. Earlier EQEmu tracks are import-only.
// Add only migrations against the four physical schemas here.
std::vector<ManifestEntry> manifest_entries_custom = {
    ManifestEntry{
        .version = 1,
        .description = "hailstone_v1_baseline",
        .check = "SHOW COLUMNS FROM db_version LIKE 'schema_family'",
        .condition = "empty",
        .match = "",
        .sql = "ALTER TABLE db_version ADD COLUMN IF NOT EXISTS schema_family VARCHAR(32) NOT NULL DEFAULT 'hailstone-v1', ALGORITHM=INSTANT",
        .content_schema_update = false,
        .phase = MigrationPhase::Expand,
    },
};
