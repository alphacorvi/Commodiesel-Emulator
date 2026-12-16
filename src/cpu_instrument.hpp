#pragma once
#include <string>

// Insert stock-Commodiesel-style cycle charges at Luau AST statement boundaries.
// Requires the same vendored Luau revision used by the project's compiler.
std::string InstrumentCommodieselCycles(const std::string& source);
