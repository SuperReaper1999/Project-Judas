#pragma once
#include "Values.h"

namespace JudasCompiled {
std::string trimNumeric(const std::string &text);
double parseNumber(const std::string &text);
// Exact conversions for values beyond the small integer path.
double parseRadixInteger(std::string_view digits,unsigned radix);
std::string formatRadixMagnitude(double value,unsigned radix);
double power(double base,double exponent);
void installNumbers(Context &context);
Value numberMethod(const std::string &name,const Value &self,const List &args);
} // namespace JudasCompiled
