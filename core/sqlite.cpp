#include "sqlite.hpp"

#include <algorithm>
#include <chrono>
#include <stdexcept>
#include <thread>

namespace todo {
namespace fs = std::filesystem;
namespace {

void check(sqlite3* db, int status) {
    if (status != SQLITE_OK) throw std::runtime_error(sqlite3_errmsg(db));
}

}

fs::path utf8_path(std::string_view text) {
    return fs::path(std::u8string(text.begin(), text.end()));
}

std::string path_text(const fs::path& path) {
    auto text = path.u8string();
    return {text.begin(), text.end()};
}

void private_directory(const fs::path& directory) {
    if (!directory.empty() && fs::create_directories(directory)) {
#ifndef _WIN32
        fs::permissions(directory, fs::perms::owner_all);
#endif
    }
}

Statement::Statement(sqlite3* db, std::string_view sql) {
    check(db, sqlite3_prepare_v2(db, sql.data(), static_cast<int>(sql.size()), &statement_, nullptr));
}
Statement::~Statement() { sqlite3_finalize(statement_); }

void Statement::bind(int index, std::string_view value) {
    check(sqlite3_db_handle(statement_), sqlite3_bind_text(statement_, index,
        value.empty() ? "" : value.data(), static_cast<int>(value.size()), SQLITE_TRANSIENT));
}
void Statement::bind(int index, std::int64_t value) {
    check(sqlite3_db_handle(statement_), sqlite3_bind_int64(statement_, index, value));
}
bool Statement::next() {
    int status = sqlite3_step(statement_);
    if (status == SQLITE_ROW) return true;
    if (status == SQLITE_DONE) return false;
    throw std::runtime_error(sqlite3_errmsg(sqlite3_db_handle(statement_)));
}
void Statement::run() { next(); }

std::string Statement::text(int index) const {
    const auto* data = reinterpret_cast<const char*>(sqlite3_column_text(statement_, index));
    if (!data) return {};
    return {data, static_cast<std::size_t>(sqlite3_column_bytes(statement_, index))};
}
std::int64_t Statement::integer(int index) const { return sqlite3_column_int64(statement_, index); }

Database::Database(const fs::path& path) {
    auto name = path_text(path);
    int status = sqlite3_open_v2(name.c_str(), &db_, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
    try {
        if (!db_) throw std::runtime_error("Cannot open SQLite database");
        check(db_, status);
        sqlite3_busy_timeout(db_, 5000);
        exec("PRAGMA journal_mode=WAL");
        exec("CREATE TABLE IF NOT EXISTS meta (key TEXT PRIMARY KEY, value TEXT NOT NULL)");
    } catch (...) {
        sqlite3_close(db_);
        throw;
    }
}
Database::~Database() { sqlite3_close(db_); }

void Database::exec(std::string_view sql) {
    check(db_, sqlite3_exec(db_, std::string(sql).c_str(), nullptr, nullptr, nullptr));
}

Statement Database::prepare(std::string_view sql) { return Statement(db_, sql); }

std::string Database::metadata(std::string_view key, std::string_view fallback) {
    auto read = prepare("SELECT value FROM meta WHERE key=?");
    read.bind(1, key);
    return read.next() ? read.text(0) : std::string(fallback);
}

void Database::metadata_set(std::string_view key, std::string_view value) {
    auto set = prepare("INSERT INTO meta VALUES(?,?) ON CONFLICT(key) DO UPDATE SET value=excluded.value");
    set.bind(1, key);
    set.bind(2, value);
    set.run();
}

void Database::backup(const fs::path& destination) {
    Database target(destination);
    auto* backup = sqlite3_backup_init(target.handle(), "main", db_, "main");
    if (!backup) throw std::runtime_error(sqlite3_errmsg(target.handle()));
    int status = SQLITE_OK;
    int waits = 0;
    while (status != SQLITE_DONE) {
        status = sqlite3_backup_step(backup, 128);
        if (status == SQLITE_BUSY || status == SQLITE_LOCKED) {
            if (++waits >= 100) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        } else if (status != SQLITE_OK && status != SQLITE_DONE) {
            break;
        }
    }
    check(target.handle(), sqlite3_backup_finish(backup));
    if (status != SQLITE_DONE) throw std::runtime_error("Database backup was interrupted");
    target.exec("PRAGMA journal_mode=DELETE");
}

Transaction::Transaction(Database& db, bool write) : db_(db) {
    db_.exec(write ? "BEGIN IMMEDIATE" : "BEGIN");
}
Transaction::~Transaction() {
    if (!committed_) sqlite3_exec(db_.handle(), "ROLLBACK", nullptr, nullptr, nullptr);
}
void Transaction::commit() {
    db_.exec("COMMIT");
    committed_ = true;
}

}
