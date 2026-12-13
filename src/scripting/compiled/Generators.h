#pragma once
#include "Values.h"

namespace JudasCompiled {
void installGeneratorFunction(Context &c,const Value &function);
Value generatorMethod(Context &c,const std::string &name,const Value &self,const List &args);
} // namespace JudasCompiled
