#pragma once

#include "hs-control/api/common.h"

namespace hs::control::api {
void RegisterGuilds(http::Router& router, Services& services);
http::Response GuildSearch(WorkerContext& ctx, const std::string& query, uint32_t offset);
http::Response GuildDetail(WorkerContext& ctx, uint32_t id, uint32_t offset);
http::Response CharacterGuild(WorkerContext& ctx, uint32_t character);
}
