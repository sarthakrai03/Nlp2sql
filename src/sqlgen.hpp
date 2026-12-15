// SQL generation from a structured query plan.
#pragma once
#include <string>
#include "types.hpp"
std::string generateSql(const Plan& plan, const Schema& schema);
