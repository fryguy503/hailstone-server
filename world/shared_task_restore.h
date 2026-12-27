#pragma once

#include <cstdint>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Tasks {

// The persisted task key is BIGINT. Keep children's fetch order within each task,
// including malformed, duplicated activity IDs that OrderActivities must reject.
template<typename Row>
std::unordered_map<int64_t, std::vector<Row>> GroupSharedTaskRows(std::vector<Row> rows)
{
	std::unordered_map<int64_t, std::vector<Row>> grouped;
	for (auto& row : rows) {
		grouped[row.shared_task_id].emplace_back(std::move(row));
	}
	return grouped;
}

} // namespace Tasks
