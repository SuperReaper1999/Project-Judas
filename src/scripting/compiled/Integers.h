#pragma once
#include "Values.h"

namespace JudasCompiled {
Value preciseSum(Context &context,const Value &input);
Value integerOperation(Op op,const Value &a,const Value &b);
Value integerMethod(const std::string &name,const Value &self,const List &args);
Value toNumeric(const Value &value);
Value increment(const Value &value,double amount);
Value negate(const Value &value);
Value complement(const Value &value);
} // namespace JudasCompiled
