#include "protocol.hpp"

#include <limits>
#include <set>

namespace todo {
namespace {

constexpr int protocol_version = 1;

std::int64_t get_cursor(const Json& value) {
    if (!value.is_number_integer() ||
        (value.is_number_unsigned() &&
         value.get<std::uint64_t>() > std::numeric_limits<std::int64_t>::max())) {
        throw InputError("Invalid cursor");
    }
    auto cursor = value.get<std::int64_t>();
    if (cursor < 0) throw InputError("Invalid cursor");
    return cursor;
}

void check_version(const Json& json) {
    if (json.at("version") != protocol_version) throw InputError("Unsupported sync protocol version");
}

Json serialize_tasks(const std::vector<Task>& tasks) {
    Json result = Json::array();
    for (const auto& task : tasks) result.push_back(task_json(task));
    return result;
}

std::vector<Task> read_tasks(const Json& json) {
    if (!json.is_array() || json.size() > sync_batch) throw InputError("Invalid task batch");
    std::vector<Task> result;
    for (const auto& task : json) result.push_back(parse_task(task));
    return result;
}

std::optional<Task> get_task(Database& db, std::string_view id) {
    auto row = db.prepare("SELECT body FROM server_tasks WHERE id=?");
    row.bind(1, id);
    if (!row.next()) return std::nullopt;
    return parse_task(Json::parse(row.text(0)));
}

}

Json request_json(const SyncRequest& request) {
    Json operations = Json::array();
    for (const auto& operation : request.operations) operations.push_back(operation_json(operation));
    return {{"version", protocol_version}, {"server_id", request.server_id},
            {"since", request.since}, {"operations", std::move(operations)}};
}

SyncRequest parse_request(const Json& json) {
    check_version(json);
    SyncRequest request{json.at("server_id").get<std::string>(), get_cursor(json.at("since")), {}};
    if ((request.server_id.empty() && request.since != 0) ||
        (!request.server_id.empty() && !valid_id(request.server_id))) {
        throw InputError("Invalid server ID");
    }
    const auto& operations = json.at("operations");
    if (!operations.is_array() || operations.size() > sync_batch) throw InputError("Too many operations");
    std::set<std::string> ids;
    for (const auto& entry : operations) {
        auto operation = parse_operation(entry);
        if (!ids.insert(operation.id).second) throw InputError("Repeated operation ID in request");
        request.operations.push_back(std::move(operation));
    }
    return request;
}

Json response_json(const SyncResponse& response) {
    return {{"version", protocol_version}, {"server_id", response.server_id},
            {"cursor", response.cursor}, {"more", response.more},
            {"changes", serialize_tasks(response.changes)}, {"applied", serialize_tasks(response.applied)}};
}

SyncResponse parse_response(const Json& json, const SyncRequest& request) {
    check_version(json);
    SyncResponse response{json.at("server_id").get<std::string>(), get_cursor(json.at("cursor")),
                          json.at("more").get<bool>(), read_tasks(json.at("changes")),
                          read_tasks(json.at("applied"))};
    if (!valid_id(response.server_id) ||
        (!request.server_id.empty() && response.server_id != request.server_id) ||
        response.cursor < request.since || (response.more && response.cursor == request.since)) {
        throw InputError("Invalid sync cursor or server identity");
    }
    auto previous = request.since;
    for (const auto& task : response.changes) {
        if (task.revision <= previous || task.revision > response.cursor) {
            throw InputError("Invalid change revision");
        }
        previous = task.revision;
    }
    if (response.more && previous != response.cursor) throw InputError("Incomplete change page");

    std::set<std::string> expected;
    for (const auto& operation : request.operations) expected.insert(operation.task_id);
    for (const auto& task : response.applied) {
        if (task.revision <= 0 || expected.erase(task.id) != 1) throw InputError("Invalid sync acknowledgement");
    }
    if (!expected.empty()) throw InputError("Missing sync acknowledgement");
    return response;
}

bool valid_token(std::string_view token) {
    constexpr std::string_view allowed = "abcdefghijklmnopqrstuvwxyz"
                                         "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
                                         "0123456789._~-";
    return token.size() >= 32 && token.size() <= 256 &&
        token.find_first_not_of(allowed) == std::string_view::npos;
}

ServerStore::ServerStore(const std::filesystem::path& path) : db_(path) {
    Transaction transaction(db_);
    db_.exec(R"sql(
        CREATE TABLE IF NOT EXISTS server_tasks (
            id TEXT PRIMARY KEY, revision INTEGER NOT NULL UNIQUE, body TEXT NOT NULL
        );
        CREATE TABLE IF NOT EXISTS receipts (
            id TEXT PRIMARY KEY, task_id TEXT NOT NULL
        );
    )sql");
    if (db_.metadata("server_id").empty()) db_.metadata_set("server_id", uuid());
    transaction.commit();
}

SyncResponse ServerStore::sync(const SyncRequest& request) {
    Transaction transaction(db_);
    SyncResponse response;
    response.server_id = db_.metadata("server_id");
    auto revision = std::stoll(db_.metadata("revision", "0"));
    if ((!request.server_id.empty() && request.server_id != response.server_id) ||
        request.since > revision) {
        throw SyncConflict("The server database differs from the one paired with this client");
    }

    std::set<std::string> touched;
    for (const auto& operation : request.operations) {
        auto receipt = db_.prepare("SELECT task_id FROM receipts WHERE id=?");
        receipt.bind(1, operation.id);
        if (receipt.next()) {
            if (receipt.text(0) != operation.task_id) throw InputError("Operation ID already belongs to another task");
        } else {
            auto task = apply_patch(get_task(db_, operation.task_id), operation);
            task.revision = ++revision;
            auto update = db_.prepare(R"sql(
                INSERT INTO server_tasks VALUES(?,?,?)
                ON CONFLICT(id) DO UPDATE SET revision=excluded.revision, body=excluded.body
            )sql");
            update.bind(1, task.id);
            update.bind(2, task.revision);
            update.bind(3, task_json(task).dump());
            update.run();
            auto record = db_.prepare("INSERT INTO receipts VALUES(?,?)");
            record.bind(1, operation.id);
            record.bind(2, operation.task_id);
            record.run();
        }
        touched.insert(operation.task_id);
    }
    if (!request.operations.empty()) db_.metadata_set("revision", std::to_string(revision));
    for (const auto& id : touched) response.applied.push_back(get_task(db_, id).value());
    auto rows = db_.prepare("SELECT body FROM server_tasks WHERE revision>? ORDER BY revision LIMIT ?");
    rows.bind(1, request.since);
    rows.bind(2, static_cast<std::int64_t>(sync_batch + 1));
    while (rows.next()) {
        if (response.changes.size() == sync_batch) {
            response.more = true;
            break;
        }
        response.changes.push_back(parse_task(Json::parse(rows.text(0))));
    }
    response.cursor = response.more ? response.changes.back().revision : revision;
    transaction.commit();
    return response;
}

}
