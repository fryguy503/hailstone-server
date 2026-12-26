#pragma once

#include "hs-control/api/common.h"

#include <filesystem>

namespace hs::control::api {

constexpr size_t kLogReadLimit = 256 * 1024;
constexpr size_t kLogSearchLimit = 32 * 1024 * 1024;
constexpr auto kServerLogPermissions = auth::kLogsRead | auth::kLogsFiles;

json ServerLogList(const std::filesystem::path& root);
http::Response ServerLogRead(const std::filesystem::path& root, const std::string& id,
	std::optional<uint64_t> offset, size_t limit, const std::string& query);
std::string RedactServerLog(std::string_view line);
void RegisterServerLogs(http::Router& router, Services& services);

}
