#include "hs-control/api/guilds.h"

#include "fmt/format.h"

#include <array>
#include <charconv>
#include <cstdlib>

namespace hs::control::api {
namespace {
using http::Response;
Response Unavailable() { return Response::Error(503, "unavailable", "Guild records unavailable."); }
Response Invalid() { return Response::Error(400, "invalid", "Check the guild search or page."); }

constexpr uint32_t page_size = 100;

// Matches GuildAction in common/guilds.h.
constexpr std::array permission_names{
	"Change banner", "Plant banner", "Remove banner", "Display guild name",
	"Change rank permissions", "Change rank names", "Invite members", "Promote members",
	"Demote members", "Remove members", "Edit recruiting settings", "Edit public notes",
	"Deposit bank items", "Withdraw bank items", "View bank items", "Promote bank items",
	"Change bank item permissions", "Change MOTD", "See guild chat", "Speak in guild chat",
	"Send guild email", "Change others' tribute", "Change active tribute benefit",
	"Change others' trophy tribute", "Change active trophy benefit", "Change others' alt flag",
	"Buy guild plot", "Sell guild plot", "Modify trophies", "Demote self"
};

uint64_t Number(const char* text) { return text ? std::strtoull(text, nullptr, 10) : 0; }
const char* Text(const char* text) { return text ? text : ""; }

bool Param(const http::Request& req, const char* name, uint32_t& value, bool optional = false)
{
	const auto raw = req.QueryParam(name);
	if (!raw) return optional;
	const auto parsed = std::from_chars(raw->data(), raw->data() + raw->size(), value);
	return parsed.ec == std::errc{} && parsed.ptr == raw->data() + raw->size() &&
		(optional || value > 0);
}

std::string Like(Database& db, const std::string& query)
{
	std::string pattern = "%";
	for (char c : query) {
		if (c == '%' || c == '_' || c == '!') pattern += '!';
		pattern += c;
	}
	return "'" + db.Escape(pattern + "%") + "'";
}
}

Response GuildSearch(WorkerContext& ctx, const std::string& query, uint32_t offset)
{
	if (query.size() > 128 || offset > 1000000) return Invalid();
	if (!ctx.connected) return Unavailable();
	auto rows = ctx.db.QueryDatabase(fmt::format(
		"SELECT g.id,g.name,g.leader,c.name FROM guilds g LEFT JOIN character_data c ON c.id=g.leader "
		"WHERE g.name LIKE {} ESCAPE '!' ORDER BY g.name,g.id LIMIT {} OFFSET {}",
		Like(ctx.db, query), page_size + 1, offset), false);
	if (!rows.Success()) return Unavailable();
	json guilds = json::array();
	for (auto row = rows.begin(); row != rows.end() && guilds.size() < page_size; ++row)
		guilds.push_back({{"id", Number(row[0])}, {"name", Text(row[1])},
			{"leader_id", Number(row[2])}, {"leader_name", Text(row[3])}});
	return Ok({{"guilds", guilds}, {"more", rows.RowCount() > page_size}});
}

Response GuildDetail(WorkerContext& ctx, uint32_t id, uint32_t offset)
{
	if (!id || offset > 1000000) return Invalid();
	if (!ctx.connected) return Unavailable();
	auto guild = ctx.db.QueryDatabase(fmt::format(
		"SELECT g.id,g.name,g.leader,c.name,g.motd,g.tribute,g.favor "
		"FROM guilds g LEFT JOIN character_data c ON c.id=g.leader WHERE g.id={}", id), false);
	if (!guild.Success()) return Unavailable();
	if (!guild.RowCount()) return Response::Error(404, "missing", "Guild not found.");
	auto g = guild.begin();
	json result = {{"id", Number(g[0])}, {"name", Text(g[1])}, {"leader_id", Number(g[2])},
		{"leader_name", Text(g[3])}, {"motd", Text(g[4])}, {"tribute", Number(g[5])}, {"favor", Number(g[6])}};
	auto members = ctx.db.QueryDatabase(fmt::format(
		"SELECT m.char_id,c.name,c.level,c.`class`,m.`rank`,c.last_login,m.total_tribute,m.tribute_enable "
		"FROM guild_members m LEFT JOIN character_data c ON c.id=m.char_id WHERE m.guild_id={} "
		"ORDER BY c.name,m.char_id LIMIT {} OFFSET {}", id, page_size + 1, offset), false);
	auto ranks = ctx.db.QueryDatabase(fmt::format(
		"SELECT `rank`,title FROM guild_ranks WHERE guild_id={} ORDER BY `rank`", id), false);
	auto permissions = ctx.db.QueryDatabase(fmt::format(
		"SELECT perm_id,permission FROM guild_permissions WHERE guild_id={} ORDER BY perm_id", id), false);
	auto bank = ctx.db.QueryDatabase(fmt::format("SELECT COUNT(*) FROM guild_bank WHERE guild_id={}", id), false);
	auto tribute = ctx.db.QueryDatabase(fmt::format(
		"SELECT tribute_id_1,tribute_id_1_tier,tribute_id_2,tribute_id_2_tier,time_remaining,enabled "
		"FROM guild_tributes WHERE guild_id={}", id), false);
	if (!members.Success() || !ranks.Success() || !permissions.Success() || !bank.Success() || bank.RowCount() != 1 ||
	    !tribute.Success() || tribute.RowCount() > 1)
		return Unavailable();
	result["bank_count"] = Number(bank.begin()[0]);
	result["active_tribute"] = nullptr;
	if (tribute.RowCount()) {
		auto row = tribute.begin();
		result["active_tribute"] = {{"id_1", Number(row[0])}, {"tier_1", Number(row[1])},
			{"id_2", Number(row[2])}, {"tier_2", Number(row[3])}, {"time_remaining", Number(row[4])},
			{"enabled", Number(row[5]) != 0}};
	}
	result["members"] = json::array();
	result["ranks"] = json::array();
	result["permissions"] = json::array();
	result["more"] = members.RowCount() > page_size;
	for (auto row = members.begin(); row != members.end() && result["members"].size() < page_size; ++row)
		result["members"].push_back({{"id", Number(row[0])}, {"name", Text(row[1])},
			{"level", Number(row[2])}, {"class", Number(row[3])}, {"rank", Number(row[4])},
			{"last_login", TimeOrNull(Number(row[5]))}, {"total_tribute", Number(row[6])},
			{"tribute_enable", Number(row[7]) != 0}});
	for (auto row = ranks.begin(); row != ranks.end(); ++row)
		result["ranks"].push_back({{"rank", Number(row[0])}, {"title", Text(row[1])}});
	for (auto row = permissions.begin(); row != permissions.end(); ++row) {
		const auto perm = Number(row[0]);
		result["permissions"].push_back({{"id", perm}, {"mask", Number(row[1])},
			{"name", perm >= 1 && perm <= permission_names.size() ? permission_names[perm - 1] : "Unknown permission"}});
	}
	return Ok(result);
}

Response CharacterGuild(WorkerContext& ctx, uint32_t character)
{
	if (!character) return Invalid();
	if (!ctx.connected) return Unavailable();
	auto rows = ctx.db.QueryDatabase(fmt::format(
		"SELECT g.id,g.name FROM guild_members m JOIN guilds g ON g.id=m.guild_id WHERE m.char_id={}", character), false);
	if (!rows.Success()) return Unavailable();
	if (!rows.RowCount()) return Ok({{"id", nullptr}, {"name", nullptr}});
	return Ok({{"id", Number(rows.begin()[0])}, {"name", Text(rows.begin()[1])}});
}

void RegisterGuilds(http::Router& router, Services& s)
{
	router.AddSession("GET", "guilds", auth::kPlayersRead, [&s](http::Request& req, http::Reply reply) {
		uint32_t offset = 0;
		const auto query = req.QueryParam("q").value_or("");
		if (!Param(req, "offset", offset, true)) return reply(Invalid());
		s.workers.Then<Response>(s.loop, [query, offset](WorkerContext& ctx) {
			return GuildSearch(ctx, query, offset);
		}, reply);
	});
	router.AddSession("GET", "guilds/detail", auth::kPlayersRead, [&s](http::Request& req, http::Reply reply) {
		uint32_t id = 0, offset = 0;
		if (!Param(req, "id", id) || !Param(req, "offset", offset, true)) return reply(Invalid());
		s.workers.Then<Response>(s.loop, [id, offset](WorkerContext& ctx) {
			return GuildDetail(ctx, id, offset);
		}, reply);
	});
	router.AddSession("GET", "guilds/character", auth::kPlayersRead, [&s](http::Request& req, http::Reply reply) {
		uint32_t character = 0;
		if (!Param(req, "character", character)) return reply(Invalid());
		s.workers.Then<Response>(s.loop, [character](WorkerContext& ctx) {
			return CharacterGuild(ctx, character);
		}, reply);
	});
}
}
