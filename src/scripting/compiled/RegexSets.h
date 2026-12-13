#pragma once
#include <string>

namespace JudasCompiled {
// A short property name can denote thousands of multi-code-point emoji.
// Bound the complete translated pattern as well as each individual set.
constexpr size_t maxSetExpansion=512*1024;
// Read [ ... ] or a Unicode property escape in v mode. Advance start to
// the final byte of the construct. Output contains no capturing groups.
std::string unicodeSetPattern(const std::string &source,size_t &start,bool fold);
} // namespace JudasCompiled
