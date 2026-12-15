// Engine: runs the full NL -> SQL pipeline and produces JSON for the web page.
#pragma once
#include <mutex>
#include <string>
#include "database.hpp"
#include "types.hpp"

struct Store {
    Database db;
    Schema schema;
    ValueIndex values;
    bool loaded = false;
};

class Engine {
public:
    bool init(const std::string& seedPath, std::string& err);
    std::string schemaJson(const std::string& mode);
    std::string query(const std::string& text, const std::string& mode);
    std::string runSql(const std::string& sql, const std::string& mode);
    std::string loadData(const std::string& raw);
private:
    Store& store(const std::string& mode) { return mode == "user" ? user : sample; }
    std::string queryImpl(const std::string& text, const std::string& mode);
    Store sample, user;
    std::mutex mu;
};
