#pragma once

#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

namespace todo {

using Json = nlohmann::json;
using Timestamp = std::optional<std::string>;

constexpr std::int64_t position_step = 1024;
constexpr std::int64_t position_limit = std::int64_t{1} << 52;
constexpr std::size_t sync_batch = 100;
constexpr std::size_t sync_body_limit = 12 * 1024 * 1024;

class InputError : public std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct Draft {
    std::string title;
    bool completed = false;
    std::string note;
    std::vector<std::string> tags;
};

struct Task : Draft {
    std::string id;
    std::int64_t position = 0;
    std::string created_at;
    std::string updated_at;
    Timestamp completed_at;
    Timestamp deleted_at;
    std::int64_t revision = 0;
};

struct Operation {
    std::string id;
    std::string task_id;
    std::string at;
    Json patch;
};

enum class Filter { all, pending, completed };
enum class Sort { manual, created, title };

struct Query {
    Filter filter = Filter::pending;
    Sort sort = Sort::manual;
    std::string search;
    std::string tag;
};

std::string uuid();
std::string utc_now();
std::string trim(std::string_view value);
Filter parse_filter(std::string_view value);
Sort parse_sort(std::string_view value);
void filter_and_sort(std::vector<Task>& tasks, const Query& query);

Task apply_patch(std::optional<Task> task, const Operation& operation);
Json task_json(const Task& task);
Task parse_task(const Json& json);
Json operation_json(const Operation& operation);
Operation parse_operation(const Json& json);
bool valid_id(std::string_view id);

std::string markdown(const std::vector<Task>& tasks);
std::vector<Draft> parse_markdown(std::string_view text, bool allow_plain = false);

}
