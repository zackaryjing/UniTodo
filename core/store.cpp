#include "store.hpp"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <set>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace todo {
namespace fs = std::filesystem;
namespace {

fs::path database_path(const fs::path& directory) {
    private_directory(directory);
    return directory / "tasks.sqlite3";
}

fs::path environment(const char* key) {
#ifdef _WIN32
    if (auto* value = _wgetenv(fs::path(key).c_str()); value && *value) return value;
#else
    if (auto* value = std::getenv(key); value && *value) return value;
#endif
    return {};
}

void create_backup_file(const fs::path& path) {
#ifdef _WIN32
    auto handle = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) throw InputError("Cannot create backup. Choose a new file.");
    CloseHandle(handle);
#else
    int fd = open(path.c_str(), O_CREAT | O_EXCL | O_WRONLY, 0600);
    if (fd < 0) throw InputError("Cannot create backup. Choose a new file.");
    close(fd);
#endif
}

}

fs::path data_directory() {
    auto root = environment("UNITODO_HOME");
    if (!root.empty()) return root;
#ifdef _WIN32
    root = environment("LOCALAPPDATA");
    if (!root.empty()) return root / "UniTodo";
#else
    root = environment("XDG_DATA_HOME");
    if (!root.empty()) return root / "unitodo";
    root = environment("HOME");
    if (!root.empty()) return root / ".local" / "share" / "unitodo";
#endif
    throw InputError("Set UNITODO_HOME to a directory for your tasks");
}

Store::Store(const fs::path& directory) : db_(database_path(directory)) {
    db_.exec(R"sql(
        CREATE TABLE IF NOT EXISTS tasks (
            id TEXT PRIMARY KEY, body TEXT NOT NULL, deleted INTEGER NOT NULL
        );
        CREATE TABLE IF NOT EXISTS outbox (
            seq INTEGER PRIMARY KEY AUTOINCREMENT, id TEXT NOT NULL UNIQUE,
            task_id TEXT NOT NULL, at TEXT NOT NULL, patch TEXT NOT NULL
        );
        CREATE INDEX IF NOT EXISTS outbox_task ON outbox(task_id, seq);
        CREATE TABLE IF NOT EXISTS history (
            seq INTEGER PRIMARY KEY AUTOINCREMENT, inverse TEXT NOT NULL
        );
    )sql");
}

std::vector<Task> Store::list(const Query& query) {
    auto rows = db_.prepare("SELECT body FROM tasks WHERE deleted=0");
    std::vector<Task> tasks;
    while (rows.next()) tasks.push_back(parse_task(Json::parse(rows.text(0))));
    filter_and_sort(tasks, query);
    return tasks;
}

std::optional<Task> Store::find(std::string_view id) {
    auto row = db_.prepare("SELECT body FROM tasks WHERE id=?");
    row.bind(1, id);
    if (!row.next()) return std::nullopt;
    return parse_task(Json::parse(row.text(0)));
}

void Store::put(const Task& task) {
    auto write = db_.prepare(R"sql(
        INSERT INTO tasks VALUES(?,?,?)
        ON CONFLICT(id) DO UPDATE SET body=excluded.body, deleted=excluded.deleted
    )sql");
    write.bind(1, task.id);
    write.bind(2, task_json(task).dump());
    write.bind(3, static_cast<std::int64_t>(task.deleted_at.has_value()));
    write.run();
}

void Store::queue(const Task& task, const Operation& operation) {
    put(task);
    auto insert = db_.prepare("INSERT INTO outbox(id,task_id,at,patch) VALUES(?,?,?,?)");
    insert.bind(1, operation.id);
    insert.bind(2, operation.task_id);
    insert.bind(3, operation.at);
    insert.bind(4, operation.patch.dump());
    insert.run();
}

void Store::change(const Task& task, const Json& patch, Json& inverse, const std::string& at) {
    Operation operation{uuid(), task.id, at, patch};
    auto updated = apply_patch(task, operation);
    auto before = task_json(task);
    auto after = task_json(updated);
    Json restore = Json::object();
    for (auto field = patch.begin(); field != patch.end(); ++field) {
        if (before.at(field.key()) != after.at(field.key())) {
            restore[field.key()] = before.at(field.key());
        }
    }
    if (restore.empty()) return;
    if (patch.contains("completed")) {
        restore["completed"] = task.completed;
        restore["completed_at"] = before["completed_at"];
    }
    inverse.push_back({{"id", task.id}, {"patch", std::move(restore)}});
    queue(updated, operation);
}

void Store::save_undo(const Json& inverse) {
    if (inverse.empty()) return;
    auto write = db_.prepare("INSERT INTO history(inverse) VALUES(?)");
    write.bind(1, inverse.dump());
    write.run();
    db_.exec("DELETE FROM history WHERE seq <= (SELECT MAX(seq)-100 FROM history)");
}

void Store::reindex(std::vector<Task>& tasks, Json& inverse, const std::string& at) {
    std::int64_t position = 0;
    for (auto& task : tasks) {
        position += position_step;
        change(task, {{"position", position}}, inverse, at);
        task.position = position;
    }
}

std::vector<Task> Store::add(const std::vector<Draft>& drafts, std::string_view anchor, bool above) {
    if (drafts.empty()) return {};
    if (drafts.size() > 10000) throw InputError("Import up to 10000 tasks at a time");
    Transaction transaction(db_);
    auto tasks = list({Filter::all, Sort::manual, {}, {}});
    auto target = std::find_if(tasks.begin(), tasks.end(), [&](const Task& task) { return task.id == anchor; });
    if (!anchor.empty() && target == tasks.end()) throw InputError("The selected task was removed");
    if (target != tasks.end() && !above) ++target;
    auto offset = static_cast<std::size_t>(target - tasks.begin());
    auto bounds = [&]() {
        auto lower = offset == 0 ? -position_limit : tasks[offset - 1].position;
        auto upper = offset == tasks.size() ? position_limit : tasks[offset].position;
        return std::pair(lower, upper);
    };
    auto at = utc_now();
    Json inverse = Json::array();
    auto [lower, upper] = bounds();
    auto count = static_cast<std::int64_t>(drafts.size());
    if (upper - lower <= count) {
        reindex(tasks, inverse, at);
        std::tie(lower, upper) = bounds();
    }
    auto step = std::min(position_step, (upper - lower) / (count + 1));
    std::int64_t position = lower;
    if (offset == 0) {
        position = tasks.empty() ? 0 : upper - step * (count + 1);
    }
    std::vector<Task> added;
    for (const auto& draft : drafts) {
        position += step;
        Operation operation{uuid(), uuid(), at,
            {{"title", draft.title}, {"completed", draft.completed},
             {"note", draft.note}, {"tags", draft.tags}, {"position", position},
             {"created_at", at}, {"completed_at", draft.completed ? Json(at) : Json(nullptr)}}};
        auto task = apply_patch(std::nullopt, operation);
        queue(task, operation);
        inverse.push_back({{"id", task.id}, {"patch", {{"deleted_at", at}}}});
        added.push_back(std::move(task));
    }
    save_undo(inverse);
    transaction.commit();
    return added;
}

void Store::edit(const std::vector<std::string>& ids, const Json& patch) {
    Transaction transaction(db_);
    Json inverse = Json::array();
    auto at = utc_now();
    for (const auto& id : ids) {
        auto task = find(id);
        if (!task || task->deleted_at) throw InputError("The selected task was removed");
        change(*task, patch, inverse, at);
    }
    save_undo(inverse);
    transaction.commit();
}

void Store::complete(const std::vector<std::string>& ids, std::optional<bool> value) {
    Transaction transaction(db_);
    Json inverse = Json::array();
    auto at = utc_now();
    for (const auto& id : ids) {
        auto task = find(id);
        if (!task || task->deleted_at) throw InputError("The selected task was removed");
        bool completed = value.value_or(!task->completed);
        if (completed != task->completed) {
            change(*task, {{"completed", completed}, {"completed_at", completed ? Json(at) : Json(nullptr)}},
                   inverse, at);
        }
    }
    save_undo(inverse);
    transaction.commit();
}

void Store::remove(const std::vector<std::string>& ids) {
    edit(ids, {{"deleted_at", utc_now()}});
}

void Store::move(std::string_view id, std::string_view neighbor) {
    if (id == neighbor) return;
    Transaction transaction(db_);
    auto tasks = list({Filter::all, Sort::manual, {}, {}});
    auto find_id = [&](std::string_view value) {
        return std::find_if(tasks.begin(), tasks.end(), [&](const Task& task) { return task.id == value; });
    };
    auto first = find_id(id);
    auto second = find_id(neighbor);
    if (first == tasks.end() || second == tasks.end()) throw InputError("The selected task was removed");
    auto at = utc_now();
    Json inverse = Json::array();
    if (std::adjacent_find(tasks.begin(), tasks.end(), [](const Task& a, const Task& b) {
            return a.position == b.position;
        }) != tasks.end()) {
        reindex(tasks, inverse, at);
    }
    change(*first, {{"position", second->position}}, inverse, at);
    change(*second, {{"position", first->position}}, inverse, at);
    save_undo(inverse);
    transaction.commit();
}

bool Store::undo() {
    Transaction transaction(db_);
    auto row = db_.prepare("SELECT seq,inverse FROM history ORDER BY seq DESC LIMIT 1");
    if (!row.next()) return false;
    auto seq = row.integer(0);
    auto operations = Json::parse(row.text(1));
    auto at = utc_now();
    Json ignored = Json::array();
    for (auto index = operations.rbegin(); index != operations.rend(); ++index) {
        auto task = find(index->at("id").get<std::string>());
        if (!task) continue;
        auto patch = index->at("patch");
        if (patch.contains("deleted_at") && patch["deleted_at"].is_string()) patch["deleted_at"] = at;
        change(*task, patch, ignored, at);
    }
    auto erase = db_.prepare("DELETE FROM history WHERE seq=?");
    erase.bind(1, seq);
    erase.run();
    transaction.commit();
    return true;
}

void Store::backup(const fs::path& path) {
    create_backup_file(path);
    try {
        db_.backup(path);
    } catch (...) {
        std::error_code error;
        fs::remove(path, error);
        throw;
    }
}

LocalStatus Store::status() {
    Transaction transaction(db_, false);
    LocalStatus status;
    status.server_id = db_.metadata("server_id");
    status.cursor = std::stoll(db_.metadata("cursor", "0"));
    status.synced_at = db_.metadata("synced_at");
    auto queued = db_.prepare("SELECT COUNT(*) FROM outbox");
    if (queued.next()) status.queued = queued.integer(0);
    transaction.commit();
    return status;
}

std::int64_t Store::data_version() {
    auto get = db_.prepare("PRAGMA data_version");
    return get.next() ? get.integer(0) : 0;
}

SyncRequest Store::snapshot() {
    Transaction transaction(db_, false);
    SyncRequest request{db_.metadata("server_id"), std::stoll(db_.metadata("cursor", "0")), {}};
    auto rows = db_.prepare("SELECT id,task_id,at,patch FROM outbox ORDER BY seq LIMIT ?");
    rows.bind(1, static_cast<std::int64_t>(sync_batch));
    while (rows.next()) {
        request.operations.push_back({rows.text(0), rows.text(1), rows.text(2), Json::parse(rows.text(3))});
    }
    transaction.commit();
    return request;
}

bool Store::apply_sync(const SyncRequest& request, const SyncResponse& response) {
    Transaction transaction(db_);
    if (db_.metadata("server_id") != request.server_id ||
        std::stoll(db_.metadata("cursor", "0")) != request.since) {
        return false;
    }

    for (const auto& operation : request.operations) {
        auto erase = db_.prepare("DELETE FROM outbox WHERE id=?");
        erase.bind(1, operation.id);
        erase.run();
    }

    std::map<std::string, Task> latest;
    for (const auto* tasks : {&response.changes, &response.applied}) {
        for (const auto& task : *tasks) {
            auto current = latest.find(task.id);
            if (current == latest.end() || current->second.revision < task.revision) {
                latest[task.id] = task;
            }
        }
    }
    for (auto& [id, remote] : latest) {
        auto local = find(id);
        if (local && local->revision > remote.revision) continue;
        auto pending = db_.prepare("SELECT id,at,patch FROM outbox WHERE task_id=? ORDER BY seq");
        pending.bind(1, id);
        while (pending.next()) {
            remote = apply_patch(remote, {pending.text(0), id, pending.text(1), Json::parse(pending.text(2))});
        }
        put(remote);
    }

    db_.metadata_set("server_id", response.server_id);
    db_.metadata_set("cursor", std::to_string(response.cursor));
    if (!response.more) db_.metadata_set("synced_at", utc_now());
    transaction.commit();
    return true;
}

}
