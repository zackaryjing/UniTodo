#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

#include <sqlite3.h>

namespace todo {

std::filesystem::path utf8_path(std::string_view text);
std::string path_text(const std::filesystem::path& path);

class Statement {
public:
    Statement(sqlite3* db, std::string_view sql);
    ~Statement();
    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;

    void bind(int index, std::string_view value);
    void bind(int index, std::int64_t value);
    bool next();
    void run();
    std::string text(int index) const;
    std::int64_t integer(int index) const;

private:
    sqlite3_stmt* statement_ = nullptr;
};

class Database {
public:
    explicit Database(const std::filesystem::path& path);
    ~Database();
    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;

    void exec(std::string_view sql);
    Statement prepare(std::string_view sql);
    std::string metadata(std::string_view key, std::string_view fallback = {});
    void metadata_set(std::string_view key, std::string_view value);
    void backup(const std::filesystem::path& destination);
    sqlite3* handle() const { return db_; }

private:
    sqlite3* db_ = nullptr;
};

class Transaction {
public:
    explicit Transaction(Database& db, bool write = true);
    ~Transaction();
    Transaction(const Transaction&) = delete;
    Transaction& operator=(const Transaction&) = delete;
    void commit();

private:
    Database& db_;
    bool committed_ = false;
};

void private_directory(const std::filesystem::path& directory);

}
