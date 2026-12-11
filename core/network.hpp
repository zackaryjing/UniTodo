#pragma once

#include "protocol.hpp"

namespace todo {

struct Config {
    std::string url;
    std::string token;
    std::string ca;

    bool operator==(const Config&) const = default;
};

std::string read_file(const std::filesystem::path& path, std::size_t limit);
void validate_config(Config& config);
Config load_config(const std::filesystem::path& directory);
void save_config(const std::filesystem::path& directory, Config config);
void synchronize(const std::filesystem::path& directory);

}
