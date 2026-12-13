#include "network.hpp"

#include <array>
#include <fstream>
#include <memory>

#include <curl/curl.h>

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

struct CurlRun {
    CurlRun() {
        if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
            throw std::runtime_error("Could not initialize libcurl");
        }
    }
    ~CurlRun() { curl_global_cleanup(); }
};

void initialize() {
    static CurlRun curl;
}

using Url = std::unique_ptr<CURLU, decltype(&curl_url_cleanup)>;

std::string url_part(CURLU* url, CURLUPart part) {
    char* raw = nullptr;
    if (curl_url_get(url, part, &raw, 0) != CURLUE_OK) return {};
    std::unique_ptr<char, decltype(&curl_free)> value(raw, curl_free);
    return value.get();
}

bool is_loopback(std::string_view host) {
    return host == "localhost" || host == "127.0.0.1" || host == "[::1]";
}

std::size_t receive(char* data, std::size_t size, std::size_t count, void* user) {
    auto length = size * count;
    auto& response = *static_cast<std::string*>(user);
    if (length > sync_body_limit - response.size()) return 0;
    try {
        response.append(data, length);
        return length;
    } catch (...) {
        return 0;
    }
}

SyncResponse exchange(const Config& config, const SyncRequest& request) {
    initialize();
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> client(curl_easy_init(), curl_easy_cleanup);
    if (!client) throw std::runtime_error("Could not initialize HTTP request");

    struct Headers {
        curl_slist* list = nullptr;
        ~Headers() { curl_slist_free_all(list); }
        void append(const std::string& text) {
            auto* updated = curl_slist_append(list, text.c_str());
            if (!updated) throw std::bad_alloc();
            list = updated;
        }
    } headers;
    headers.append("Content-Type: application/json");
    headers.append("Authorization: Bearer " + config.token);
    headers.append("Expect:");

    auto url = config.url + "/api/v1/sync";
    auto request_body = request_json(request).dump();
    std::array<char, CURL_ERROR_SIZE> error{};
    std::string body;
    curl_easy_setopt(client.get(), CURLOPT_URL, url.c_str());
    curl_easy_setopt(client.get(), CURLOPT_HTTPHEADER, headers.list);
    curl_easy_setopt(client.get(), CURLOPT_POSTFIELDS, request_body.c_str());
    curl_easy_setopt(client.get(), CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(request_body.size()));
    curl_easy_setopt(client.get(), CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(client.get(), CURLOPT_CONNECTTIMEOUT_MS, 2500L);
    curl_easy_setopt(client.get(), CURLOPT_TIMEOUT_MS, 6000L);
    curl_easy_setopt(client.get(), CURLOPT_SSLVERSION, CURL_SSLVERSION_TLSv1_2);
    curl_easy_setopt(client.get(), CURLOPT_WRITEFUNCTION, receive);
    curl_easy_setopt(client.get(), CURLOPT_WRITEDATA, &body);
    curl_easy_setopt(client.get(), CURLOPT_ERRORBUFFER, error.data());
    if (config.url.starts_with("http://")) curl_easy_setopt(client.get(), CURLOPT_NOPROXY, "*");
    if (!config.ca.empty()) {
#ifdef _WIN32
        // Private CAs may omit a revocation endpoint. Schannel still rejects known revoked certificates.
        curl_easy_setopt(client.get(), CURLOPT_SSL_OPTIONS, static_cast<long>(CURLSSLOPT_REVOKE_BEST_EFFORT));
#endif
        curl_blob ca{const_cast<char*>(config.ca.data()), config.ca.size(), CURL_BLOB_COPY};
        auto code = curl_easy_setopt(client.get(), CURLOPT_CAINFO_BLOB, &ca);
        if (code != CURLE_OK) throw InputError("This libcurl does not support custom CA certificates");
    }
    auto code = curl_easy_perform(client.get());
    if (code != CURLE_OK) {
        throw std::runtime_error(error[0] ? error.data() : curl_easy_strerror(code));
    }
    long status = 0;
    curl_easy_getinfo(client.get(), CURLINFO_RESPONSE_CODE, &status);
    if (status == 401) throw InputError("Sync token was rejected");
    if (status == 409) throw SyncConflict("Server database changed. Use its matching backup or a fresh data directory.");
    if (status != 200) throw std::runtime_error("Sync server returned HTTP " + std::to_string(status));
    return parse_response(Json::parse(body), request);
}

void write_atomic(const fs::path& path, const std::string& body) {
    auto temporary = path.parent_path() / ("sync-" + uuid() + ".tmp");
    try {
#ifdef _WIN32
        {
            std::ofstream out(temporary, std::ios::binary);
            if (!(out << body << '\n') || !(out.close(), out)) throw InputError("Cannot save sync settings");
        }
        if (!MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            throw InputError("Cannot replace sync settings");
        }
#else
        int fd = open(temporary.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0600);
        if (fd < 0) throw InputError("Cannot create sync settings");
        auto remaining = std::string_view(body);
        while (!remaining.empty()) {
            auto size = write(fd, remaining.data(), remaining.size());
            if (size <= 0) break;
            remaining.remove_prefix(static_cast<std::size_t>(size));
        }
        if (close(fd) != 0 || !remaining.empty()) throw InputError("Cannot save sync settings");
        fs::rename(temporary, path);
#endif
    } catch (...) {
        std::error_code error;
        fs::remove(temporary, error);
        throw;
    }
}

}

std::string read_file(const fs::path& path, std::size_t limit) {
    std::ifstream input(path, std::ios::binary);
    if (!input) throw InputError("Cannot read " + path_text(path));
    std::string body;
    std::array<char, 8192> buffer{};
    do {
        input.read(buffer.data(), buffer.size());
        body.append(buffer.data(), static_cast<std::size_t>(input.gcount()));
        if (body.size() > limit) throw InputError("File is too large");
    } while (input);
    if (!input.eof() || input.bad()) throw InputError("Cannot read " + path_text(path));
    return body;
}

void validate_config(Config& config) {
    initialize();
    config.url = trim(config.url);
    config.token = trim(config.token);
    if (config.url.empty() && config.token.empty() && config.ca.empty()) return;
    if (!valid_token(config.token)) throw InputError("Use a random token of at least 32 characters");
    Url url(curl_url(), curl_url_cleanup);
    if (config.url.size() > 512 || !url || curl_url_set(url.get(), CURLUPART_URL,
            config.url.c_str(), CURLU_DISALLOW_USER) != CURLUE_OK ||
        config.url.find("://") == std::string::npos ||
        config.url.find_first_of("?#\r\n") != std::string::npos) {
        throw InputError("Enter a sync base URL such as https://todo.example.com");
    }
    const auto scheme = url_part(url.get(), CURLUPART_SCHEME);
    const auto host = url_part(url.get(), CURLUPART_HOST);
    if (scheme != "https" && !(scheme == "http" && is_loopback(host))) {
        throw InputError("Sync needs HTTPS for remote servers");
    }
    config.url = url_part(url.get(), CURLUPART_URL);
    while (!config.url.empty() && config.url.back() == '/') config.url.pop_back();
    if (config.ca.size() > 128 * 1024 ||
        (!config.ca.empty() && config.ca.find("-----BEGIN CERTIFICATE-----") == std::string::npos)) {
        throw InputError("Expected a PEM CA certificate");
    }
}

Config load_config(const fs::path& directory) {
    auto file = directory / "sync.json";
    if (!fs::exists(file)) return {};
    auto json = Json::parse(read_file(file, 256 * 1024));
    Config config{json.at("url").get<std::string>(), json.at("token").get<std::string>(),
                  json.value("ca", std::string{})};
    validate_config(config);
    return config;
}

void save_config(const fs::path& directory, Config config) {
    validate_config(config);
    private_directory(directory);
    auto json = Json{{"url", config.url}, {"token", config.token}, {"ca", config.ca}};
    write_atomic(directory / "sync.json", json.dump(2));
}

void synchronize(const fs::path& directory) {
    auto config = load_config(directory);
    if (config.url.empty()) throw InputError("Sync is not configured");
    Store store(directory);
    for (int batch = 0; batch < 64; ++batch) {
        auto request = store.snapshot();
        auto response = exchange(config, request);
        if (load_config(directory) != config) throw InputError("Sync settings changed. Retry sync.");
        if (store.apply_sync(request, response) && !response.more && store.status().queued == 0) return;
    }
    throw InputError("More changes are ready for the next sync");
}

}
