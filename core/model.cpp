#include "model.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <random>

namespace todo {
namespace {

Json timestamp_json(const Timestamp& timestamp) {
    return timestamp ? Json(*timestamp) : Json(nullptr);
}

std::string get_text(const Json& value, std::size_t limit, std::string_view field,
                     bool multiline = false) {
    if (!value.is_string()) {
        throw InputError(std::string(field) + " must be text");
    }
    auto text = value.get<std::string>();
    if (text.size() > limit || std::any_of(text.begin(), text.end(), [](unsigned char ch) {
            return ch < 32 && ch != '\t' && ch != '\r' && ch != '\n';
        }) ||
        (!multiline && text.find_first_of("\r\n") != std::string::npos)) {
        throw InputError(std::string(field) + " is too long or contains a line break");
    }
    return text;
}

void validate_time(std::string_view value) {
    if (value.size() != 24 || value[4] != '-' || value[7] != '-' ||
        value[10] != 'T' || value[13] != ':' || value[16] != ':' ||
        value[19] != '.' || value[23] != 'Z') {
        throw InputError("Expected a UTC timestamp");
    }
    for (std::size_t index = 0; index < value.size(); ++index) {
        if (index == 4 || index == 7 || index == 10 || index == 13 ||
            index == 16 || index == 19 || index == 23) {
            continue;
        }
        if (value[index] < '0' || value[index] > '9') {
            throw InputError("Expected a UTC timestamp");
        }
    }
}

Timestamp get_timestamp(const Json& value) {
    if (value.is_null()) {
        return std::nullopt;
    }
    auto result = get_text(value, 24, "timestamp");
    validate_time(result);
    return result;
}

std::vector<std::string> get_tags(const Json& value) {
    if (!value.is_array() || value.size() > 24) {
        throw InputError("Expected up to 24 tags");
    }
    std::vector<std::string> tags;
    for (const auto& entry : value) {
        auto tag = trim(get_text(entry, 64, "Tag"));
        if (tag.empty()) {
            throw InputError("Tags must contain text");
        }
        if (std::find(tags.begin(), tags.end(), tag) == tags.end()) {
            tags.push_back(std::move(tag));
        }
    }
    return tags;
}

std::string lowercase_ascii(std::string_view value) {
    std::string result(value);
    for (auto& ch : result) {
        if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }
    return result;
}

std::string escaped_title(std::string_view title) {
    std::string result;
    for (char ch : title) {
        if (std::string_view(R"(\`*_{}[]<>|~)").find(ch) != std::string_view::npos) {
            result += '\\';
        }
        result += ch;
    }
    return result;
}

std::string unescaped_title(std::string_view title) {
    std::string result;
    while (!title.empty()) {
        if (title[0] == '\\' && title.size() > 1 &&
            std::string_view(R"(\`*_{}[]<>|~)").find(title[1]) != std::string_view::npos) {
            title.remove_prefix(1);
        }
        result += title.front();
        title.remove_prefix(1);
    }
    return result;
}

}

std::string uuid() {
    constexpr std::string_view hex = "0123456789abcdef";
    std::array<unsigned char, 16> bytes{};
    std::random_device random;
    for (std::size_t index = 0; index < bytes.size(); index += 4) {
        auto value = random();
        for (std::size_t offset = 0; offset < 4; ++offset) {
            bytes[index + offset] = static_cast<unsigned char>(value >> (offset * 8));
        }
    }
    bytes[6] = (bytes[6] & 0x0f) | 0x40;
    bytes[8] = (bytes[8] & 0x3f) | 0x80;
    std::string result;
    result.reserve(36);
    for (std::size_t index = 0; index < bytes.size(); ++index) {
        if (index == 4 || index == 6 || index == 8 || index == 10) {
            result += '-';
        }
        result += hex[bytes[index] >> 4];
        result += hex[bytes[index] & 0xf];
    }
    return result;
}

bool valid_id(std::string_view id) {
    if (id.size() != 36) {
        return false;
    }
    for (std::size_t index = 0; index < id.size(); ++index) {
        const char ch = id[index];
        if (index == 8 || index == 13 || index == 18 || index == 23) {
            if (ch != '-') {
                return false;
            }
        } else if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'))) {
            return false;
        }
    }
    return true;
}

std::string utc_now() {
    using namespace std::chrono;
    auto now = system_clock::now();
    auto seconds = floor<std::chrono::seconds>(now);
    auto stamp = system_clock::to_time_t(seconds);
    auto millis = duration_cast<milliseconds>(now - seconds).count();
    std::tm time{};
#ifdef _WIN32
    gmtime_s(&time, &stamp);
#else
    gmtime_r(&stamp, &time);
#endif
    std::array<char, 25> buffer{};
    std::strftime(buffer.data(), buffer.size(), "%Y-%m-%dT%H:%M:%S", &time);
    std::snprintf(buffer.data() + 19, 6, ".%03dZ", static_cast<int>(millis));
    return buffer.data();
}

std::string trim(std::string_view value) {
    auto start = value.find_first_not_of(" \t\r\n");
    if (start == std::string_view::npos) {
        return {};
    }
    return std::string(value.substr(start, value.find_last_not_of(" \t\r\n") - start + 1));
}

Filter parse_filter(std::string_view value) {
    if (value == "all") return Filter::all;
    if (value == "pending") return Filter::pending;
    if (value == "completed" || value == "done") return Filter::completed;
    throw InputError("Use all, pending or completed");
}

Sort parse_sort(std::string_view value) {
    if (value == "manual") return Sort::manual;
    if (value == "created") return Sort::created;
    if (value == "title") return Sort::title;
    throw InputError("Use manual, created or title");
}

void filter_and_sort(std::vector<Task>& tasks, const Query& query) {
    const auto needle = lowercase_ascii(query.search);
    const auto tag = lowercase_ascii(query.tag);
    auto matches = [&needle](const std::string& text) {
        return lowercase_ascii(text).find(needle) != std::string::npos;
    };
    std::erase_if(tasks, [&](const Task& task) {
        if (task.deleted_at || (query.filter == Filter::pending && task.completed) ||
            (query.filter == Filter::completed && !task.completed)) {
            return true;
        }
        if (!tag.empty() && std::none_of(task.tags.begin(), task.tags.end(), [&](const auto& name) {
            return lowercase_ascii(name) == tag;
        })) {
            return true;
        }
        return !needle.empty() && !matches(task.title) && !matches(task.note) &&
            std::none_of(task.tags.begin(), task.tags.end(), matches);
    });
    std::sort(tasks.begin(), tasks.end(), [&](const Task& left, const Task& right) {
        if (query.sort == Sort::created && left.created_at != right.created_at) {
            return left.created_at < right.created_at;
        }
        if (query.sort == Sort::title) {
            auto a = lowercase_ascii(left.title);
            auto b = lowercase_ascii(right.title);
            if (a != b) return a < b;
        }
        if (left.position != right.position) return left.position < right.position;
        return left.id < right.id;
    });
}

Task apply_patch(std::optional<Task> task, const Operation& operation) {
    const auto& patch = operation.patch;
    if (!patch.is_object() || patch.empty() || patch.size() > 8 || !valid_id(operation.task_id)) {
        throw InputError("Invalid task patch");
    }
    validate_time(operation.at);
    if (!task && (!patch.contains("title") || !patch.contains("created_at") || !patch.contains("position"))) {
        throw InputError("An unknown task requires a creation operation");
    }
    if (patch.contains("completed") != patch.contains("completed_at")) {
        throw InputError("Completion requires both status and timestamp");
    }
    Task updated = task.value_or(Task{});
    updated.id = operation.task_id;
    for (auto entry = patch.begin(); entry != patch.end(); ++entry) {
        const auto& key = entry.key();
        const auto& value = entry.value();
        if (key == "title") {
            updated.title = trim(get_text(value, 4096, "Title"));
            if (updated.title.empty()) throw InputError("Title is empty");
        } else if (key == "completed") {
            if (!value.is_boolean()) throw InputError("Completion must be true or false");
            updated.completed = value.get<bool>();
        } else if (key == "note") {
            updated.note = get_text(value, 16384, "Note", true);
        } else if (key == "tags") {
            updated.tags = get_tags(value);
        } else if (key == "position") {
            if (!value.is_number_integer() ||
                (value.is_number_unsigned() && value.get<std::uint64_t>() > position_limit)) {
                throw InputError("Invalid position");
            }
            updated.position = value.get<std::int64_t>();
            if (updated.position < -position_limit || updated.position > position_limit) {
                throw InputError("Position is out of range");
            }
        } else if (key == "created_at") {
            auto created = get_timestamp(value);
            if (!created || (task && task->created_at != *created)) {
                throw InputError("Creation time cannot change");
            }
            updated.created_at = *created;
        } else if (key == "completed_at") {
            updated.completed_at = get_timestamp(value);
        } else if (key == "deleted_at") {
            updated.deleted_at = get_timestamp(value);
        } else {
            throw InputError("Unknown task field " + key);
        }
    }
    if (updated.completed != updated.completed_at.has_value()) {
        throw InputError("Completion status and timestamp disagree");
    }
    if (task && task->deleted_at && (!patch.contains("deleted_at") || !patch["deleted_at"].is_null())) {
        return *task;
    }
    updated.updated_at = operation.at;
    return updated;
}

Json task_json(const Task& task) {
    return {
        {"id", task.id}, {"title", task.title}, {"completed", task.completed},
        {"note", task.note}, {"tags", task.tags}, {"position", task.position},
        {"created_at", task.created_at}, {"updated_at", task.updated_at},
        {"completed_at", timestamp_json(task.completed_at)},
        {"deleted_at", timestamp_json(task.deleted_at)}, {"revision", task.revision}
    };
}

Task parse_task(const Json& json) {
    auto fields = json;
    auto id = json.at("id").get<std::string>();
    auto at = json.at("updated_at").get<std::string>();
    const auto& value = json.at("revision");
    if (!value.is_number_integer() ||
        (value.is_number_unsigned() && value.get<std::uint64_t>() > INT64_MAX)) {
        throw InputError("Invalid task revision");
    }
    auto revision = value.get<std::int64_t>();
    if (revision < 0) throw InputError("Invalid task revision");
    fields.erase("id");
    fields.erase("updated_at");
    fields.erase("revision");
    auto task = apply_patch(std::nullopt, {"", std::move(id), std::move(at), std::move(fields)});
    task.revision = revision;
    return task;
}

Json operation_json(const Operation& operation) {
    return {{"id", operation.id}, {"task_id", operation.task_id},
            {"at", operation.at}, {"patch", operation.patch}};
}

Operation parse_operation(const Json& json) {
    Operation operation{json.at("id").get<std::string>(), json.at("task_id").get<std::string>(),
                        json.at("at").get<std::string>(), json.at("patch")};
    if (!valid_id(operation.id) || !valid_id(operation.task_id)) {
        throw InputError("Invalid operation or task UUID");
    }
    validate_time(operation.at);
    return operation;
}

std::string markdown(const std::vector<Task>& tasks) {
    std::string result;
    for (const auto& task : tasks) {
        result += task.completed ? "- [x] " : "- [ ] ";
        result += escaped_title(task.title);
        result += '\n';
    }
    return result;
}

std::vector<Draft> parse_markdown(std::string_view text, bool allow_plain) {
    std::vector<Draft> tasks;
    std::vector<Draft> plain;
    while (!text.empty()) {
        auto newline = text.find('\n');
        std::string line = trim(text.substr(0, newline));
        text.remove_prefix(newline == std::string_view::npos ? text.size() : newline + 1);
        if (line.size() > 6 && (line[0] == '-' || line[0] == '*' || line[0] == '+') &&
            line[1] == ' ' && line[2] == '[' && line[4] == ']' &&
            (line[5] == ' ' || line[5] == '\t') &&
            (line[3] == ' ' || line[3] == 'x' || line[3] == 'X')) {
            auto title = unescaped_title(trim(std::string_view(line).substr(6)));
            if (!title.empty()) tasks.push_back({std::move(title), line[3] != ' ', {}, {}});
        } else if (allow_plain && !line.empty()) {
            plain.push_back({std::move(line), false, {}, {}});
        }
    }
    if (allow_plain && tasks.empty()) return plain;
    return tasks;
}

}
