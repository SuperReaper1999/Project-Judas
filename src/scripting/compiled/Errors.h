#pragma once
#include "Values.h"

namespace JudasCompiled {
void installErrors(Context &c);
Value errorMethod(Context &,const std::string &,const Value &,const List &);
inline bool errorObject(const Value &v) {
    return v.kind(Kind::Plain)&&v.ptr->builtin=="error";
}
} // namespace JudasCompiled
