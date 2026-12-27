#pragma once

#include "common/database.h"
#include "common/repositories/spawn_events_repository.h"
#include "common/strings.h"

#include <unordered_map>

// Content owns the event and cold-start defaults. Only the Runtime connection
// sees live schedules, including toggles made by scripts in other zones.
class SpawnEventSchedulesRepository {
public:
	using Definition = SpawnEventsRepository::SpawnEvents;

	static bool Apply(Database& db, std::vector<Definition>& events)
	{
		if (events.empty()) return true;

		std::unordered_map<uint32_t, Definition*> by_id;
		std::vector<uint32_t> ids;
		ids.reserve(events.size());
		for (auto& e : events) {
			by_id.emplace(e.id, &e);
			ids.emplace_back(e.id);
		}

		auto rows = db.QueryDatabase(fmt::format(
			"SELECT event_id, zone, cond_id, period, next_minute, next_hour, next_day, next_month, next_year, "
			"enabled, strict FROM spawn_event_schedules WHERE event_id IN ({})",
			Strings::Join(ids, ",")
		));
		// A missing row means use the defaults. A failed read must not reset a disabled event.
		if (!rows.Success()) return false;

		for (auto row : rows) {
			const auto it = by_id.find(Strings::ToUnsignedInt(row[0]));
			if (it == by_id.end()) continue;
			auto& e = *it->second;
			// Do not inherit another zone's overrides after reassigning a Content ID.
			if (e.zone != row[1] || e.cond_id != Strings::ToUnsignedInt(row[2]) ||
			    e.period != Strings::ToUnsignedInt(row[3])) {
				continue;
			}
			e.next_minute = static_cast<uint8_t>(Strings::ToUnsignedInt(row[4]));
			e.next_hour   = static_cast<uint8_t>(Strings::ToUnsignedInt(row[5]));
			e.next_day    = static_cast<uint8_t>(Strings::ToUnsignedInt(row[6]));
			e.next_month  = static_cast<uint8_t>(Strings::ToUnsignedInt(row[7]));
			e.next_year   = Strings::ToUnsignedInt(row[8]);
			e.enabled     = Strings::ToInt(row[9]) != 0;
			e.strict      = Strings::ToInt(row[10]) != 0;
		}
		return true;
	}

	static bool Save(Database& db, const Definition& e)
	{
		return db.QueryDatabase(fmt::format(
			"INSERT INTO spawn_event_schedules "
			"(event_id, zone, cond_id, period, next_minute, next_hour, next_day, next_month, next_year, enabled, strict) "
			"VALUES ({}, '{}', {}, {}, {}, {}, {}, {}, {}, {}, {}) "
			"ON DUPLICATE KEY UPDATE cond_id=VALUES(cond_id), zone=VALUES(zone), period=VALUES(period), "
			"next_minute=VALUES(next_minute), next_hour=VALUES(next_hour), next_day=VALUES(next_day), "
			"next_month=VALUES(next_month), next_year=VALUES(next_year), enabled=VALUES(enabled), strict=VALUES(strict)",
			e.id, db.Escape(e.zone), e.cond_id, e.period, e.next_minute, e.next_hour, e.next_day,
			e.next_month, e.next_year, e.enabled, e.strict
		), false).Success();
	}
};
