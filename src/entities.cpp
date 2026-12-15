#include "entities.hpp"
#include <queue>
#include <set>
#include "text_utils.hpp"

namespace {

const std::set<std::string> kKeywords = {
    "count", "sum", "total", "average", "maximum", "minimum", "top", "bottom", "highest", "lowest", "each", "per", "wise",
    "by", "between", "and", "or", "not", "first", "order", "sort", "asc", "desc", "distinct", "named", "called",
    "containing", "contain", "starting", "start", "ending", "end", "begin", "beginning"};

struct Ctx {
    const std::vector<std::string>& t;
    const EntityContext& ec;
    std::vector<bool> used;
    Plan plan;
    Ctx(const std::vector<std::string>& tk, const EntityContext& e) : t(tk), ec(e), used(tk.size(), false) {}
    bool isKey(size_t i) const { return kKeywords.count(t[i]) > 0; }
    bool avail(size_t i) const { return i < t.size() && !used[i]; }
};

std::vector<std::string> colParts(const std::string& name) {
    std::vector<std::string> p;
    for (auto& w : tx::splitWords(name)) p.push_back(tx::stem(w));
    return p;
}

// Score how well a query word matches a column (0 = no match).
double colScore(const std::string& w, const Column& c) {
    if (tx::isNumber(w) || tx::isOp(w) || tx::isLiteral(w) || w == "id") return 0;
    if (c.idLike()) return 0;                       // id columns are matched only through the word "id"
    auto parts = colParts(c.name);
    if (parts.empty()) return 0;
    auto syn = tx::expand(w);
    const std::string& head = parts.back();         // head noun: "name" in dept_name, "mark" in total_marks
    if (w == head) return parts.size() == 1 ? 3 : 2.5;
    if (parts.size() == 1 && syn.count(head)) return 2;
    if (parts.size() > 1 && syn.count(head)) return 1.8;
    if (w.size() >= 5 && head.size() >= 4 && tx::editDistance(w, head) <= (w.size() >= 9 ? 2 : 1)) return 1.5;
    return 0;
}

// Does the word name a table? (student -> students)
int tableOf(const std::string& w, const Schema& s) {
    if (tx::isNumber(w) || tx::isOp(w) || tx::isLiteral(w) || w.size() < 3) return -1;
    auto syn = tx::expand(w);
    for (size_t i = 0; i < s.tables.size(); i++) {
        std::string ts = tx::stem(s.tables[i].name);
        if (w == ts || syn.count(ts)) return (int)i;
        if (w.size() >= 6 && ts.size() >= 6 && tx::editDistance(w, ts) <= 1) return (int)i;
    }
    return -1;
}

// Tables ordered by FK distance from the primary table (primary first).
std::vector<std::string> tablesByDistance(const Schema& s, const std::string& primary) {
    std::vector<std::string> order{primary};
    std::set<std::string> seen{primary};
    for (size_t i = 0; i < order.size(); i++)
        for (auto& f : s.fks) {
            if (f.fromT == order[i] && !seen.count(f.toT)) { seen.insert(f.toT); order.push_back(f.toT); }
            if (f.toT == order[i] && !seen.count(f.fromT)) { seen.insert(f.fromT); order.push_back(f.fromT); }
        }
    for (auto& t : s.tables) if (!seen.count(t.name)) order.push_back(t.name);
    return order;
}

// Resolve a word to a column, preferring the primary table, then tables close to it.
ColRef resolveColumn(const std::string& w, const Plan& p, const Schema& s, bool numericOnly = false, bool textOnly = false) {
    ColRef best;
    double bestScore = 0;
    int rank = 0;
    for (auto& tn : tablesByDistance(s, p.primary)) {
        const Table* tb = s.table(tn);
        for (auto& c : tb->cols) {
            if (numericOnly && !c.numeric()) continue;
            if (textOnly && c.numeric()) continue;
            double sc = colScore(w, c) - 0.05 * rank;
            if (sc > bestScore) { bestScore = sc; best = {tn, c.name}; }
        }
        rank++;
    }
    return bestScore >= 1.4 ? best : ColRef{};
}

// Descriptive column of a table (used for "by department" and "named X").
ColRef labelColumn(const Table& t) {
    for (auto& c : t.cols) if (!c.idLike() && !c.numeric() && colParts(c.name).back() == "name") return {t.name, c.name};
    for (auto& c : t.cols) if (!c.idLike() && !c.numeric()) return {t.name, c.name};
    return {t.name, t.cols.empty() ? "" : t.cols[0].name};
}

bool sameRef(const ColRef& a, const ColRef& b) { return a == b; }


// Heuristic ranking columns for "top N" when the user does not say "by <column>".
std::vector<ColRef> rankingCandidates(const Plan& p, const Schema& s) {
    static const char* pref[] = {"mark", "score", "cgpa", "gpa", "percentage", "salary", "point", "rating", "price", "amount", "revenue", "sale", "profit"};
    std::vector<ColRef> out;
    const Table* tb = s.table(p.primary);
    for (const char* pf : pref)
        for (auto& c : tb->cols)
            if (c.numeric() && !c.idLike() && colParts(c.name).back() == pf) {
                ColRef r{tb->name, c.name};
                if (std::find(out.begin(), out.end(), r) == out.end()) out.push_back(r);
            }
    if (out.empty())
        for (auto& c : tb->cols) if (c.numeric() && !c.idLike()) { out.push_back({tb->name, c.name}); break; }
    return out;
}

}  // namespace

// ---------------------------------------------------------------------------
std::vector<JoinStep> joinPath(const Schema& s, const std::string& primary, const std::vector<std::string>& needed) {
    std::vector<JoinStep> steps;
    std::set<std::string> joined{primary};
    for (auto& target : needed) {
        if (joined.count(target)) continue;
        // BFS from the already-joined set to target
        std::map<std::string, std::pair<std::string, FK>> prev;
        std::queue<std::string> q;
        for (auto& j : joined) q.push(j);
        std::set<std::string> seen = joined;
        bool found = false;
        while (!q.empty() && !found) {
            std::string cur = q.front(); q.pop();
            for (auto& f : s.fks) {
                std::string nxt;
                if (f.fromT == cur) nxt = f.toT; else if (f.toT == cur) nxt = f.fromT; else continue;
                if (seen.count(nxt)) continue;
                seen.insert(nxt);
                prev[nxt] = {cur, f};
                if (nxt == target) { found = true; break; }
                q.push(nxt);
            }
        }
        if (!found) continue;
        std::vector<JoinStep> chain;
        for (std::string c = target; !joined.count(c); c = prev[c].first) chain.push_back({c, prev[c].second});
        std::reverse(chain.begin(), chain.end());
        for (auto& st : chain) { steps.push_back(st); joined.insert(st.table); }
    }
    return steps;
}

// ---------------------------------------------------------------------------
Plan extractEntities(const std::vector<std::string>& tokens, const Intent& intent, const EntityContext& ec) {
    Ctx x(tokens, ec);
    Plan& p = x.plan;
    const Schema& s = ec.schema;
    const auto& t = x.t;
    const size_t n = t.size();
    p.intent = intent.type;
    if (s.tables.empty()) { p.error = "No table is loaded yet."; return p; }

    // --- value lookup: which words are values stored in the database? (pune, computer, ...)
    struct VHit { size_t start, len; std::vector<ValueHit> hits; };
    std::vector<VHit> vhits;
    for (size_t i = 0; i < n; i++) {
        if (tx::isNumber(t[i]) || tx::isOp(t[i]) || x.isKey(i) || (tableOf(t[i], s) >= 0 && ec.values.find(t[i]) == ec.values.end())) continue;
        for (size_t len = 3; len >= 1; len--) {
            if (i + len > n) continue;
            std::string key;
            bool ok = true;
            for (size_t k = 0; k < len && ok; k++) {
                if (tx::isNumber(t[i + k]) || tx::isOp(t[i + k]) || x.isKey(i + k)) ok = false;
                key += (k ? " " : "") + (tx::isLiteral(t[i + k]) ? tx::stem(tx::lower(t[i + k].substr(1, t[i + k].size() - 2))) : t[i + k]);
            }
            if (!ok) continue;
            auto it = ec.values.find(key);
            if (it != ec.values.end()) { vhits.push_back({i, len, it->second}); i += len - 1; break; }
        }
    }
    std::set<size_t> valueTok;
    for (auto& v : vhits) for (size_t k = 0; k < v.len; k++) valueTok.insert(v.start + k);

    // --- primary table
    if (ec.singleTable) p.primary = s.tables[0].name;
    else {
        std::vector<int> mention(n, -1);
        for (size_t i = 0; i < n; i++) if (!valueTok.count(i)) mention[i] = tableOf(t[i], s);
        auto secondary = [&](size_t i) {
            if (i > 0 && (t[i - 1] == "by" || t[i - 1] == "per" || t[i - 1] == "each")) return true;
            if (i + 1 < n && t[i + 1] == "wise") return true;
            if (i > 0 && valueTok.count(i - 1)) return true;
            return false;
        };
        for (size_t i = 0; i < n && p.primary.empty(); i++)
            if (mention[i] >= 0 && !secondary(i)) p.primary = s.tables[mention[i]].name;
        if (p.primary.empty()) {   // fall back to the table that owns the columns mentioned
            std::map<std::string, int> score;
            for (size_t i = 0; i < n; i++) {
                if (x.isKey(i) || tx::isNumber(t[i]) || tx::isOp(t[i])) continue;
                for (auto& tb : s.tables) for (auto& c : tb.cols) if (colScore(t[i], c) >= 1.8) score[tb.name]++;
            }
            int best = 0;
            for (auto& tb : s.tables) if (score[tb.name] > best) { best = score[tb.name]; p.primary = tb.name; }
        }
        if (p.primary.empty()) {
            for (size_t i = 0; i < n && p.primary.empty(); i++) if (mention[i] >= 0) p.primary = s.tables[mention[i]].name;
        }
        if (p.primary.empty()) { p.error = "Could not tell which table you mean. Mention a table name such as students or employees."; return p; }
    }
    const Table* prim = s.table(p.primary);

    // --- helper: nearest column word near a position (before or after)
    auto findColumn = [&](int from, int dir, int maxSteps, bool numericOnly, bool textOnly = false) -> int {
        for (int k = 0, i = from; k < maxSteps && i >= 0 && i < (int)n; k++, i += dir) {
            if (!x.avail(i) || x.isKey(i) || tx::isOp(t[i]) || tx::isNumber(t[i]) || valueTok.count(i)) continue;
            if (resolveColumn(t[i], p, s, numericOnly, textOnly).valid()) return i;
        }
        return -1;
    };
    auto useColumn = [&](int i, bool numericOnly, bool textOnly = false) {
        ColRef r = resolveColumn(t[i], p, s, numericOnly, textOnly);
        x.used[i] = true;
        return r;
    };

    // --- 1. ranking words: top / highest / bottom / lowest / first
    int rankIdx = -1;
    for (size_t i = 0; i < n; i++)
        if (t[i] == "top" || t[i] == "highest" || t[i] == "bottom" || t[i] == "lowest") { rankIdx = (int)i; break; }
    for (size_t i = 0; i < n; i++) if (t[i] == "first" && i + 1 < n && tx::isNumber(t[i + 1])) { p.limit = std::stoi(t[i + 1]); x.used[i] = x.used[i + 1] = true; }
    if (rankIdx >= 0) {
        const std::string& w = t[rankIdx];
        p.desc = (w == "top" || w == "highest");
        x.used[rankIdx] = true;
        if (rankIdx + 1 < (int)n && tx::isNumber(t[rankIdx + 1])) { p.limit = std::stoi(t[rankIdx + 1]); x.used[rankIdx + 1] = true; }
        else if (rankIdx > 0 && tx::isNumber(t[rankIdx - 1])) { p.limit = std::stoi(t[rankIdx - 1]); x.used[rankIdx - 1] = true; }
        else { p.limit = (w == "top" || w == "bottom") ? 5 : 1; p.notes.push_back("No number given, so LIMIT " + std::to_string(p.limit) + " is assumed"); }
    }

    // --- 2. conditions with operators:  <column> > 80   |   > 80 <column>
    auto addNum = [&](ColRef c, const std::string& op, std::vector<std::string> vals, int pos) {
        Cond cd; cd.table = c.table; cd.col = c.col; cd.op = op; cd.vals = vals; cd.text = false; cd.pos = pos;
        p.conds.push_back(cd);
    };
    for (size_t i = 0; i < n; i++) {
        if (!x.avail(i)) continue;
        if (tx::isOp(t[i]) && i + 1 < n && tx::isNumber(t[i + 1]) && x.avail(i + 1)) {
            int ci = findColumn((int)i - 1, -1, 3, true);
            bool after = false;
            if (ci < 0) { ci = findColumn((int)i + 2, +1, 2, true); after = ci >= 0; }
            ColRef c;
            if (ci >= 0) c = useColumn(ci, true);
            else {
                auto cand = rankingCandidates(p, s);
                if (cand.empty()) { p.error = "Which column should '" + t[i] + " " + t[i + 1] + "' apply to?"; return p; }
                c = cand[0];
                p.notes.push_back("No column named for '" + t[i] + " " + t[i + 1] + "', so " + c.col + " is assumed");
            }
            (void)after;
            addNum(c, t[i], {t[i + 1]}, (int)i);
            x.used[i] = x.used[i + 1] = true;
        } else if (t[i] == "between" && i + 3 < n && tx::isNumber(t[i + 1]) && t[i + 2] == "and" && tx::isNumber(t[i + 3])) {
            int ci = findColumn((int)i - 1, -1, 3, true);
            if (ci < 0) ci = findColumn((int)i + 4, +1, 2, true);
            ColRef c;
            if (ci >= 0) c = useColumn(ci, true);
            else {
                auto cand = rankingCandidates(p, s);
                if (cand.empty()) { p.error = "Which column should 'between " + t[i + 1] + " and " + t[i + 3] + "' apply to?"; return p; }
                c = cand[0];
                p.notes.push_back("No column named for the range, so " + c.col + " is assumed");
            }
            addNum(c, "BETWEEN", {t[i + 1], t[i + 3]}, (int)i);
            for (size_t k = 0; k < 4; k++) x.used[i + k] = true;
        }
    }
    // "age 20" (column followed by a bare number) means equality
    for (size_t i = 1; i < n; i++) {
        if (!x.avail(i) || !tx::isNumber(t[i]) || !x.avail(i - 1)) continue;
        if (valueTok.count(i - 1) || x.isKey(i - 1)) continue;
        if (resolveColumn(t[i - 1], p, s, true).valid()) {
            ColRef c = useColumn((int)i - 1, true);
            addNum(c, "=", {t[i]}, (int)i);
            x.used[i] = true;
        }
    }
    // "10 students" -> LIMIT 10
    for (size_t i = 0; i + 1 < n; i++)
        if (x.avail(i) && tx::isNumber(t[i]) && x.avail(i + 1) && tableOf(t[i + 1], s) >= 0 && p.limit < 0) {
            p.limit = std::stoi(t[i]); x.used[i] = true;
        }

    // --- 3. text conditions from database values (city = Pune)
    for (auto& v : vhits) {
        bool free = true;
        for (size_t k = 0; k < v.len; k++) if (!x.avail(v.start + k)) free = false;
        if (!free) continue;
        // choose the hit living in the table closest to the primary table
        ValueHit pick = v.hits[0];
        int bestRank = 999;
        auto order = tablesByDistance(s, p.primary);
        for (auto& h : v.hits)
            for (size_t r = 0; r < order.size(); r++) if (order[r] == h.table && (int)r < bestRank) { bestRank = (int)r; pick = h; }
        bool neg = false;
        size_t from = v.start;
        if (from > 0 && x.avail(from - 1) && (t[from - 1] == "!=" || t[from - 1] == "not")) { neg = true; x.used[from - 1] = true; from--; }
        else if (from > 0 && x.avail(from - 1) && t[from - 1] == "=") { x.used[from - 1] = true; }
        for (size_t k = 0; k < v.len; k++) x.used[v.start + k] = true;
        Cond cd; cd.table = pick.table; cd.col = pick.column; cd.op = neg ? "!=" : "="; cd.vals = {pick.value}; cd.text = true; cd.pos = (int)v.start;
        p.conds.push_back(cd);
        // swallow the words that merely describe the value: "city", "department"
        ColRef cr{pick.table, pick.column};
        size_t after = v.start + v.len;
        for (int cand : {(int)v.start - 1, (int)after}) {
            if (cand < 0 || cand >= (int)n || !x.avail(cand) || x.isKey(cand)) continue;
            int tb = tableOf(t[cand], s);
            if ((tb >= 0 && s.tables[tb].name == pick.table) || sameRef(resolveColumn(t[cand], p, s, false, true), cr)) x.used[cand] = true;
        }
    }
    // --- 4. "named X", "containing X", "starting with X"
    for (size_t i = 0; i + 1 < n; i++) {
        if (!x.avail(i)) continue;
        std::string w = t[i];
        std::string pattern;
        if (w == "named" || w == "called") pattern = "%v%";
        else if (w == "containing" || w == "contain") pattern = "%v%";
        else if (w == "starting" || w == "start" || w == "beginning" || w == "begin") pattern = "v%";
        else if (w == "ending" || w == "end") pattern = "%v";
        else continue;
        size_t j = i + 1;
        if (j < n && (t[j] == "with")) j++;
        if (j >= n || !x.avail(j) || tx::isOp(t[j])) continue;
        std::string val = tx::isLiteral(t[j]) ? t[j].substr(1, t[j].size() - 2) : t[j];
        ColRef c;
        int ci = findColumn((int)i - 1, -1, 1, false, true);
        if (ci >= 0) c = useColumn(ci, false, true); else c = labelColumn(*prim);
        std::string pat = pattern;
        pat.replace(pat.find('v'), 1, val);
        Cond cd; cd.table = c.table; cd.col = c.col; cd.op = "LIKE"; cd.vals = {pat}; cd.text = true; cd.pos = (int)i;
        p.conds.push_back(cd);
        x.used[i] = x.used[j] = true;
    }

    // --- 5. aggregate target column
    if (p.intent != "SELECT") {
        if (p.intent == "COUNT") {
            bool dist = false;
            for (size_t i = 0; i < n; i++) if (t[i] == "distinct" && x.avail(i)) {
                int ci = findColumn((int)i + 1, +1, 2, false);
                if (ci >= 0) { p.aggCol = useColumn(ci, false); dist = true; p.distinct = true; x.used[i] = true; }
            }
            (void)dist;
        } else {
            int ci = findColumn(intent.idx + 1, +1, 3, true);
            if (ci < 0) ci = findColumn(intent.idx - 1, -1, 3, true);
            if (ci >= 0) p.aggCol = useColumn(ci, true);
            else {
                auto cand = rankingCandidates(p, s);
                if (cand.empty()) { p.error = "Which numeric column should the " + p.intent + " use?"; return p; }
                p.aggCol = cand[0];
                p.notes.push_back("No column named for " + p.intent + ", so " + p.aggCol.col + " is assumed");
            }
        }
        if (intent.idx >= 0) x.used[intent.idx] = true;
    }

    // --- 6. grouping:  per department / by city / each city / department wise
    bool aggregate = p.intent != "SELECT";
    for (size_t i = 0; i < n; i++) {
        if (!x.avail(i)) continue;
        bool marker = t[i] == "per" || t[i] == "each" || (t[i] == "by" && aggregate) ;
        bool wise = t[i] == "wise" && i > 0;
        if (!marker && !wise) continue;
        int target = wise ? (int)i - 1 : (int)i + 1;
        if (target < 0 || target >= (int)n || x.isKey(target)) continue;
        ColRef g;
        int tb = tableOf(t[target], s);
        if (tb >= 0 && !ec.singleTable) g = labelColumn(s.tables[tb]);
        else g = resolveColumn(t[target], p, s, false);
        if (!g.valid()) continue;
        p.groupBy.push_back(g);
        x.used[i] = x.used[target] = true;
    }
    if (!p.groupBy.empty() && p.intent == "SELECT") { p.intent = "COUNT"; p.notes.push_back("Grouping without an aggregate, so COUNT is assumed"); aggregate = true; }

    // --- 7. ordering: "sort by X", "order by X", "top 10 by X", "highest X"
    bool ascW = false, descW = false;
    for (size_t i = 0; i < n; i++) { if (t[i] == "asc") ascW = true; if (t[i] == "desc") descW = true; }
    bool sortCue = false;
    for (size_t i = 0; i < n; i++) if (t[i] == "sort" || t[i] == "order") sortCue = true;
    if (!aggregate && (rankIdx >= 0 || sortCue)) {
        ColRef oc;
        for (size_t i = 0; i < n && !oc.valid(); i++) {
            if (t[i] == "by" && x.avail(i)) {
                int ci = findColumn((int)i + 1, +1, 2, false);
                if (ci >= 0) { oc = useColumn(ci, false); x.used[i] = true; }
            }
        }
        if (!oc.valid() && rankIdx >= 0) {
            int ci = findColumn(rankIdx + 1, +1, 3, true);
            if (ci < 0) ci = findColumn(rankIdx - 1, -1, 2, true);
            if (ci >= 0) oc = useColumn(ci, true);
        }
        if (!oc.valid()) {
            auto cand = rankingCandidates(p, s);
            if (cand.empty()) { p.error = "Which column should the results be ranked by? Say 'by <column>'."; return p; }
            oc = cand[0];
            p.notes.push_back("No ranking column named, so " + oc.col + " is assumed");
            for (size_t k = 1; k < cand.size(); k++) p.altOrder.push_back(cand[k]);
        }
        p.orderCol = oc;
        if (rankIdx < 0) p.desc = descW && !ascW;
        else if (ascW) p.desc = false;
        else if (descW) p.desc = true;
        for (size_t i = 0; i < n; i++) if (t[i] == "sort" || t[i] == "order" || t[i] == "asc" || t[i] == "desc") x.used[i] = true;
    }

    // --- 8. projection: remaining column words (name, age of students)
    if (!aggregate) {
        for (size_t i = 0; i < n; i++) {
            if (!x.avail(i) || x.isKey(i) || tx::isOp(t[i]) || tx::isNumber(t[i]) || valueTok.count(i)) continue;
            if (t[i] == "id") {      // "student id", "id"
                ColRef r;
                if (i > 0 && x.avail(i - 1)) {
                    int tb = tableOf(t[i - 1], s);
                    if (tb >= 0 && !ec.singleTable) { for (auto& c : s.tables[tb].cols) if (c.pk) r = {s.tables[tb].name, c.name}; x.used[i - 1] = true; }
                }
                if (!r.valid()) for (auto& c : prim->cols) if (c.pk) r = {prim->name, c.name};
                if (r.valid()) { p.projection.push_back(r); x.used[i] = true; }
                continue;
            }
            // "department name": a table word followed by one of its columns
            int tb = tableOf(t[i], s);
            if (tb >= 0 && !ec.singleTable && i + 1 < n && x.avail(i + 1)) {
                const Table& T = s.tables[tb];
                for (auto& c : T.cols) if (colScore(t[i + 1], c) >= 1.8) {
                    p.projection.push_back({T.name, c.name}); x.used[i] = x.used[i + 1] = true; break;
                }
                if (x.used[i]) continue;
            }
            ColRef r = resolveColumn(t[i], p, s, false);
            if (r.valid()) {
                // a lone first word of a multi-word column ("student" in student_name) is not a projection request
                if (std::find(p.projection.begin(), p.projection.end(), r) == p.projection.end()) p.projection.push_back(r);
                x.used[i] = true;
            }
        }
    } else if (!p.groupBy.empty()) {
        // already captured
    }
    // distinct projection
    for (size_t i = 0; i < n; i++) if (t[i] == "distinct" && !aggregate) p.distinct = true;

    // --- 9. merge same-column equalities into IN (...), mark OR connectors
    std::vector<Cond> merged;
    for (auto& c : p.conds) {
        bool done = false;
        if (c.op == "=" || c.op == "!=") {
            for (auto& m : merged)
                if (m.table == c.table && m.col == c.col && m.text && ((c.op == "=" && (m.op == "=" || m.op == "IN")) || (c.op == "!=" && (m.op == "!=" || m.op == "NOT IN")))) {
                    m.vals.push_back(c.vals[0]); m.op = c.op == "=" ? "IN" : "NOT IN"; done = true; break;
                }
        }
        if (!done) merged.push_back(c);
    }
    std::stable_sort(merged.begin(), merged.end(), [](const Cond& a, const Cond& b) { return a.pos < b.pos; });
    for (size_t i = 1; i < merged.size(); i++)
        for (int k = merged[i - 1].pos + 1; k < merged[i].pos; k++)
            if (t[k] == "or") merged[i].conn = "OR";
    p.conds = merged;

    if (ec.singleTable && n > 0 && p.intent == "SELECT" && p.projection.empty() && p.conds.empty() && !p.orderCol.valid() && p.limit < 0 && !p.distinct)
        p.notes.push_back("No column or value from your table was recognised, so all rows are shown");

    // --- tables used (for JOINs)
    std::vector<std::string> used{p.primary};
    auto addT = [&](const std::string& tn) { if (!tn.empty() && std::find(used.begin(), used.end(), tn) == used.end()) used.push_back(tn); };
    for (auto& c : p.conds) addT(c.table);
    for (auto& c : p.projection) addT(c.table);
    for (auto& c : p.groupBy) addT(c.table);
    addT(p.aggCol.table); addT(p.orderCol.table);
    p.tablesUsed = used;
    return p;
}
