// Query validation: schema checks on the plan + safety checks on the SQL text.
#pragma once
#include <string>
#include <vector>
#include "database.hpp"
#include "types.hpp"

std::vector<Check> validatePlan(const Plan& plan, const std::string& sql, const Schema& schema, Database& db);
std::vector<Check> validateSqlText(const std::string& sql, Database& db);   // for edited / alternative SQL
bool allPassed(const std::vector<Check>& c);
