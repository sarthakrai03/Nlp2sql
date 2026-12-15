#include "sqlgen.hpp"
#include <set>
#include "entities.hpp"
#include "text_utils.hpp"

static std::string ident(const std::string& n) {
    static const std::set<std::string> reserved = {"group", "order", "select", "from", "where", "index", "table", "key", "values", "limit",
                                                    "desc", "asc", "check", "default", "references", "primary", "unique", "to", "by", "as", "in"};
    bool plain = !n.empty() && !isdigit((unsigned char)n[0]);
    for (char c : n) if (!isalnum((unsigned char)c) && c != '_') plain = false;
    if (plain && !reserved.count(tx::lower(n))) return n;
    return "\"" + n + "\"";
}

static std::string quote(const std::string& v) {
    std::string o = "'";
    for (char c : v) { if (c == '\'') o += "''"; else o += c; }
    return o + "'";
}

std::string generateSql(const Plan& p, const Schema& s) {
    auto steps = joinPath(s, p.primary, p.tablesUsed);
    bool joined = !steps.empty();
    auto ref = [&](const ColRef& c) { return joined ? ident(c.table) + "." + ident(c.col) : ident(c.col); };

    std::string sel;
    auto alias = [&](const std::string& fn) { return " AS " + tx::lower(fn) + "_" + p.aggCol.col; };
    if (p.intent == "SELECT") {
        if (p.projection.empty()) sel = joined ? ident(p.primary) + ".*" : "*";
        else for (size_t i = 0; i < p.projection.size(); i++) sel += (i ? ", " : "") + ref(p.projection[i]);
        if (p.distinct) sel = "DISTINCT " + sel;
    } else {
        for (auto& g : p.groupBy) sel += ref(g) + ", ";
        if (p.intent == "COUNT")
            sel += p.aggCol.valid() && p.distinct ? "COUNT(DISTINCT " + ref(p.aggCol) + ") AS distinct_" + p.aggCol.col : "COUNT(*) AS total_count";
        else sel += p.intent + "(" + ref(p.aggCol) + ")" + alias(p.intent);
    }
    std::string sql = "SELECT " + sel + " FROM " + ident(p.primary);
    for (auto& st : steps) {
        const FK& f = st.fk;
        sql += " JOIN " + ident(st.table) + " ON " + ident(f.fromT) + "." + ident(f.fromC) + " = " + ident(f.toT) + "." + ident(f.toC);
    }
    // WHERE: consecutive OR-linked conditions are wrapped in parentheses, groups are joined with AND
    if (!p.conds.empty()) {
        std::vector<std::vector<std::string>> groups;
        for (size_t i = 0; i < p.conds.size(); i++) {
            const Cond& c = p.conds[i];
            std::string e = ref({c.table, c.col}) + " ";
            auto v = [&](const std::string& x) { return c.text ? quote(x) : x; };
            if (c.op == "BETWEEN") e += "BETWEEN " + v(c.vals[0]) + " AND " + v(c.vals[1]);
            else if (c.op == "IN" || c.op == "NOT IN") {
                e += c.op + " (";
                for (size_t k = 0; k < c.vals.size(); k++) e += (k ? ", " : "") + v(c.vals[k]);
                e += ")";
            } else e += c.op + " " + v(c.vals[0]);
            if (i > 0 && c.conn == "OR") groups.back().push_back(e);
            else groups.push_back({e});
        }
        sql += " WHERE ";
        for (size_t g = 0; g < groups.size(); g++) {
            std::string part;
            for (size_t k = 0; k < groups[g].size(); k++) part += (k ? " OR " : "") + groups[g][k];
            sql += (g ? " AND " : "") + (groups[g].size() > 1 ? "(" + part + ")" : part);
        }
    }
    if (!p.groupBy.empty()) {
        sql += " GROUP BY ";
        for (size_t i = 0; i < p.groupBy.size(); i++) sql += (i ? ", " : "") + ref(p.groupBy[i]);
    }
    if (p.orderCol.valid()) sql += " ORDER BY " + ref(p.orderCol) + (p.desc ? " DESC" : " ASC");
    if (p.limit > 0) sql += " LIMIT " + std::to_string(p.limit);
    return sql + ";";
}
