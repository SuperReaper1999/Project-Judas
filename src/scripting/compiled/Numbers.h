#pragma once
#include "Values.h"

namespace JudasCompiled {
double parseNumber(const std::string &text);
double power(double base,double exponent);
void installNumbers(Context &context);
Value numberMethod(const std::string &name,const Value &self,const List &args);
} // namespace JudasCompiled
