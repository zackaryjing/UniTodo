#pragma once

#include "store.hpp"

namespace todo {

class SyncConflict : public std::runtime_error {
    using std::runtime_error::runtime_error;
};

Json request_json(const SyncRequest& request);
SyncRequest parse_request(const Json& json);
Json response_json(const SyncResponse& response);
SyncResponse parse_response(const Json& json, const SyncRequest& request);
bool valid_token(std::string_view token);

class ServerStore {
public:
    explicit ServerStore(const std::filesystem::path& path);
    SyncResponse sync(const SyncRequest& request);

private:
    Database db_;
};

}
