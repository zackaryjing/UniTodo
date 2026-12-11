#pragma once

#include <string>

struct Options {
    std::string address = "127.0.0.1";
    int port = 8766;
    std::string database;
    std::string token_file;
    std::string certificate;
    std::string key;
};

int parse_options(int argc, char** argv, Options& options, bool& run);
