#include "hs-control/api/server_logs.h"
#include "hs-control/auth/crypto.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <deque>
#include <map>
#include <mutex>
#include <iterator>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace hs::control::api {
namespace {
namespace fs = std::filesystem;
using http::Response;

std::string Lower(std::string_view text)
{
	std::string result(text);
	for (auto& c : result) {
		if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
	}
	return result;
}

std::string Name(const fs::path& path)
{
	const auto utf8 = path.generic_u8string();
	return std::string(utf8.begin(), utf8.end());
}

struct Identity {
	uint64_t device, file;
	bool operator==(const Identity&) const = default;
};

std::optional<Identity> Identify(const fs::path& path)
{
#ifdef _WIN32
	auto handle = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
	if (handle == INVALID_HANDLE_VALUE) return {};
	BY_HANDLE_FILE_INFORMATION info{};
	const bool ok = GetFileInformationByHandle(handle, &info) &&
		!(info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY));
	CloseHandle(handle);
	if (!ok) return {};
	return Identity{info.dwVolumeSerialNumber, (uint64_t(info.nFileIndexHigh) << 32) | info.nFileIndexLow};
#else
	struct stat info{};
	if (lstat(path.c_str(), &info) != 0 || !S_ISREG(info.st_mode)) return {};
	return Identity{static_cast<uint64_t>(info.st_dev), static_cast<uint64_t>(info.st_ino)};
#endif
}

struct File {
	fs::path relative;
	std::string id;
	uint64_t size;
	fs::file_time_type modified;
	Identity identity;
};

bool Plain(const fs::path& path)
{
	std::error_code ec;
	if (fs::is_symlink(fs::symlink_status(path, ec)) || ec) return false;
#ifdef _WIN32
	const auto attributes = GetFileAttributesW(path.c_str());
	if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
#endif
	return true;
}

bool Newer(const File& a, const File& b)
{
	return a.modified != b.modified ? a.modified > b.modified : a.id < b.id;
}

std::vector<File> List(const fs::path& root)
{
	std::vector<File> files;
	if (root.empty()) return files;
	std::error_code ec;
	const auto base = fs::canonical(root, ec); // the operator's log folder may itself be a link
	if (ec) return files;
	fs::recursive_directory_iterator it(base, fs::directory_options::skip_permission_denied, ec), end;
	for (; !ec && it != end; it.increment(ec)) {
		const auto path = it->path();
		if (it.depth() >= 3 || !Plain(path)) it.disable_recursion_pending();
		if (!Plain(path) || !fs::is_regular_file(it->symlink_status(ec)) || ec) {
			ec.clear();
			continue;
		}
		const auto extension = Lower(Name(path.extension()));
		if (extension != ".log" && extension != ".txt") continue;
		const auto relative = path.lexically_relative(base);
		if (fs::canonical(path, ec) != path || ec) { ec.clear(); continue; }
		const auto size = it->file_size(ec);
		if (ec) { ec.clear(); continue; }
		const auto modified = it->last_write_time(ec);
		if (ec) { ec.clear(); continue; }
		const auto identity = Identify(path);
		if (!identity) continue;
		files.push_back({relative, auth::Hex(auth::Sha256(Name(relative))), size, modified, *identity});
		// The heap retains the newest 2,000 files regardless of traversal order.
		std::push_heap(files.begin(), files.end(), Newer);
		if (files.size() > 2000) {
			std::pop_heap(files.begin(), files.end(), Newer);
			files.pop_back();
		}
	}
	std::sort_heap(files.begin(), files.end(), Newer);
	return files;
}

// Open each component without following links. Keep directory handles open
// across the read, and compare the opened file with the current directory entry.
class Reader {
public:
	~Reader() {
#ifdef _WIN32
		for (auto handle : handles) CloseHandle(handle);
#else
		if (fd >= 0) close(fd);
#endif
	}

	bool Open(const fs::path& root, const fs::path& relative, Identity expected)
	{
		std::error_code ec;
		const auto base = fs::canonical(root, ec);
		if (ec) return false;
		const auto path = base / relative;
		if (fs::canonical(path, ec) != path || ec) return false;
#ifdef _WIN32
		auto current = base;
		auto pin = [&](bool directory) {
			auto handle = CreateFileW(current.c_str(), directory ? FILE_READ_ATTRIBUTES : GENERIC_READ,
				FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
				FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
			if (handle == INVALID_HANDLE_VALUE) return false;
			handles.push_back(handle);
			BY_HANDLE_FILE_INFORMATION info{};
			if (!GetFileInformationByHandle(handle, &info) ||
				(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
				bool(info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != directory) return false;
			return true;
		};
		if (!pin(true)) return false;
		for (auto it = relative.begin(); it != relative.end(); ++it) {
			current /= *it;
			if (!pin(std::next(it) != relative.end())) return false;
		}
		BY_HANDLE_FILE_INFORMATION first{}, second{};
		auto check = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
			nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
		if (check == INVALID_HANDLE_VALUE) return false;
		const bool same = GetFileInformationByHandle(handles.back(), &first) &&
			GetFileInformationByHandle(check, &second) &&
			first.dwVolumeSerialNumber == second.dwVolumeSerialNumber &&
			first.nFileIndexHigh == second.nFileIndexHigh && first.nFileIndexLow == second.nFileIndexLow &&
			expected == Identity{first.dwVolumeSerialNumber, (uint64_t(first.nFileIndexHigh) << 32) | first.nFileIndexLow};
		CloseHandle(check);
		return same && fs::canonical(path, ec) == path && !ec;
#else
		fd = open(base.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
		if (fd < 0) return false;
		for (auto it = relative.begin(); it != relative.end(); ++it) {
			const bool directory = std::next(it) != relative.end();
			const int next = openat(fd, it->c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC |
				(directory ? O_DIRECTORY : O_NONBLOCK));
			close(fd);
			fd = next;
			if (fd < 0) return false;
		}
		struct stat opened{}, current{};
		return fstat(fd, &opened) == 0 && S_ISREG(opened.st_mode) &&
			lstat(path.c_str(), &current) == 0 && opened.st_dev == current.st_dev &&
			opened.st_ino == current.st_ino &&
			expected == Identity{static_cast<uint64_t>(opened.st_dev), static_cast<uint64_t>(opened.st_ino)} && fs::canonical(path, ec) == path && !ec;
#endif
	}

	std::optional<uint64_t> Size() const
	{
#ifdef _WIN32
		LARGE_INTEGER size{};
		if (!GetFileSizeEx(handles.back(), &size)) return {};
		return size.QuadPart;
#else
		struct stat info{};
		if (fstat(fd, &info) != 0) return {};
		return info.st_size;
#endif
	}

	bool Read(uint64_t offset, std::string& bytes)
	{
		size_t done = 0;
		while (done < bytes.size()) {
#ifdef _WIN32
			LARGE_INTEGER pos{};
			pos.QuadPart = offset + done;
			DWORD count = 0;
			if (!SetFilePointerEx(handles.back(), pos, nullptr, FILE_BEGIN) ||
				!ReadFile(handles.back(), bytes.data() + done, static_cast<DWORD>(bytes.size() - done), &count, nullptr)) return false;
#else
			const auto count = pread(fd, bytes.data() + done, bytes.size() - done, offset + done);
			if (count < 0) return false;
#endif
			if (!count) return false;
			done += count;
		}
		return true;
	}
private:
#ifdef _WIN32
	std::vector<HANDLE> handles;
#else
	int fd = -1;
#endif
};

struct ServerLogLine {
	uint64_t    offset;
	std::string text;
};

Response Missing() { return Response::Error(404, "not_found", "Log file is unavailable."); }
Response Unavailable() { return Response::Error(503, "unavailable", "Log read unavailable."); }
Response Rotated(uint64_t size) { return Ok({{"rotated", true}, {"size", size}, {"lines", json::array()}, {"start", 0}, {"next", 0}}); }
}

// Hide whole sensitive lines, as in the local viewer. Strip escape sequences
// first so formatting cannot split a secret label.
std::string RedactServerLog(std::string_view line)
{
	if (line.size() > 8192) return "[Long line omitted]";
	std::string clean;
	for (size_t i = 0; i < line.size(); ++i) {
		const auto c = static_cast<unsigned char>(line[i]);
		if (c == 27) {
			if (++i == line.size()) break;
			if (line[i] == '[') {
				while (++i < line.size() && !(line[i] >= '@' && line[i] <= '~')) {}
			} else if (line[i] == ']' || line[i] == 'P' || line[i] == '_' || line[i] == '^' || line[i] == 'X') {
				while (++i < line.size() && line[i] != '\a') {
					if (line[i] == 27 && i + 1 < line.size() && line[i + 1] == '\\') { ++i; break; }
				}
			}
			continue;
		}
		if (c == 0xc2 && i + 1 < line.size() && static_cast<unsigned char>(line[i + 1]) >= 0x80 &&
			static_cast<unsigned char>(line[i + 1]) <= 0x9f) return "[Sensitive line hidden]";
		if (c < 32 && c != '\t' && c != '\r') return "[Sensitive line hidden]";
		if (c != '\r' && c != 127) clean += line[i];
	}
	const auto lower = Lower(clean);
	for (const auto* marker : {"password", "passwd", "passphrase", "pwd", "secret", "credential",
		"token", "bearer", "authorization", "cookie", "webhook", "login_key", "login key",
		"session_key", "session key", "session-key", "api_key", "api-key", "api key", "apikey", "private key", "access key", "shared key", "login-key", "loginkey", "://", "www."}) {
		if (lower.find(marker) != std::string::npos) return "[Sensitive line hidden]";
	}
	size_t opaque = 0;
	for (const auto c : clean) {
		if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
			(c >= '0' && c <= '9') || c == '_' || c == '+' || c == '/' || c == '=' || c == '-') {
			if (++opaque >= 40) return "[Sensitive line hidden]";
		} else {
			opaque = 0;
		}
	}
	return clean;
}

json ServerLogList(const fs::path& root)
{
	json files = json::array();
	const auto file_now   = fs::file_time_type::clock::now();
	const auto system_now = std::chrono::system_clock::now();
	for (const auto& file : List(root)) {
		// Measured from now: the direct file clock conversion differs between standard libraries.
		const auto time = std::chrono::duration_cast<std::chrono::seconds>(
			system_now.time_since_epoch() + (file.modified - file_now)).count();
		files.push_back({{"id", file.id}, {"name", Name(file.relative)}, {"size", file.size}, {"modified", time}});
	}
	return {{"files", files}};
}

Response ServerLogRead(const fs::path& root, const std::string& id,
	std::optional<uint64_t> offset, size_t limit, const std::string& query)
{
	const auto files = List(root);
	const auto file = std::find_if(files.begin(), files.end(), [&](const auto& item) { return item.id == id; });
	if (file == files.end()) return Missing();
	Reader reader;
	if (!reader.Open(root, file->relative, file->identity)) return Missing();
	const auto size = reader.Size();
	if (!size) return Unavailable();
	if ((offset && *offset > *size) || *size < file->size) return Rotated(*size);
	const auto budget = query.empty() ? std::clamp<size_t>(limit, 1, kLogReadLimit) : kLogSearchLimit;
	const auto tail_bytes = *size > budget && budget > 1 ? budget - 1 : budget;
	const auto start = query.empty() && offset ? *offset : *size - std::min<uint64_t>(*size, tail_bytes);
	// Include the preceding byte within the budget, to detect partial lines.
	const auto begin = start ? start - 1 : start;
	std::string data(static_cast<size_t>(std::min<uint64_t>(*size - begin, budget)), '\0');
	if (!reader.Read(begin, data)) {
		const auto after = reader.Size();
		return after && *after < *size ? Rotated(*after) : Unavailable();
	}
	const auto after = reader.Size();
	if (!after) return Unavailable();
	if (*after < *size) return Rotated(*after);
	size_t pos = 0;
	if (start) {
		const auto newline = data.find('\n');
		pos = newline == std::string::npos ? data.size() : newline + 1;
	}
	if (query.empty() && !offset) {
		// Tail keeps the latest lines even in files containing many short lines.
		size_t boundary = data.size();
		if (boundary && data.back() == '\n') --boundary;
		for (size_t i = 0; i < 5000 && boundary > pos; ++i) {
			const auto newline = data.rfind('\n', boundary - 1);
			if (newline == std::string::npos || newline < pos) { boundary = pos; break; }
			boundary = newline;
		}
		if (boundary > pos) pos = boundary + 1;
	}
	const auto first = begin + pos;
	uint64_t next = first;
	std::deque<ServerLogLine> found;
	const auto needle = Lower(query);
	size_t output = 0;
	while (pos < data.size()) {
		const auto newline = data.find('\n', pos);
		const bool complete = newline != std::string::npos;
		// At EOF, show a redacted snapshot of the unfinished line. Keep its
		// offset so a later poll replaces it when the writer appends.
		if (!complete && begin + data.size() < *size) break;
		const auto end = complete ? newline : data.size();
		auto text = RedactServerLog(std::string_view(data).substr(pos, end - pos));
		if (needle.empty() || (text != "[Sensitive line hidden]" && text != "[Long line omitted]" &&
			Lower(text).find(needle) != std::string::npos)) {
			if (needle.empty() && found.size() >= 5000) break;
			output += text.size();
			found.push_back({begin + pos, std::move(text)});
			// A search keeps the newest matches.
			while (!needle.empty() && (found.size() > 500 || output > kLogReadLimit)) {
				output -= found.front().text.size();
				found.pop_front();
			}
		}
		if (!complete) break;
		pos = end + 1;
		next = begin + pos;
	}
	// A very long unfinished line must not prevent following forever.
	if (next == first && data.size() == budget && begin + data.size() < *size) next = begin + data.size();
	json lines = json::array();
	for (auto& line : found) lines.push_back({{"offset", line.offset}, {"text", std::move(line.text)}});
	return Ok({{"rotated", false}, {"size", *size}, {"start", first}, {"next", next}, {"lines", lines}});
}

void RegisterServerLogs(http::Router& router, Services& s)
{
	struct Audited {
		std::mutex mutex;
		std::map<std::pair<std::string, std::string>, std::chrono::steady_clock::time_point> files;
	};
	auto audited = std::make_shared<Audited>();
	router.AddSession("GET", "server-logs", kServerLogPermissions,
		[&s](http::Request&, http::Reply reply) {
			s.workers.Then<Response>(s.loop, [root = s.log_dir](WorkerContext&) {
				return Ok(ServerLogList(root));
			}, reply);
		});
	router.AddSession("GET", "server-logs/read", kServerLogPermissions,
		[&s, audited](http::Request& req, http::Reply reply) {
			const auto id = req.QueryParam("file").value_or("");
			const auto query = req.QueryParam("q").value_or("");
			std::optional<uint64_t> offset;
			uint64_t limit = kLogReadLimit;
			auto number = [](const std::string& value, uint64_t& out) {
				const auto result = std::from_chars(value.data(), value.data() + value.size(), out);
				return result.ec == std::errc{} && result.ptr == value.data() + value.size();
			};
			const auto offset_text = req.QueryParam("offset");
			const auto limit_text = req.QueryParam("limit");
			uint64_t parsed = 0;
			if (offset_text && number(*offset_text, parsed)) offset = parsed;
			if (id.size() != 64 || query.size() > 128 || std::any_of(query.begin(), query.end(), [](unsigned char c) { return c < 32 || c == 127; }) ||
				(offset_text && !offset) ||
				(limit_text && (!number(*limit_text, limit) || limit == 0))) {
				return reply(Response::Error(400, "invalid", "Invalid log read parameters."));
			}
			hs::audit::Entry entry;
			entry.source = req.caller->AuditSource();
			entry.admin_id = req.caller->admin_id;
			entry.admin_name = req.caller->name;
			entry.role = auth::RoleName(req.caller->role);
			entry.request_id = req.request_id;
			entry.action = "server_logs.read";
			entry.target_type = "server_log";
			entry.target_key = id;
			const auto key = std::make_pair(req.caller->Key(), id);
			const auto retention = req.caller->via_token ? std::chrono::hours(24 * 30) : std::chrono::hours(12);
			s.workers.Then<Response>(s.loop, [root = s.log_dir, id, offset, limit, query, entry, key, audited, retention](WorkerContext& ctx) {
				auto response = ServerLogRead(root, id, offset, static_cast<size_t>(std::min<uint64_t>(limit, kLogReadLimit)), query);
				if (response.status != 200) return response;
				std::lock_guard lock(audited->mutex);
				const auto now = std::chrono::steady_clock::now();
				if (!audited->files.contains(key)) {
					for (auto it = audited->files.begin(); it != audited->files.end();) {
						if (it->second <= now) it = audited->files.erase(it);
						else ++it;
					}
					if (audited->files.size() >= 100000 || !ctx.connected || !ctx.store || !ctx.store->WriteAudit(entry))
						return Unavailable();
					audited->files.emplace(key, now + retention);
				}
				return response;
			}, reply);
		});
}
}
