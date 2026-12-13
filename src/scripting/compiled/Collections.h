#pragma once
#include "Values.h"

namespace JudasCompiled {
void installCollections(Context &c);
Value collectionMethod(Context &c,const std::string &name,const Value &self,const List &args);
} // namespace JudasCompiled
