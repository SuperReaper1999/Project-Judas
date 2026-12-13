#pragma once
#include "Values.h"

namespace JudasCompiled {
Value makeProxy(Context &, const Value &target, const Value &handler, bool revocable);
bool sameValue(const Value &, const Value &);
size_t arrayLength(Context &,const Value &);

// Trap lookup itself can trigger another proxy, even without entering a
// script function. Bound that recursion separately. Copy both slots before
// any user access, since the handler may revoke this proxy mid-operation.
struct ProxyTrap {
    struct Guard {
        Context &c;
        explicit Guard(Context &c) : c(c) {
            c.step();
            if (c.trapDepth >= Context::maxDepth) throw Limit("compiled proxy nesting limit");
            ++c.trapDepth;
        }
        ~Guard() { --c.trapDepth; }
    } guard;
    Context &c;
    Value target, handler, fn;
    ProxyTrap(Context &,const Value &proxy,const char *name);
    ProxyTrap(const ProxyTrap &) = delete;
    explicit operator bool() const { return !fn.empty(); }
    Value call(const List &args) { return c.invoke(fn,handler,args); }
    Value read(const std::string &key,const Value &receiver);
    bool write(const std::string &key,const Value &value,const Value &receiver);
    bool has(const std::string &key);
    bool remove(const std::string &key);
    std::vector<std::string> keys(const Value &proxy,bool enumerable,bool symbols);
    Value invoke(const Value &receiver,const List &args,const Value *ctor);
};
} // namespace JudasCompiled
