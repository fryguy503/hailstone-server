#include "hs-control/restart_calendar.h"

#include <array>
#include <chrono>
#include <memory>

#include <unicode/gregocal.h>
#include <unicode/timezone.h>

namespace hs::control::restarts {

namespace {

std::unique_ptr<icu::TimeZone> FindZone(const std::string& timezone)
{
	if (timezone.empty() || timezone.size() > 100 || timezone == "Local" || timezone == "Etc/Unknown" ||
	    timezone.find('\0') != std::string::npos) {
		return nullptr;
	}
	// ICU can silently fall back to GMT or accept a custom fixed offset. Require a named zone.
	UErrorCode status = U_ZERO_ERROR;
	UBool system_id = false;
	icu::UnicodeString canonical;
	icu::TimeZone::getCanonicalID(icu::UnicodeString::fromUTF8(timezone), canonical, system_id, status);
	if (U_FAILURE(status) || !system_id) {
		return nullptr;
	}
	return std::unique_ptr<icu::TimeZone>(icu::TimeZone::createTimeZone(canonical));
}

} // namespace

bool ValidZone(const std::string& timezone)
{
	return FindZone(timezone) != nullptr;
}

std::optional<int64_t> NextOccurrence(
	const std::string& timezone, const std::string& clock, const std::vector<int>& days, int64_t after
)
{
	using namespace std::chrono;
	// Keep untrusted timestamps in the calendar range before adding offsets.
	const auto start = sys_seconds{seconds{after}};
	if (start < sys_days{year{1}/January/1} || start >= sys_days{year{10000}/January/1}) {
		return std::nullopt;
	}
	const auto digit = [](char c) { return c >= '0' && c <= '9'; };
	if (clock.size() != 5 || clock[2] != ':' || !digit(clock[0]) || !digit(clock[1]) ||
	    !digit(clock[3]) || !digit(clock[4]) || days.empty() || days.size() > 7) {
		return std::nullopt;
	}
	const auto hh = (clock[0] - '0') * 10 + clock[1] - '0';
	const auto mm = (clock[3] - '0') * 10 + clock[4] - '0';
	if (hh > 23 || mm > 59) {
		return std::nullopt;
	}

	std::array<bool, 7> selected{};
	for (int d : days) {
		if (d < 0 || d > 6 || selected[d]) {
			return std::nullopt;
		}
		selected[d] = true;
	}

	const auto zone = FindZone(timezone);
	if (!zone) {
		return std::nullopt;
	}
	UErrorCode status = U_ZERO_ERROR;
	icu::GregorianCalendar calendar(*zone, status);
	calendar.setLenient(false);
	calendar.setRepeatedWallTimeOption(UCAL_WALLTIME_FIRST);
	calendar.setTime(static_cast<UDate>(after) * 1000, status);
	// Count local calendar days, not elapsed 24-hour intervals across a transition.
	const int today = calendar.get(UCAL_JULIAN_DAY, status);
	const int weekday = calendar.get(UCAL_DAY_OF_WEEK, status) - UCAL_SUNDAY;
	if (U_FAILURE(status)) {
		return std::nullopt;
	}

	// A weekly restart may miss the first selected day during spring forward.
	for (int offset = 0; offset <= 14; ++offset) {
		if (!selected[(weekday + offset) % 7]) {
			continue;
		}
		calendar.clear();
		calendar.set(UCAL_JULIAN_DAY, today + offset);
		calendar.set(UCAL_HOUR_OF_DAY, hh);
		calendar.set(UCAL_MINUTE, mm);
		status = U_ZERO_ERROR;
		const UDate when = calendar.getTime(status);
		if (status == U_ILLEGAL_ARGUMENT_ERROR) {
			continue; // Nonexistent wall time in strict mode.
		}
		if (U_FAILURE(status)) {
			return std::nullopt;
		}
		const auto candidate = sys_seconds{seconds{static_cast<int64_t>(when / 1000)}};
		if (candidate > start && candidate < sys_days{year{10000}/January/1}) {
			return candidate.time_since_epoch().count();
		}
	}
	return std::nullopt;
}

} // namespace hs::control::restarts
