// Intent recognition: what does the user want to do?
#pragma once
#include <string>
#include <vector>
#include "types.hpp"

struct Intent {
    std::string type = "SELECT";   // SELECT COUNT SUM AVG MAX MIN
    int idx = -1;                  // token that triggered the intent
    std::string trigger;
};

Intent recognizeIntent(const std::vector<std::string>& tokens, const Schema& schema);
