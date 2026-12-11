#include "protocol.hpp"

#include "options.hpp"
#include <httplib.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>

namespace {

bool authorized(const httplib::Request& request, const std::string& expected) {
    auto header = request.get_header_value("Authorization");
    if (header.size() != expected.size()) return false;
    unsigned int difference = 0;
    for (std::size_t index = 0; index < expected.size(); ++index) {
        difference |= static_cast<unsigned char>(header[index] ^ expected[index]);
    }
    return difference == 0;
}

void error(httplib::Response& response, int status, std::string_view message) {
    response.status = status;
    response.set_content(todo::Json{{"error", message}}.dump(), "application/json");
}

}

int main(int argc, char** argv) {
    Options options;
    bool run = false;
    auto code = parse_options(argc, argv, options, run);
    if (!run) return code;
    const auto& [address, port, database, token_file, certificate, key] = options;
    try {
        std::ifstream source(todo::utf8_path(token_file), std::ios::binary);
        std::string token;
        char input[258] = {};
        if (source) source.read(input, sizeof(input));
        if (!source.eof() || source.bad()) throw todo::InputError("Cannot read token file");
        token = todo::trim(std::string_view(input, static_cast<std::size_t>(source.gcount())));
        if (!todo::valid_token(token)) throw todo::InputError("Token must contain at least 32 random characters");
        if (certificate.empty() != key.empty()) throw todo::InputError("Specify both --cert and --key");

        std::unique_ptr<httplib::Server> server;
        if (!certificate.empty()) {
#ifdef CPPHTTPLIB_OPENSSL_SUPPORT
            server = std::make_unique<httplib::SSLServer>(certificate.c_str(), key.c_str());
            if (!server->is_valid()) throw todo::InputError("Could not open TLS certificate and key");
#else
            throw todo::InputError("This server was built without TLS support");
#endif
        } else {
            if (address != "127.0.0.1" && address != "::1") {
                throw todo::InputError("A public listener requires TLS");
            }
            server = std::make_unique<httplib::Server>();
        }

        auto path = todo::utf8_path(database);
        todo::private_directory(path.parent_path());
        todo::ServerStore store(path);
        std::mutex lock;
        auto expected = "Bearer " + token;
        server->new_task_queue = [] { return new httplib::ThreadPool(2, 32); };
        server->set_read_timeout(8, 0);
        server->set_write_timeout(8, 0);
        server->set_payload_max_length(todo::sync_body_limit);
        server->Get("/health", [](const auto&, auto& response) {
            response.set_content(R"({"status":"ok"})", "application/json");
        });
        server->Post("/api/v1/sync", [&](const auto& request, auto& response) {
            response.set_header("Cache-Control", "no-store");
            if (!authorized(request, expected)) {
                error(response, 401, "Unauthorized");
                return;
            }
            try {
                auto batch = todo::parse_request(todo::Json::parse(request.body));
                todo::SyncResponse result;
                {
                    std::lock_guard guard(lock);
                    result = store.sync(batch);
                }
                response.set_content(todo::response_json(result).dump(), "application/json");
            } catch (const todo::SyncConflict& issue) {
                error(response, 409, issue.what());
            } catch (const todo::InputError& issue) {
                error(response, 400, issue.what());
            } catch (const todo::Json::exception&) {
                error(response, 400, "Invalid sync JSON");
            } catch (const std::exception& issue) {
                std::cerr << "Database sync failed: " << issue.what() << '\n';
                error(response, 500, "Sync failed");
            }
        });

        std::cout << "todod listening on " << address << ':' << port << std::endl;
        if (!server->listen(address, port)) throw todo::InputError("Could not bind sync listener");
    } catch (const std::exception& issue) {
        std::cerr << issue.what() << '\n';
        return 1;
    }
}
