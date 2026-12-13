#pragma once
#include "Values.h"

namespace JudasCompiled {
void installBinaryText(Context &context);
Value binaryText(Context &context,const std::string &name,const Value &self,const List &args);
} // namespace JudasCompiled
