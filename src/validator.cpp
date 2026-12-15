#include "validator.hpp"
#include <set>
#include "text_utils.hpp"

bool allPassed(const std::vector<Check>& c) {
    for (auto& x : c) if (!x.ok) return false;
    return true;
}

// Blank out string literals so keyword checks do not trip on values like 'Update'.
static std::string stripLiterals(const std::string& sql) {
    std::string o;
    bool in = false;
    for (char c : sql) {
        if (c == '\'') { in = !in; o += ' '; continue; }
        o += in ? ' ' : c;
    }
    return o;
}

static Check readOnlyCheck(const std::string& sql) {
    static const std::set<std::string> bad = {"insert", "update", "delete", "drop", "alter", "create", "attach", "detach", "pragma", "replace", "vacuum", "reindex", "truncate"};
    std::string body = stripLiterals(sql);
    auto words = tx::splitWords(body);
    std::string first = words.empty() ? "" : words[0];
    if (first != "select") return {"Read-only: statement must start with SELECT", false, "found '" + first + "'"};
    for (auto& w : words) if (bad.count(w)) return {"Read-only: no data-changing keywords", false, "'" + w + "' is not allowed"};
    size_t semi = body.find(';');
    if (semi != std::string::npos && body.find_first_not_of(" \t\r\n", semi + 1) != std::string::npos)
        return {"Read-only: single statement only", false, "multiple statements found"};
    return {"Read-only: SELECT only, single statement", true, ""};
}

std::vector<Check> validatePlan(const Plan& p, const std::string& sql, const Schema& s, Database& db) {
    std::vector<Check> out;
    out.push_back(readOnlyCheck(sql));

    std::vector<std::string> bad;
    for (auto& t : p.tablesUsed) if (!s.table(t)) bad.push_back(t);
    out.push_back({"Table names exist in the schema", bad.empty(), bad.empty() ? "" : "unknown table " + bad[0]});

    std::vector<ColRef> refs = p.projection;
    refs.insert(refs.end(), p.groupBy.begin(), p.groupBy.end());
    if (p.aggCol.valid()) refs.push_back(p.aggCol);
    if (p.orderCol.valid()) refs.push_back(p.orderCol);
    for (auto& c : p.conds) refs.push_back({c.table, c.col});
    std::string badCol;
    for (auto& r : refs) { const Table* t = s.table(r.table); if (!t || !t->col(r.col)) badCol = r.table + "." + r.col; }
    out.push_back({"Column names exist in their tables", badCol.empty(), badCol.empty() ? "" : "unknown column " + badCol});

    static const std::set<std::string> ops = {"=", "!=", ">", "<", ">=", "<=", "BETWEEN", "IN", "NOT IN", "LIKE"};
    std::string badOp;
    for (auto& c : p.conds) if (!ops.count(c.op)) badOp = c.op;
    out.push_back({"Operators are valid", badOp.empty(), badOp.empty() ? "" : "bad operator " + badOp});

    std::string typeErr;
    for (auto& c : p.conds) {
        const Column* col = s.table(c.table) ? s.table(c.table)->col(c.col) : nullptr;
        if (!col) continue;
        bool numericOp = c.op == ">" || c.op == "<" || c.op == ">=" || c.op == "<=" || c.op == "BETWEEN";
        if (numericOp && !col->numeric()) typeErr = c.col + " is text, so '" + c.op + "' does not apply";
        if (!c.text && !col->numeric() && c.op == "=") typeErr = c.col + " is text but was compared to a number";
    }
    if ((p.intent == "SUM" || p.intent == "AVG") && p.aggCol.valid()) {
        const Column* col = s.table(p.aggCol.table) ? s.table(p.aggCol.table)->col(p.aggCol.col) : nullptr;
        if (col && !col->numeric()) typeErr = p.intent + " needs a numeric column, but " + p.aggCol.col + " is text";
    }
    out.push_back({"Value and column types are compatible", typeErr.empty(), typeErr});

    std::string err;
    bool ok = db.canPrepare(sql, err);
    out.push_back({"SQL compiles on the database engine", ok, err});
    return out;
}

std::vector<Check> validateSqlText(const std::string& sql, Database& db) {
    std::vector<Check> out;
    out.push_back(readOnlyCheck(sql));
    std::string err;
    bool ok = db.canPrepare(sql, err);
    out.push_back({"SQL compiles on the database engine", ok, err});
    return out;
}
