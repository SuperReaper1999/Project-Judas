#include "Values.h"

namespace JudasCompiled {
using V=Value;

// A symbol's identity is local to the current world. The leading byte cannot
// occur in a string encoded as UTF-8, even in strings containing NUL.
std::string Value::key() const {
    return type==Tag::Symbol?std::string(1,char(0xff))+std::to_string(size_t(number)):str();
}
V Context::propertyKey(const std::string &key) const {
    if (!symbolKey(key)) return V(key);
    auto i=indexOf(key.substr(1));
    if (!i||*i>=symbols.size()) throw Limit("invalid symbol key");
    return symbols[*i];
}

V Context::symbolMethod(const std::string &name,const V &self,const List &args) {
    const auto first=arg(args,0);
    if (name=="Symbol.for") {
        auto key=textOf(first);
        if (auto it=registry.find(key);it!=registry.end()) return it->second;
        auto value=symbolMethod("Symbol",{}, {V(key)});
        registry.emplace(key,value);
        return value;
    }
    if (name=="Symbol") {
        if (!newTarget().none()) fail("Symbol is not a constructor");
        if (symbols.size()>=maxArray) throw Limit("symbol limit");
        // Each call has a distinct handle, even for matching descriptions.
        // Weak collections count live copies outside the symbol table.
        V symbol(first.none()?std::string{}:textOf(first),Tag::Symbol);
        symbol.number=double(symbols.size());
        symbols.push_back(symbol);
        described.push_back(!first.none());
        return symbol;
    }
    if (name=="Symbol.keyFor") {
        if (first.type!=Tag::Symbol) fail("expected a symbol");
        auto it=registry.find(first.text());
        return it!=registry.end()&&same(it->second,first)?V(first.text()):V{};
    }
    if (self.type!=Tag::Symbol) fail("invalid Symbol receiver");
    if (name=="symbol.description") return described.at(size_t(self.number))?V(self.text()):V{};
    if (name=="symbol.valueOf"||name=="symbol.primitive") return self;
    return V("Symbol("+self.text()+")");
}

void Context::installSymbols() {
    auto ctor=builtin("Symbol");
    global.ptr->store("Symbol",ctor,false);
    ctor.ptr->store("for",builtin("Symbol.for"),false);
    ctor.ptr->store("keyFor",builtin("Symbol.keyFor"),false);
    auto proto=make();
    ctor.ptr->store("prototype",proto,false);
    proto.ptr->store("constructor",ctor,false);
    define(proto,"description",builtin("symbol.description"),'g',false);
    proto.ptr->store("valueOf",builtin("symbol.valueOf"),false);
    proto.ptr->store("toString",builtin("symbol.toString"),false);
    for (auto key:{"iterator","toStringTag","toPrimitive","hasInstance","species","isConcatSpreadable",
                   "match","matchAll","replace","search","split","unscopables","asyncIterator","dispose","asyncDispose"}) {
        auto sym=symbolMethod("Symbol",{}, {V(std::string("Symbol.")+key)});
        ctor.ptr->store(key,sym,false);
        auto field=ctor.ptr->own(key);
        field->writable=field->configurable=false;
        if (std::string_view(key)=="iterator") iteratorKey=sym.key();
        if (std::string_view(key)=="toStringTag") tagKey=sym.key();
        if (std::string_view(key)=="toPrimitive") primitiveKey=sym.key();
        if (std::string_view(key)=="hasInstance") instanceKey=sym.key();
        if (std::string_view(key)=="isConcatSpreadable") concatKey=sym.key();
    }
}
static void callReturn(Context &c,const V &object) {
    auto close=c.get({object,V("return")});
    if (close.empty()) return;
    if (!c.invoke(close,object,{}).ptr) fail("iterator return must yield an object");
}
void Context::closeIterator(const V &it) {
    if (!it.kind(Kind::Iterator)||it.ptr->name!="external"||!it.ptr->backing.ptr) return;
    V object=std::move(it.ptr->backing);
    it.ptr->backing={};
    callReturn(*this,object);
}
IteratorScope::~IteratorScope() noexcept(false) {
    if (cursor.none()) return;
    auto close=[&] {
        if (!cursor.kind(Kind::Array)) return context.closeIterator(cursor);
        // A return accessor installed by the loop body can inspect and
        // retain its receiver. Give it a genuine, correctly advanced cursor
        // without looking up Symbol.iterator or next a second time.
        auto object=context.arrayIterator(cursor,"values");
        object.ptr->offset=position;
        callReturn(context,object);
    };
    if (std::uncaught_exceptions()==exceptions) close();
    else {
        // A throwing loop body takes precedence over a failing return().
        try { close(); } catch (...) {}
    }
}
} // namespace JudasCompiled
