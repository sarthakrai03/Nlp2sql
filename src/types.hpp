// Shared data structures used by every module of the NL2SQL engine.
#pragma once
#include <algorithm>
#include <map>
#include <string>
#include <vector>

struct Column {
    std::string name, type;
    bool pk = false;
    bool numeric() const {
        std::string t = type;
        for (auto& c : t) c = (char)toupper((unsigned char)c);
        for (const char* k : {"INT", "REAL", "FLOA", "DOUB", "NUM", "DEC"})
            if (t.find(k) != std::string::npos) return true;
        return false;
    }
    bool idLike() const {
        if (pk) return true;
        std::string n = name;
        for (auto& c : n) c = (char)tolower((unsigned char)c);
        return n == "id" || (n.size() > 2 && n.compare(n.size() - 3, 3, "_id") == 0);
    }
};

struct Table {
    std::string name;
    std::vector<Column> cols;
    const Column* col(const std::string& n) const {
        for (auto& c : cols) if (c.name == n) return &c;
        return nullptr;
    }
};

struct FK { std::string fromT, fromC, toT, toC; };

struct Schema {
    std::vector<Table> tables;
    std::vector<FK> fks;
    const Table* table(const std::string& n) const {
        for (auto& t : tables) if (t.name == n) return &t;
        return nullptr;
    }
};

struct ValueHit { std::string table, column, value; };
using ValueIndex = std::map<std::string, std::vector<ValueHit>>;

struct ColRef {
    std::string table, col;
    bool valid() const { return !col.empty(); }
    bool operator==(const ColRef& o) const { return table == o.table && col == o.col; }
};

struct Cond {
    std::string table, col, op;          // op: = != > < >= <= BETWEEN IN NOT IN LIKE
    std::vector<std::string> vals;
    bool text = false;
    int pos = 0;
    std::string conn = "AND";
};

struct Alt { std::string label, sql; };

struct Plan {
    std::string intent = "SELECT";       // SELECT COUNT SUM AVG MAX MIN
    std::string primary;
    std::vector<ColRef> projection;
    ColRef aggCol;
    std::vector<ColRef> groupBy;
    std::vector<Cond> conds;
    ColRef orderCol;
    bool desc = false, distinct = false;
    int limit = -1;
    std::vector<std::string> notes;
    std::vector<ColRef> altOrder;        // other plausible ranking columns
    std::vector<std::string> tablesUsed;
    std::string error;
};

struct Check { std::string name; bool ok; std::string detail; };
