// Text preprocessing: tokenization, normalization, synonym mapping,
// stopword removal and generalization (stemming).
#pragma once
#include <set>
#include <string>
#include <vector>

namespace tx {
std::string lower(std::string s);
bool isNumber(const std::string& s);
bool isOp(const std::string& s);
bool isLiteral(const std::string& s);                 // 'quoted text'
std::vector<std::string> splitWords(const std::string& s);   // alnum words, lowercase
std::vector<std::string> tokenize(const std::string& text);
std::vector<std::string> normalize(const std::vector<std::string>& t);
std::vector<std::string> mapSynonyms(const std::vector<std::string>& t, std::vector<std::string>& changes);
std::vector<std::string> removeStopwords(const std::vector<std::string>& t, std::vector<std::string>& removed);
std::string stem(const std::string& w);
std::vector<std::string> stemAll(const std::vector<std::string>& t);
int editDistance(const std::string& a, const std::string& b);
std::set<std::string> expand(const std::string& stemmedWord);   // synonym group of a word
}
