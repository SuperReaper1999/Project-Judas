#pragma once
#include "Values.h"

namespace JudasCompiled {
// A direct array may still have an overridden constructor or species
// getter. Only the intrinsic identity getter can be skipped, and callers
// must still charge its step.
inline bool intrinsicArraySpecies(const Context &c,const Value &source) {
    if (!source.kind(Kind::Array)||source.ptr->prototype.ptr!=c.arrayProto.ptr||
        source.ptr->own("constructor")||c.depth>=Context::maxDepth) return false;
    const auto *ctor=c.arrayProto.ptr->own("constructor");
    if (!ctor||ctor->accessor||!ctor->value.kind(Kind::Function)||ctor->value.ptr->builtin!="Array") return false;
    const auto *species=ctor->value.ptr->own(c.speciesKey);
    if (!species||!species->accessor||!species->getter.kind(Kind::Function)||
        species->getter.ptr->builtin!="collection.species") return false;
    return true;
}
} // namespace JudasCompiled
