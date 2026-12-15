#include "intent.hpp"
#include "text_utils.hpp"

// "total" is a column word when a column like Total_Marks exists ("total marks"), otherwise it means SUM.
static bool totalIsColumn(const std::vector<std::string>& t, size_t i, const Schema& s) {
    if (i + 1 >= t.size()) return false;
    std::string next = tx::stem(t[i + 1]);
    for (auto& tb : s.tables)
        for (auto& c : tb.cols) {
            auto parts = tx::splitWords(c.name);
            bool hasTotal = false, hasNext = false;
            for (auto& p : parts) {
                if (tx::stem(p) == "total") hasTotal = true;
                if (tx::stem(p) == next) hasNext = true;
            }
            if (hasTotal && hasNext) return true;
        }
    return false;
}

Intent recognizeIntent(const std::vector<std::string>& t, const Schema& s) {
    Intent in;
    for (size_t i = 0; i < t.size(); i++) {
        const std::string& w = t[i];
        std::string type;
        if (w == "count") type = "COUNT";
        else if (w == "average") type = "AVG";
        else if (w == "sum") type = "SUM";
        else if (w == "total" && !totalIsColumn(t, i, s)) type = "SUM";
        else if (w == "maximum") type = "MAX";
        else if (w == "minimum") type = "MIN";
        if (!type.empty()) { in.type = type; in.idx = (int)i; in.trigger = w; return in; }
    }
    return in;
}
