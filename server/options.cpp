#include "options.hpp"

#include <CLI/CLI.hpp>

int parse_options(int argc, char** argv, Options& options, bool& run) {
    CLI::App app{"UniTodo single-user sync server"};
    app.add_option("--listen", options.address, "Bind address");
    app.add_option("--port", options.port)->check(CLI::Range(1, 65535));
    app.add_option("--db", options.database, "SQLite database path")->required();
    app.add_option("--token-file", options.token_file, "File containing the bearer token")->required();
    app.add_option("--cert", options.certificate, "TLS certificate chain in PEM format");
    app.add_option("--key", options.key, "PEM private key");
    CLI11_PARSE(app, argc, argv);
    run = true;
    return 0;
}
