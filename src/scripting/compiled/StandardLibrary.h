#pragma once
#include "Values.h"

namespace JudasCompiled {
inline Value withSource(Value fn,const FunctionSource &source) {
    fn.ptr->source=&source;
    return fn;
}
inline std::string computedName(Context &c,const std::string &key) {
    if (!symbolKey(key)) return key;
    auto description=c.symbolMethod("symbol.description",c.propertyKey(key),{});
    return description.none()?"":"["+description.text()+"]";
}
Value buildStandardLibrary(Context &,const Value &,const Value &,const List &);
Value cursorPrototype(Context &c,const std::string &tag);

// A C++ block may exit through return, break or continue. Exceptional
// paths call close explicitly before passing the completion to the caller,
// so a script exception never escapes a destructor during C++ unwinding.
class ResourceScope {
    Context &c;
    Value env;
    int exceptions=std::uncaught_exceptions();
public:
    explicit ResourceScope(Context &context):c(context),env(c.make()) {
        env.ptr->store("stack",c.array());
        env.ptr->store("hasError",Value(false));
        env.ptr->store("error",{});
    }
    ResourceScope(const ResourceScope &)=delete;
    ResourceScope &operator=(const ResourceScope &)=delete;
    Value acquire(const Value &value) {
        return c.invoke(c.get({c.standard,Value("addDisposableResource")}),{}, {env,value});
    }
    void close(const Fault *previous=nullptr) {
        if (!env.ptr) return;
        Value pending=std::move(env);
        if (previous) {
            pending.ptr->store("hasError",Value(true));
            pending.ptr->store("error",c.caught(*previous));
        }
        c.invoke(c.get({c.standard,Value("disposeResources")}),{}, {pending});
    }
    ~ResourceScope() noexcept(false) {
        if (std::uncaught_exceptions()==exceptions) close();
    }
};
} // namespace JudasCompiled
