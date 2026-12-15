#include "engine.hpp"
#include <cstdio>
#include <fstream>
#include <sstream>
#include "entities.hpp"
#include "intent.hpp"
#include "sqlgen.hpp"
#include "text_utils.hpp"
#include "validator.hpp"

// ---------------- tiny JSON helpers ----------------
static std::string js(const std::string& s) {
    std::string o = "\"";
    for (unsigned char c : s) {
        switch (c) {
            case '"': o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; }
                else o += (char)c;
        }
    }
    return o + "\"";
}
static std::string jarr(const std::vector<std::string>& v) {
    std::string o = "[";
    for (size_t i = 0; i < v.size(); i++) o += (i ? "," : "") + js(v[i]);
    return o + "]";
}
static std::string jerr(const std::string& m) { return "{\"ok\":false,\"error\":" + js(m) + "}"; }

struct Stage {
    std::string title, hint;
    bool hasTokens = false;
    std::vector<std::string> tokens;
    std::vector<std::pair<std::string, std::string>> lines;
    std::vector<Check> checks;
    std::string toJson() const {
        std::string o = "{\"title\":" + js(title) + ",\"hint\":" + js(hint);
        if (hasTokens) o += ",\"tokens\":" + jarr(tokens);
        o += ",\"lines\":[";
        for (size_t i = 0; i < lines.size(); i++) o += (i ? "," : "") + std::string("{\"k\":") + js(lines[i].first) + ",\"v\":" + js(lines[i].second) + "}";
        o += "],\"checks\":[";
        for (size_t i = 0; i < checks.size(); i++)
            o += (i ? "," : "") + std::string("{\"name\":") + js(checks[i].name) + ",\"ok\":" + (checks[i].ok ? "true" : "false") + ",\"detail\":" + js(checks[i].detail) + "}";
        return o + "]}";
    }
};

static std::string stagesJson(const std::vector<Stage>& st) {
    std::string o = "[";
    for (size_t i = 0; i < st.size(); i++) o += (i ? "," : "") + st[i].toJson();
    return o + "]";
}

static std::string resultJson(const QueryResult& r) {
    std::string o = "{\"cols\":" + jarr(r.cols) + ",\"rows\":[";
    for (size_t i = 0; i < r.rows.size(); i++) o += (i ? "," : "") + jarr(r.rows[i]);
    char ms[32];
    snprintf(ms, sizeof ms, "%.2f", r.ms);
    return o + "],\"count\":" + std::to_string(r.rows.size()) + ",\"truncated\":" + (r.truncated ? "true" : "false") + ",\"ms\":" + ms + "}";
}

static std::string refStr(const ColRef& r, bool qualify) { return qualify ? r.table + "." + r.col : r.col; }

// ---------------- setup ----------------
bool Engine::init(const std::string& seedPath, std::string& err) {
    std::ifstream f(seedPath, std::ios::binary);
    if (!f) { err = "Cannot open " + seedPath + " (run the program from the project folder)"; return false; }
    std::stringstream ss;
    ss << f.rdbuf();
    if (!sample.db.open() || !sample.db.exec(ss.str(), err)) return false;
    sample.db.lockReadOnly();
    sample.schema = sample.db.schema();
    sample.values = buildValueIndex(sample.db, sample.schema);
    sample.loaded = true;
    user.db.open();
    return true;
}

std::string Engine::schemaJson(const std::string& mode) {
    std::lock_guard<std::mutex> lk(mu);
    Store& st = store(mode);
    std::string o = "{\"ok\":true,\"loaded\":" + std::string(st.loaded ? "true" : "false") + ",\"tables\":[";
    for (size_t i = 0; i < st.schema.tables.size(); i++) {
        auto& t = st.schema.tables[i];
        o += (i ? "," : "") + std::string("{\"name\":") + js(t.name) + ",\"columns\":[";
        for (size_t k = 0; k < t.cols.size(); k++)
            o += (k ? "," : "") + std::string("{\"name\":") + js(t.cols[k].name) + ",\"type\":" + js(t.cols[k].type) + ",\"pk\":" + (t.cols[k].pk ? "true" : "false") + "}";
        o += "]}";
    }
    o += "],\"fks\":[";
    for (size_t i = 0; i < st.schema.fks.size(); i++) {
        auto& f = st.schema.fks[i];
        o += (i ? "," : "") + js(f.fromT + "." + f.fromC + " -> " + f.toT + "." + f.toC);
    }
    return o + "]}";
}

// ---------------- the pipeline ----------------
std::string Engine::query(const std::string& text, const std::string& mode) {
    std::lock_guard<std::mutex> lk(mu);
    try { return queryImpl(text, mode); }
    catch (const std::exception& e) { return jerr(std::string("Could not process that query: ") + e.what()); }
}

std::string Engine::queryImpl(const std::string& text, const std::string& mode) {
    Store& st = store(mode);
    if (!st.loaded) return jerr("Paste or upload your table first (My data panel), then run a query.");
    if (text.find_first_not_of(" \t\r\n") == std::string::npos) return jerr("Type a question first.");

    std::vector<Stage> stages;
    auto finish = [&](const std::string& extra) { return "{" + extra + "\"original\":" + js(text) + ",\"stages\":" + stagesJson(stages); };

    // 1 tokenization
    auto tokens = tx::tokenize(text);
    Stage s1{"Tokenization", "Split the sentence into words, numbers and symbols."};
    s1.hasTokens = true; s1.tokens = tokens; stages.push_back(s1);
    // 2 normalization
    auto norm = tx::normalize(tokens);
    Stage s2{"Normalization", "Lowercase everything, turn number words into digits, clean operators."};
    s2.hasTokens = true; s2.tokens = norm; stages.push_back(s2);
    // 3 synonym mapping
    std::vector<std::string> changes;
    auto syn = tx::mapSynonyms(norm, changes);
    Stage s3{"Synonym mapping", "Different words with the same meaning become one (greater than -> >, pay -> salary)."};
    s3.hasTokens = true; s3.tokens = syn;
    for (auto& c : changes) s3.lines.push_back({"map", c});
    stages.push_back(s3);
    // 4 stopword removal
    std::vector<std::string> removed;
    auto kept = tx::removeStopwords(syn, removed);
    Stage s4{"Stopword removal", "Drop filler words that do not change the query."};
    s4.hasTokens = true; s4.tokens = kept;
    if (!removed.empty()) { std::string r; for (size_t i = 0; i < removed.size(); i++) r += (i ? ", " : "") + removed[i]; s4.lines.push_back({"removed", r}); }
    stages.push_back(s4);
    // 5 generalization
    auto stems = tx::stemAll(kept);
    Stage s5{"Generalization", "Reduce words to a base form so variants match (students -> student)."};
    s5.hasTokens = true; s5.tokens = stems; stages.push_back(s5);
    if (stems.empty() && st.schema.tables.size() != 1) return jerr("Nothing meaningful left after cleaning the sentence. Try a fuller question.");

    // 6 intent
    Intent in = recognizeIntent(stems, st.schema);
    Stage s6{"Intent recognition", "Decide what the user wants: list rows, count, average, sum, max or min."};
    s6.lines.push_back({"intent", in.type});
    s6.lines.push_back({"trigger", in.idx >= 0 ? "word '" + in.trigger + "'" : "no aggregate word, so plain SELECT"});
    stages.push_back(s6);

    // 7 entities
    EntityContext ec{st.schema, st.values, st.schema.tables.size() == 1};
    Plan plan = extractEntities(stems, in, ec);
    Stage s7{"Entity extraction", "Find the table, columns, conditions and operators in the sentence."};
    if (plan.error.empty()) {
        bool q = plan.tablesUsed.size() > 1;
        std::string t = plan.primary;
        if (q) { t += " (joined with:"; for (size_t i = 1; i < plan.tablesUsed.size(); i++) t += " " + plan.tablesUsed[i]; t += ")"; }
        s7.lines.push_back({"table", t});
        if (!plan.projection.empty()) { std::string c; for (size_t i = 0; i < plan.projection.size(); i++) c += (i ? ", " : "") + refStr(plan.projection[i], q); s7.lines.push_back({"column", c}); }
        if (plan.aggCol.valid()) s7.lines.push_back({"column", plan.intent + " of " + refStr(plan.aggCol, q)});
        for (auto& g : plan.groupBy) s7.lines.push_back({"group", "group by " + refStr(g, q)});
        for (auto& c : plan.conds) {
            std::string v;
            for (size_t i = 0; i < c.vals.size(); i++) v += (i ? ", " : "") + c.vals[i];
            s7.lines.push_back({"condition", refStr({c.table, c.col}, q) + " " + c.op + " " + v + (c.conn == "OR" ? "   (linked with OR)" : "")});
        }
        if (plan.orderCol.valid()) s7.lines.push_back({"order", refStr(plan.orderCol, q) + (plan.desc ? " descending" : " ascending")});
        if (plan.limit > 0) s7.lines.push_back({"limit", std::to_string(plan.limit) + " rows"});
        for (auto& n : plan.notes) s7.lines.push_back({"assumption", n});
        if (s7.lines.size() == 1 && plan.intent == "SELECT") s7.lines.push_back({"column", "all columns (*)"});
    } else s7.lines.push_back({"error", plan.error});
    stages.push_back(s7);
    if (!plan.error.empty()) return finish("\"ok\":false,\"error\":" + js(plan.error) + ",") + "}";

    // improve stage 6 now that the whole plan is known
    std::string mods;
    if (!plan.conds.empty()) mods += "filter";
    if (!plan.groupBy.empty()) mods += std::string(mods.empty() ? "" : " + ") + "grouping";
    if (plan.orderCol.valid()) mods += std::string(mods.empty() ? "" : " + ") + "ranking";
    if (plan.tablesUsed.size() > 1) mods += std::string(mods.empty() ? "" : " + ") + "join";
    if (!mods.empty()) stages[5].lines.push_back({"modifiers", mods});

    // 8 SQL generation
    std::string sql = generateSql(plan, st.schema);
    Stage s8{"SQL generation", "Assemble the SELECT statement from the extracted parts."};
    s8.lines.push_back({"sql", sql});
    stages.push_back(s8);

    // 9 validation
    auto checks = validatePlan(plan, sql, st.schema, st.db);
    Stage s9{"Query validation", "Check tables, columns, operators, types and safety before running."};
    s9.checks = checks;
    stages.push_back(s9);
    if (!allPassed(checks)) {
        std::string why;
        for (auto& c : checks) if (!c.ok) { why = c.name + (c.detail.empty() ? "" : " (" + c.detail + ")"); break; }
        return finish("\"ok\":false,\"sql\":" + js(sql) + ",\"error\":" + js("Validation failed: " + why) + ",") + "}";
    }

    // 10 execution
    QueryResult res = st.db.query(sql);
    Stage s10{"Execution", "Run the validated SQL on the database."};
    if (!res.error.empty()) {
        s10.lines.push_back({"error", res.error});
        stages.push_back(s10);
        return finish("\"ok\":false,\"sql\":" + js(sql) + ",\"error\":" + js(res.error) + ",") + "}";
    }
    char ms[32]; snprintf(ms, sizeof ms, "%.2f", res.ms);
    s10.lines.push_back({"result", std::to_string(res.rows.size()) + " rows in " + ms + " ms"});
    stages.push_back(s10);

    // alternative interpretations (ambiguous ranking column)
    std::string alts = "[";
    bool firstAlt = true;
    for (auto& a : plan.altOrder) {
        Plan q = plan;
        q.orderCol = a;
        std::string asql = generateSql(q, st.schema), e;
        if (!st.db.canPrepare(asql, e)) continue;
        alts += std::string(firstAlt ? "" : ",") + "{\"label\":" + js("Rank by " + a.col + " instead") + ",\"sql\":" + js(asql) + "}";
        firstAlt = false;
    }
    alts += "]";
    return finish("\"ok\":true,\"sql\":" + js(sql) + ",\"alts\":" + alts + ",\"notes\":" + jarr(plan.notes) + ",\"result\":" + resultJson(res) + ",") + "}";
}

std::string Engine::runSql(const std::string& sql, const std::string& mode) {
    std::lock_guard<std::mutex> lk(mu);
    Store& st = store(mode);
    if (!st.loaded) return jerr("No data loaded.");
    auto checks = validateSqlText(sql, st.db);
    for (auto& c : checks) if (!c.ok) return jerr(c.name + (c.detail.empty() ? "" : ": " + c.detail));
    QueryResult r = st.db.query(sql);
    if (!r.error.empty()) return jerr(r.error);
    return "{\"ok\":true,\"sql\":" + js(sql) + ",\"result\":" + resultJson(r) + "}";
}

// ---------------- "My data": paste / CSV upload ----------------
static std::vector<std::vector<std::string>> parseDelimited(const std::string& text, char delim) {
    std::vector<std::vector<std::string>> rows;
    std::vector<std::string> row;
    std::string cell;
    bool inQ = false, any = false;
    for (size_t i = 0; i < text.size(); i++) {
        char c = text[i];
        if (inQ) {
            if (c == '"') { if (i + 1 < text.size() && text[i + 1] == '"') { cell += '"'; i++; } else inQ = false; }
            else cell += c;
        } else if (c == '"' && cell.empty()) { inQ = true; any = true; }
        else if (c == delim) { row.push_back(cell); cell.clear(); any = true; }
        else if (c == '\n' || c == '\r') {
            if (c == '\r' && i + 1 < text.size() && text[i + 1] == '\n') i++;
            if (any || !cell.empty()) { row.push_back(cell); rows.push_back(row); }
            row.clear(); cell.clear(); any = false;
        } else { cell += c; any = true; }
    }
    if (any || !cell.empty()) { row.push_back(cell); rows.push_back(row); }
    return rows;
}

static std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

static bool isInt(const std::string& v) {
    size_t i = (v[0] == '-' || v[0] == '+') ? 1 : 0;
    if (i >= v.size() || v.size() - i > 17) return false;
    for (; i < v.size(); i++) if (!isdigit((unsigned char)v[i])) return false;
    return true;
}
static bool isReal(const std::string& v) {
    try { size_t p = 0; std::stod(v, &p); return p == v.size(); } catch (...) { return false; }
}

std::string Engine::loadData(const std::string& raw) {
    std::lock_guard<std::mutex> lk(mu);
    std::string text = raw;
    if (text.size() >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) text = text.substr(3);
    if (trim(text).empty()) return jerr("Paste your table first (copy from Excel or a CSV file, header row included).");
    std::string firstLine = text.substr(0, text.find('\n'));
    char delim = ',';
    size_t tabs = std::count(firstLine.begin(), firstLine.end(), '\t'), commas = std::count(firstLine.begin(), firstLine.end(), ','),
           semis = std::count(firstLine.begin(), firstLine.end(), ';'), pipes = std::count(firstLine.begin(), firstLine.end(), '|');
    if (tabs > 0) delim = '\t';
    else if (commas >= semis && commas >= pipes) delim = ',';
    else if (semis >= pipes) delim = ';';
    else delim = '|';

    auto rows = parseDelimited(text, delim);
    if (rows.size() < 2) return jerr("Need a header row and at least one data row.");
    std::vector<std::string> header = rows[0];
    rows.erase(rows.begin());
    if (header.size() < 1 || header.size() > 60) return jerr("Table must have between 1 and 60 columns.");
    if (rows.size() > 50000) rows.resize(50000);

    std::vector<std::string> names;
    for (size_t i = 0; i < header.size(); i++) {
        std::string n, h = trim(header[i]);
        for (char c : h) n += isalnum((unsigned char)c) ? c : '_';
        while (!n.empty() && n.back() == '_') n.pop_back();
        size_t a = n.find_first_not_of('_');
        n = a == std::string::npos ? "" : n.substr(a);
        if (n.empty()) n = "col" + std::to_string(i + 1);
        if (isdigit((unsigned char)n[0])) n = "c_" + n;
        std::string base = n;
        for (int k = 2; std::find(names.begin(), names.end(), n) != names.end(); k++) n = base + "_" + std::to_string(k);
        names.push_back(n);
    }
    std::vector<std::string> types(names.size(), "INTEGER");
    for (auto& r : rows) {
        r.resize(names.size());
        for (size_t i = 0; i < names.size(); i++) {
            r[i] = trim(r[i]);
            if (r[i].empty()) continue;
            if (types[i] == "INTEGER" && !isInt(r[i])) types[i] = "REAL";
            if (types[i] == "REAL" && !isReal(r[i])) types[i] = "TEXT";
        }
    }
    std::string err;
    user.loaded = false;
    if (!user.db.open()) return jerr("Could not create the in-memory database.");
    if (!user.db.createTable("user_data", names, types, rows, err)) return jerr("Could not load the table: " + err);
    user.db.lockReadOnly();
    user.schema = user.db.schema();
    user.values = buildValueIndex(user.db, user.schema);
    user.loaded = true;
    return "{\"ok\":true,\"rows\":" + std::to_string(rows.size()) + ",\"columns\":" + jarr(names) + ",\"types\":" + jarr(types) + "}";
}
