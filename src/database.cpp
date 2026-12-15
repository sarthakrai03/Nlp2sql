#include "database.hpp"
#include <chrono>
#include "sqlite3.h"
#include "text_utils.hpp"

static std::string colText(sqlite3_stmt* st, int i) {
    const unsigned char* t = sqlite3_column_text(st, i);
    return t ? std::string(reinterpret_cast<const char*>(t)) : std::string();
}

static std::string qid(const std::string& s) { return "\"" + s + "\""; }

Database::~Database() { close(); }

bool Database::open() {
    close();
    return sqlite3_open(":memory:", &h) == SQLITE_OK;
}

void Database::close() {
    if (h) { sqlite3_close(h); h = nullptr; }
}

bool Database::exec(const std::string& sql, std::string& err) {
    char* m = nullptr;
    int rc = sqlite3_exec(h, sql.c_str(), nullptr, nullptr, &m);
    if (rc != SQLITE_OK) { err = m ? m : "unknown error"; sqlite3_free(m); return false; }
    return true;
}

void Database::lockReadOnly() { std::string e; exec("PRAGMA query_only=ON;", e); }

Schema Database::schema() {
    Schema s;
    std::vector<std::string> names;
    sqlite3_stmt* st = nullptr;
    sqlite3_prepare_v2(h, "SELECT name FROM sqlite_master WHERE type='table' AND name NOT LIKE 'sqlite_%' ORDER BY rowid", -1, &st, nullptr);
    while (sqlite3_step(st) == SQLITE_ROW) names.push_back(colText(st, 0));
    sqlite3_finalize(st);
    for (auto& n : names) {
        Table t;
        t.name = n;
        sqlite3_prepare_v2(h, ("PRAGMA table_info(" + qid(n) + ")").c_str(), -1, &st, nullptr);
        while (sqlite3_step(st) == SQLITE_ROW) {
            Column c;
            c.name = colText(st, 1);
            c.type = colText(st, 2);
            c.pk = sqlite3_column_int(st, 5) > 0;
            t.cols.push_back(c);
        }
        sqlite3_finalize(st);
        sqlite3_prepare_v2(h, ("PRAGMA foreign_key_list(" + qid(n) + ")").c_str(), -1, &st, nullptr);
        while (sqlite3_step(st) == SQLITE_ROW) s.fks.push_back({n, colText(st, 3), colText(st, 2), colText(st, 4)});
        sqlite3_finalize(st);
        s.tables.push_back(t);
    }
    return s;
}

std::vector<std::string> Database::distinct(const std::string& table, const std::string& col, int limit) {
    std::vector<std::string> out;
    sqlite3_stmt* st = nullptr;
    std::string sql = "SELECT DISTINCT " + qid(col) + " FROM " + qid(table) + " WHERE " + qid(col) + " IS NOT NULL LIMIT " + std::to_string(limit);
    if (sqlite3_prepare_v2(h, sql.c_str(), -1, &st, nullptr) != SQLITE_OK) return out;
    while (sqlite3_step(st) == SQLITE_ROW) out.push_back(colText(st, 0));
    sqlite3_finalize(st);
    return out;
}

QueryResult Database::query(const std::string& sql, size_t maxRows) {
    QueryResult r;
    auto t0 = std::chrono::steady_clock::now();
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(h, sql.c_str(), -1, &st, nullptr) != SQLITE_OK) { r.error = sqlite3_errmsg(h); return r; }
    int n = sqlite3_column_count(st);
    for (int i = 0; i < n; i++) r.cols.push_back(sqlite3_column_name(st, i));
    int rc;
    while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
        if (r.rows.size() >= maxRows) { r.truncated = true; break; }
        std::vector<std::string> row;
        for (int i = 0; i < n; i++) row.push_back(sqlite3_column_type(st, i) == SQLITE_NULL ? "NULL" : colText(st, i));
        r.rows.push_back(row);
    }
    if (rc != SQLITE_ROW && rc != SQLITE_DONE) r.error = sqlite3_errmsg(h);
    sqlite3_finalize(st);
    r.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    return r;
}

bool Database::canPrepare(const std::string& sql, std::string& err) {
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(h, sql.c_str(), -1, &st, nullptr) != SQLITE_OK) { err = sqlite3_errmsg(h); return false; }
    sqlite3_finalize(st);
    return true;
}

bool Database::createTable(const std::string& name, const std::vector<std::string>& cols, const std::vector<std::string>& types,
                           const std::vector<std::vector<std::string>>& rows, std::string& err) {
    std::string ddl = "CREATE TABLE " + qid(name) + "(";
    for (size_t i = 0; i < cols.size(); i++) ddl += (i ? ", " : "") + qid(cols[i]) + " " + types[i];
    ddl += ");";
    if (!exec("BEGIN;", err) || !exec(ddl, err)) return false;
    std::string ins = "INSERT INTO " + qid(name) + " VALUES(";
    for (size_t i = 0; i < cols.size(); i++) ins += i ? ",?" : "?";
    ins += ");";
    sqlite3_stmt* st = nullptr;
    if (sqlite3_prepare_v2(h, ins.c_str(), -1, &st, nullptr) != SQLITE_OK) { err = sqlite3_errmsg(h); return false; }
    for (auto& row : rows) {
        for (size_t i = 0; i < cols.size(); i++) {
            const std::string v = i < row.size() ? row[i] : "";
            if (v.empty()) sqlite3_bind_null(st, (int)i + 1);
            else if (types[i] == "INTEGER") sqlite3_bind_int64(st, (int)i + 1, std::stoll(v));
            else if (types[i] == "REAL") sqlite3_bind_double(st, (int)i + 1, std::stod(v));
            else sqlite3_bind_text(st, (int)i + 1, v.c_str(), -1, SQLITE_TRANSIENT);
        }
        sqlite3_step(st);
        sqlite3_reset(st);
    }
    sqlite3_finalize(st);
    return exec("COMMIT;", err);
}

// Index of every distinct text value -> where it lives. Lets the engine recognise
// words like "pune" or "computer" as values of a column.
ValueIndex buildValueIndex(Database& db, const Schema& s) {
    ValueIndex idx;
    for (auto& t : s.tables)
        for (auto& c : t.cols) {
            if (c.numeric() || c.idLike()) continue;
            auto vals = db.distinct(t.name, c.name, 2000);
            for (auto& v : vals) {
                auto words = tx::splitWords(v);
                if (words.empty()) continue;
                std::string key;
                for (size_t i = 0; i < words.size(); i++) key += (i ? " " : "") + tx::stem(words[i]);
                idx[key].push_back({t.name, c.name, v});
            }
        }
    return idx;
}
