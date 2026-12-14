#include "Values.h"
#include "Numbers.h"

namespace JudasCompiled {
using V=Value;

V Context::primitive(const V &input,Hint hint) {
    if (!input.ptr||input.type==Tag::SuperKey) return input;
    // Keep a root even when a user getter reassigns its source binding.
    V object=input;
    const auto exotic=get({object,V(primitiveKey)});
    if (!exotic.empty()) {
        const char *name=hint==Hint::String?"string":hint==Hint::Number?"number":"default";
        auto result=invoke(exotic,object,{V(name)});
        if (result.ptr) fail("Symbol.toPrimitive returned an object");
        return result;
    }
    return ordinaryPrimitive(object,hint);
}
V Context::ordinaryPrimitive(const V &object,Hint hint) {
    for (unsigned i=0;i<2;++i) {
        const auto key=(hint==Hint::String)==(i==0)?"toString":"valueOf";
        V method=get({object,V(key)});
        if (!callable(method)) continue;
        auto value=invoke(method,object,{});
        if (!value.ptr) return value;
    }
    fail("cannot convert object to primitive value");
}
std::string Context::keyOf(const V &key) {
    return key.ptr?primitive(key,Hint::String).key():key.key();
}
std::string Context::textOf(const V &v) {
    return v.ptr?primitive(v,Hint::String).str():v.str();
}

namespace {
const char *primitiveName(Tag tag) {
    switch (tag) {
    case Tag::Number: return "Number";
    case Tag::Boolean: return "Boolean";
    case Tag::String: return "String";
    case Tag::Symbol: return "Symbol";
    case Tag::Integer: return "BigInt";
    default: return nullptr;
    }
}
}

V Context::primitivePrototype(const V &v) {
    if (auto name=primitiveName(v.type)) {
        auto *ctor=global.ptr->own(name);
        if (ctor&&ctor->value.ptr) {
            auto *entry=ctor->value.ptr->own("prototype");
            if (entry) return entry->value;
        }
    }
    return objectProto;
}
V Context::box(const V &input,V object) {
    if (input.ptr) return input;
    if (input.empty()) return make();
    if (!object.ptr) {
        object=make();
        object.ptr->prototype=primitivePrototype(input);
    }
    object.ptr->kind=Kind::Box;
    object.ptr->backing=input;
    return object;
}
void Context::installPrimitives() {
    for (auto initial:{V(0.),V(false),V(""),bigint("0")}) {
        const auto tag=initial.type;
        const auto ctor=globalValue(primitiveName(tag));
        auto proto=tag==Tag::Integer?make():box(initial,make());
        proto.ptr->store("constructor",ctor,false);
        ctor.ptr->store("prototype",proto,false);
        auto *prototype=ctor.ptr->own("prototype");
        prototype->writable=prototype->configurable=false;
        if (tag==Tag::Number) for (const auto *key:{"valueOf","toString","toLocaleString","toFixed","toExponential","toPrecision"})
            proto.ptr->store(key,builtin(std::string("number.")+key),false);
        if (tag==Tag::Integer) for (const auto *key:{"valueOf","toString"})
            proto.ptr->store(key,builtin(std::string("integer.")+key),false);
        if (tag==Tag::Boolean) for (const auto *key:{"valueOf","toString"})
            proto.ptr->store(key,builtin(std::string("boolean.")+key),false);
        if (tag==Tag::String) {
            // The reference exposes a configurable length on the prototype.
            // Deleting it must not uncover the synthetic boxed-string length.
            proto.ptr->stringPrototype=true;
            proto.ptr->store("length",V(0.),false);
            proto.ptr->own("length")->writable=false;
            for (const auto *key:{"toString","valueOf","toUpperCase","toLowerCase","toLocaleLowerCase","toLocaleUpperCase",
                    "trim","trimStart","trimEnd","at","charAt","charCodeAt","codePointAt","startsWith","endsWith","includes",
                    "indexOf","lastIndexOf","slice","substring","substr","localeCompare","split","padStart","padEnd","replace","replaceAll","repeat",
                    "search","match","matchAll","normalize","concat","isWellFormed","toWellFormed"})
                proto.ptr->store(key,builtin(std::string("string.")+key),false);
            proto.ptr->store(iteratorKey,builtin("string.iterator"),false);
        }
    }
    auto symbol=globalValue("Symbol").ptr->own("prototype")->value;
    symbol.ptr->store(primitiveKey,builtin("symbol.primitive"),false);
    symbol.ptr->own(primitiveKey)->writable=false;
}
} // namespace JudasCompiled
