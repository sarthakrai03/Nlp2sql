#include "text_utils.hpp"
#include <algorithm>
#include <cctype>
#include <map>

namespace tx {

std::string lower(std::string s) {
    for (auto& c : s) c = (char)tolower((unsigned char)c);
    return s;
}

bool isNumber(const std::string& s) {
    if (s.empty()) return false;
    int dots = 0;
    for (char c : s) {
        if (c == '.') { if (++dots > 1) return false; }
        else if (!isdigit((unsigned char)c)) return false;
    }
    return isdigit((unsigned char)s[0]);
}

bool isOp(const std::string& s) {
    return s == ">" || s == "<" || s == ">=" || s == "<=" || s == "=" || s == "!=";
}

bool isLiteral(const std::string& s) { return s.size() >= 2 && s[0] == '\''; }

std::vector<std::string> splitWords(const std::string& s) {
    std::vector<std::string> out;
    std::string cur;
    for (unsigned char c : s) {
        if (isalnum(c)) cur += (char)tolower(c);
        else if (!cur.empty()) { out.push_back(cur); cur.clear(); }
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

// ---- 1. Tokenization -------------------------------------------------------
std::vector<std::string> tokenize(const std::string& s) {
    std::vector<std::string> out;
    size_t i = 0, n = s.size();
    while (i < n) {
        unsigned char c = (unsigned char)s[i];
        if (isspace(c)) { i++; continue; }
        if ((c == '\'' || c == '"') && (i == 0 || !isalnum((unsigned char)s[i - 1]))) {
            size_t j = s.find((char)c, i + 1);
            if (j != std::string::npos) { out.push_back("'" + s.substr(i + 1, j - i - 1) + "'"); i = j + 1; continue; }
        }
        if (isalnum(c)) {
            size_t j = i;
            while (j < n && (isalnum((unsigned char)s[j]) ||
                             (s[j] == '.' && j + 1 < n && isdigit((unsigned char)s[j + 1]) && isdigit((unsigned char)s[i]))))
                j++;
            out.push_back(s.substr(i, j - i));
            i = j;
            continue;
        }
        if (c == '>' || c == '<' || c == '=' || c == '!') {
            std::string op(1, (char)c);
            if (i + 1 < n && (s[i + 1] == '=' || (c == '<' && s[i + 1] == '>'))) { op += s[i + 1]; i++; }
            i++;
            out.push_back(op);
            continue;
        }
        i++;   // any other punctuation is dropped
    }
    return out;
}

// ---- 2. Normalization ------------------------------------------------------
std::vector<std::string> normalize(const std::vector<std::string>& t) {
    static const std::map<std::string, std::string> numWords = {
        {"one", "1"}, {"two", "2"}, {"three", "3"}, {"four", "4"}, {"five", "5"}, {"six", "6"}, {"seven", "7"},
        {"eight", "8"}, {"nine", "9"}, {"ten", "10"}, {"fifteen", "15"}, {"twenty", "20"}, {"fifty", "50"}, {"hundred", "100"}};
    std::vector<std::string> out;
    for (auto& w : t) {
        if (isLiteral(w)) { out.push_back(w); continue; }
        std::string l = lower(w);
        if (l == "==") l = "=";
        if (l == "<>") l = "!=";
        if (l == "!") continue;
        auto it = numWords.find(l);
        out.push_back(it != numWords.end() ? it->second : l);
    }
    return out;
}

// ---- 3. Synonym mapping ----------------------------------------------------
namespace {
struct Phrase { std::vector<std::string> from, to; };

std::vector<Phrase>& phrases() {
    static std::vector<Phrase> p;
    if (!p.empty()) return p;
    auto add = [&](std::vector<std::string> f, std::vector<std::string> t) {
        for (auto& x : f) x = stem(x);
        p.push_back({f, t});
    };
    add({"greater", "than", "or", "equal", "to"}, {">="});
    add({"less", "than", "or", "equal", "to"}, {"<="});
    add({"greater", "than"}, {">"});  add({"more", "than"}, {">"});  add({"higher", "than"}, {">"});
    add({"bigger", "than"}, {">"});   add({"larger", "than"}, {">"}); add({"exceeding"}, {">"});
    add({"above"}, {">"});            add({"over"}, {">"});
    add({"at", "least"}, {">="});     add({"minimum", "of"}, {">="});
    add({"less", "than"}, {"<"});     add({"lower", "than"}, {"<"});   add({"smaller", "than"}, {"<"});
    add({"fewer", "than"}, {"<"});    add({"below"}, {"<"});           add({"under"}, {"<"});
    add({"at", "most"}, {"<="});      add({"no", "more", "than"}, {"<="}); add({"up", "to"}, {"<="});
    add({"not", "equal", "to"}, {"!="}); add({"other", "than"}, {"!="}); add({"different", "from"}, {"!="});
    add({"except"}, {"!="});          add({"excluding"}, {"!="});
    add({"equal", "to"}, {"="});      add({"equals"}, {"="});           add({"exactly"}, {"="});
    add({"older", "than"}, {"age", ">"});   add({"younger", "than"}, {"age", "<"});
    add({"oldest"}, {"highest", "age"});    add({"youngest"}, {"lowest", "age"});
    add({"cheapest"}, {"lowest", "price"}); add({"costliest"}, {"highest", "price"});
    add({"highest", "paid"}, {"highest", "salary"}); add({"lowest", "paid"}, {"lowest", "salary"});
    add({"how", "many"}, {"count"});  add({"number", "of"}, {"count"}); add({"count", "of"}, {"count"});
    add({"order", "by"}, {"order", "by"});
    std::stable_sort(p.begin(), p.end(), [](const Phrase& a, const Phrase& b) { return a.from.size() > b.from.size(); });
    return p;
}

const std::map<std::string, std::string>& wordMap() {
    static std::map<std::string, std::string> m;
    if (!m.empty()) return m;
    const char* pairs[][2] = {
        {"staff", "employee"}, {"worker", "employee"}, {"personnel", "employee"}, {"pupil", "student"}, {"learner", "student"},
        {"pay", "salary"}, {"wage", "salary"}, {"income", "salary"}, {"earning", "salary"}, {"ctc", "salary"}, {"paid", "salary"},
        {"dept", "department"}, {"branch", "department"}, {"subject", "course"},
        {"avg", "average"}, {"mean", "average"}, {"max", "maximum"}, {"min", "minimum"},
        {"greatest", "highest"}, {"largest", "highest"}, {"biggest", "highest"}, {"most", "highest"},
        {"smallest", "lowest"}, {"least", "lowest"}, {"best", "top"}, {"worst", "bottom"},
        {"every", "each"}, {"unique", "distinct"}, {"ascending", "asc"}, {"descending", "desc"}, {"sorted", "sort"}};
    for (auto& pr : pairs) m[stem(pr[0])] = pr[1];
    return m;
}
}  // namespace

std::vector<std::string> mapSynonyms(const std::vector<std::string>& t, std::vector<std::string>& changes) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i < t.size()) {
        bool done = false;
        if (!isLiteral(t[i]) && !isNumber(t[i])) {
            for (auto& p : phrases()) {
                if (i + p.from.size() > t.size()) continue;
                bool ok = true;
                for (size_t k = 0; k < p.from.size() && ok; k++) ok = !isLiteral(t[i + k]) && stem(t[i + k]) == p.from[k];
                if (!ok) continue;
                std::string src, dst;
                for (size_t k = 0; k < p.from.size(); k++) src += (k ? " " : "") + t[i + k];
                for (size_t k = 0; k < p.to.size(); k++) dst += (k ? " " : "") + p.to[k];
                if (src != dst) changes.push_back(src + " -> " + dst);
                for (auto& x : p.to) out.push_back(x);
                i += p.from.size();
                done = true;
                break;
            }
        }
        if (done) continue;
        auto it = isLiteral(t[i]) ? wordMap().end() : wordMap().find(stem(t[i]));
        if (it != wordMap().end() && it->second != t[i]) { changes.push_back(t[i] + " -> " + it->second); out.push_back(it->second); }
        else out.push_back(t[i]);
        i++;
    }
    return out;
}

// ---- 4. Stopword removal ---------------------------------------------------
std::vector<std::string> removeStopwords(const std::vector<std::string>& t, std::vector<std::string>& removed) {
    static const std::set<std::string> stop = {
        "show", "display", "list", "give", "get", "fetch", "find", "tell", "print", "retrieve", "select", "me", "us", "please",
        "the", "a", "an", "of", "in", "on", "at", "with", "who", "whose", "which", "that", "those", "these", "this", "are", "is",
        "was", "were", "be", "been", "has", "have", "had", "having", "do", "does", "did", "their", "his", "her", "there", "can",
        "could", "would", "should", "will", "i", "we", "you", "my", "our", "your", "want", "need", "all", "from", "for", "to",
        "into", "than", "as", "also", "only", "just", "any", "what", "whats", "how", "many", "much", "where", "when", "data",
        "record", "records", "detail", "details", "information", "info", "row", "rows", "entry", "entries", "table", "tuple", "name's"};
    std::vector<std::string> out;
    for (auto& w : t) {
        if (!isLiteral(w) && stop.count(w)) removed.push_back(w);
        else out.push_back(w);
    }
    return out;
}

// ---- 5. Generalization (stemming) -------------------------------------------
std::string stem(const std::string& w) {
    if (w.empty() || isLiteral(w) || isNumber(w) || w.size() <= 3) return w;
    auto ends = [&](const char* s) {
        std::string x(s);
        return w.size() >= x.size() && w.compare(w.size() - x.size(), x.size(), x) == 0;
    };
    size_t n = w.size();
    if (ends("ies") && n > 4) return w.substr(0, n - 3) + "y";
    if (ends("sses")) return w.substr(0, n - 2);
    if (ends("ches") || ends("shes") || ends("xes")) return w.substr(0, n - 2);
    if (ends("ss") || ends("us") || ends("is")) return w;
    if (ends("s")) return w.substr(0, n - 1);
    return w;
}

std::vector<std::string> stemAll(const std::vector<std::string>& t) {
    std::vector<std::string> out;
    for (auto& w : t) out.push_back(stem(w));
    return out;
}

int editDistance(const std::string& a, const std::string& b) {
    std::vector<int> prev(b.size() + 1), cur(b.size() + 1);
    for (size_t j = 0; j <= b.size(); j++) prev[j] = (int)j;
    for (size_t i = 1; i <= a.size(); i++) {
        cur[0] = (int)i;
        for (size_t j = 1; j <= b.size(); j++)
            cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + (a[i - 1] != b[j - 1])});
        prev.swap(cur);
    }
    return prev[b.size()];
}

std::set<std::string> expand(const std::string& w) {
    static const std::vector<std::vector<std::string>> groups = {
        {"mark", "score", "point", "percentage", "percent"}, {"salary", "pay", "wage", "income", "ctc", "package"},
        {"cgpa", "gpa", "cpi", "spi"}, {"city", "town", "location"}, {"department", "dept", "branch", "division"},
        {"price", "cost", "amount", "fee", "rate"}, {"phone", "mobile", "contact"}, {"email", "mail"}, {"gender", "sex"},
        {"employee", "staff", "worker"}, {"student", "pupil", "learner"}, {"age", "years"}};
    std::set<std::string> r = {w};
    for (auto& g : groups)
        if (std::find(g.begin(), g.end(), w) != g.end()) r.insert(g.begin(), g.end());
    return r;
}

}  // namespace tx
