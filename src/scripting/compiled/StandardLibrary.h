#pragma once
#include "Values.h"

namespace JudasCompiled {
inline std::string computedName(Context &c,const std::string &key) {
    if (!symbolKey(key)) return key;
    auto description=c.symbolMethod("symbol.description",c.propertyKey(key),{});
    return description.none()?"":"["+description.text+"]";
}
Value buildStandardLibrary(Context &,const Value &,const Value &,const List &);
Value cursorPrototype(Context &c,const std::string &tag);
} // namespace JudasCompiled
