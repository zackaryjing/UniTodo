#pragma once

#include "model.hpp"
#include "sqlite.hpp"

namespace todo {

struct SyncRequest {
    std::string server_id;
    std::int64_t since = 0;
    std::vector<Operation> operations;
};

struct SyncResponse {
    std::string server_id;
    std::int64_t cursor = 0;
    bool more = false;
    std::vector<Task> changes;
    std::vector<Task> applied;
};

struct LocalStatus {
    std::string server_id;
    std::int64_t cursor = 0;
    std::int64_t queued = 0;
    std::string synced_at;
};

std::filesystem::path data_directory();

class Store {
public:
    explicit Store(const std::filesystem::path& directory);
    std::vector<Task> list(const Query& query = {});
    std::optional<Task> find(std::string_view id);
    std::vector<Task> add(const std::vector<Draft>& drafts, std::string_view anchor = {}, bool above = false);
    void edit(const std::vector<std::string>& ids, const Json& patch);
    void complete(const std::vector<std::string>& ids, std::optional<bool> value = {});
    void remove(const std::vector<std::string>& ids);
    void move(std::string_view id, std::string_view neighbor);
    bool undo();
    void backup(const std::filesystem::path& path);

    LocalStatus status();
    std::int64_t data_version();
    SyncRequest snapshot();
    bool apply_sync(const SyncRequest& request, const SyncResponse& response);

private:
    Database db_;

    void put(const Task& task);
    void queue(const Task& task, const Operation& operation);
    void change(const Task& task, const Json& patch, Json& inverse, const std::string& at);
    void save_undo(const Json& inverse);
    void reindex(std::vector<Task>& tasks, Json& inverse, const std::string& at);
};

}
