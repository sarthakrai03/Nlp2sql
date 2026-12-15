// Thin SQLite wrapper: schema reading, value lookup, query execution.
#pragma once
#include <string>
#include <vector>
#include "types.hpp"

struct sqlite3;

struct QueryResult {
    std::vector<std::string> cols;
    std::vector<std::vector<std::string>> rows;
    bool truncated = false;
    double ms = 0;
    std::string error;
};

class Database {
public:
    Database() = default;
    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;
    ~Database();
    bool open();                                   // fresh in-memory database
    void close();
    bool exec(const std::string& sql, std::string& err);
    void lockReadOnly();                           // PRAGMA query_only = ON
    Schema schema();
    std::vector<std::string> distinct(const std::string& table, const std::string& col, int limit);
    QueryResult query(const std::string& sql, size_t maxRows = 500);
    bool canPrepare(const std::string& sql, std::string& err);
    bool createTable(const std::string& name, const std::vector<std::string>& cols, const std::vector<std::string>& types,
                     const std::vector<std::vector<std::string>>& rows, std::string& err);
private:
    sqlite3* h = nullptr;
};

ValueIndex buildValueIndex(Database& db, const Schema& s);
