#pragma once
#include <unicode/uniset.h>

namespace JudasCompiled {
// A short property name can denote thousands of multi-code-point emoji.
// Bound the complete translated pattern as well as each individual set.
constexpr size_t maxSetExpansion=512*1024;
icu::UnicodeSet readUnicodeSet(const icu::UnicodeString &source,int &start,bool fold);
icu::UnicodeSet regexProperty(const icu::UnicodeString &name,bool strings);
icu::UnicodeSet regexClass(int c);
void regexClose(icu::UnicodeSet &set);
bool regexIdentifier(int32_t c,bool first);
} // namespace JudasCompiled
