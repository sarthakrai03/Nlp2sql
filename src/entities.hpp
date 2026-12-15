// Entity extraction: table, columns, conditions, operators, grouping, ordering.
#pragma once
#include <string>
#include <vector>
#include "intent.hpp"
#include "types.hpp"

struct EntityContext {
    const Schema& schema;
    const ValueIndex& values;
    bool singleTable;      // "My data" mode: only one table exists
};

Plan extractEntities(const std::vector<std::string>& tokens, const Intent& intent, const EntityContext& ctx);

// Shortest FK path between tables; returns tables in join order with the FK linking each to an earlier one.
struct JoinStep { std::string table; FK fk; };
std::vector<JoinStep> joinPath(const Schema& s, const std::string& primary, const std::vector<std::string>& needed);
