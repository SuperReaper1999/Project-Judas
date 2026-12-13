// Compare pure, independent authored modules against the engine's QuickJS.
// This is a validation executable. No export or player links this adapter.
#include "scripting/compiled/Values.h"
#include <quickjs.h>
#include <iostream>
#include <stdexcept>

std::vector<std::vector<std::string>> compiledExamples();

namespace {
using namespace JudasCompiled;
using Names=std::vector<std::string>;

void require(bool ok,const std::string &reason) {
    if (!ok) throw std::runtime_error(reason);
}

struct Handle {
    JSContext *ctx;
    JSValue value;
    Handle(JSContext *ctx,JSValue value):ctx(ctx),value(value) {}
    Handle(const Handle &)=delete;
    Handle &operator=(const Handle &)=delete;
    ~Handle() { JS_FreeValue(ctx,value); }
    std::string text() const {
        const char *s=JS_ToCString(ctx,value);
        if (!s) return "<conversion failed>";
        std::string result(s);
        JS_FreeCString(ctx,s);
        return result;
    }
};

Names reference(const Module &module,const Names &names,bool surface) {
    std::unique_ptr<JSRuntime,decltype(&JS_FreeRuntime)> runtime(JS_NewRuntime(),JS_FreeRuntime);
    require(bool(runtime),"cannot create reference runtime");
    std::unique_ptr<JSContext,decltype(&JS_FreeContext)> context(JS_NewContext(runtime.get()),JS_FreeContext);
    auto *ctx=context.get();
    require(ctx,"cannot create reference context");
    std::string program(module.source);
    program+="\nglobalThis.__result__ = [";
    for (const auto &name:names)
        program+="JSON.stringify("+name+(surface?"(globalThis)),":"()),");
    program+="];\n";
    Handle evaluated(ctx,JS_Eval(ctx,program.c_str(),program.size(),module.path.data(),JS_EVAL_TYPE_MODULE));
    if (JS_IsException(evaluated.value)) throw std::runtime_error(Handle(ctx,JS_GetException(ctx)).text());
    if (JS_IsPromise(evaluated.value)) {
        if (JS_PromiseState(ctx,evaluated.value)==JS_PROMISE_REJECTED)
            throw std::runtime_error(Handle(ctx,JS_PromiseResult(ctx,evaluated.value)).text());
        require(JS_PromiseState(ctx,evaluated.value)==JS_PROMISE_FULFILLED,"suspended reference module");
    }
    Handle global(ctx,JS_GetGlobalObject(ctx));
    Handle results(ctx,JS_GetPropertyStr(ctx,global.value,"__result__"));
    Names out;
    for (size_t i=0;i<names.size();++i) {
        Handle value(ctx,JS_GetPropertyUint32(ctx,results.value,uint32_t(i)));
        require(JS_IsString(value.value),names[i]+" must return JSON");
        out.push_back(value.text());
    }
    return out;
}

size_t compare(const Module &module,const Names &names,bool surface) {
    const auto expected=reference(module,names,surface);
    Context c;
    if (surface) c.begin(200000);
    auto ns=c.make();
    ns.ptr->prototype={};
    auto body=c.invoke(c.function(module.link,{}),ns,{});
    ns.ptr->frozen=true;
    c.modules.emplace(module.path,ns);
    c.invoke(body,{},{});
    auto json=c.globalValue("JSON");
    auto stringify=c.get({json,Value("stringify")});
    size_t failed=0;
    for (size_t i=0;i<names.size();++i) {
        c.begin();
        const auto fn=c.get({ns,Value(names[i])});
        Value actual;
        try {
            auto result=c.invoke(fn,{},surface?List{c.global}:List{});
            actual=c.invoke(stringify,json,{result});
        } catch (const Fault &fault) {
            auto error=c.caught(fault);
            std::cerr<<"FAIL "<<module.path<<" "<<names[i]<<" threw "<<c.textOf(error);
            if (error.ptr) std::cerr<<" "<<c.get({error,Value("stack")}).str();
            std::cerr<<'\n';
            ++failed;
            continue;
        }
        if (surface) {
            require(actual.type==Tag::String,"invalid compiled surface");
            std::cout<<"{\"reference\":"<<expected[i]<<",\"compiled\":"<<actual.text<<"}\n";
        } else if (actual.type!=Tag::String||actual.text!=expected[i]) {
            std::cerr<<"FAIL "<<module.path<<" "<<names[i]<<"\n  compiled "<<actual.text
                     <<"\n  QuickJS  "<<expected[i]<<'\n';
            ++failed;
        }
        c.collect();
    }
    return failed;
}

// These invariants concern reachability, which a script cannot reliably
// observe by waiting a particular number of frames for collection.
#define VERIFY(expr) require(bool(expr),#expr)
void lifetime() {
    std::weak_ptr<Object> escaped, abandoned;
    {
        Context c;
        auto construct=[&](const std::string &s,List a=List{}){
            return c.create({{c.globalValue(s),{}},a});
        };
        auto method=[&](const Value &v,const std::string &s,List a=List{}){
            return c.invoke(c.get({v,Value(s)}),v,a);
        };
        auto map=construct("WeakMap");
        auto other=construct("WeakMap");
        auto key=c.make(),next=c.make(),end=c.make();
        end.ptr->store("back",key);
        method(map,"set",{key,next});
        method(other,"set",{next,end});
        std::weak_ptr<Object> ka=key.ptr,kb=next.ptr,kc=end.ptr;
        end={};
        next={};
        c.collect();
        VERIFY(!ka.expired()&&!kb.expired()&&!kc.expired());
        VERIFY(method(map,"get",{key}).ptr==kb.lock());
        key={};
        c.collect();
        VERIFY(ka.expired()&&kb.expired()&&kc.expired());
        VERIFY(map.ptr->weak->empty()&&other.ptr->weak->empty());
        auto holder=c.make();
        auto symbol=c.invoke(c.globalValue("Symbol"),{},{Value("test")});
        auto member=c.make();
        member.ptr->store("holds",symbol);
        holder.ptr->store(symbol.key(),Value(true));
        method(map,"set",{symbol,member});
        ka=member.ptr;
        member={};
        auto symbolRef=construct("WeakRef",{symbol});
        symbol={};
        c.begin();
        c.collect();
        VERIFY(!ka.expired()&&method(symbolRef,"deref").type==Tag::Symbol);
        holder={};
        c.collect();
        VERIFY(!ka.expired());
        c.begin();
        c.collect();
        VERIFY(ka.expired()&&method(symbolRef,"deref").none()&&map.ptr->weak->empty());
        auto item=c.make();
        ka=item.ptr;
        auto weak=construct("WeakRef",{item});
        item={};
        c.collect();
        VERIFY(!ka.expired()&&method(weak,"deref").ptr==ka.lock());
        c.begin();
        c.collect();
        VERIFY(ka.expired()&&method(weak,"deref").none());
        std::cout<<"Weak cycles, live chains, symbol properties and dereference lifetime passed\n";
        auto retained=c.make();
        retained.ptr->store("back",retained);
        escaped=retained.ptr;
        auto throwaway=c.make();
        throwaway.ptr->store("back",throwaway);
        abandoned=throwaway.ptr;
        throwaway={};
        LocalFrame<3> frame{retained};
        slot(frame,0,0)=retained;
        retained={};
        unsigned pass=0;
        for(;pass<12&&!abandoned.expired();++pass){
            for(unsigned i=0;i<4100;++i) c.make();
            c.begin();
            VERIFY(!escaped.expired());
        }
        VERIFY(abandoned.expired());
        std::cout << "Unreferenced cycle collected after " << pass << " batch(es)\n";
        VERIFY(same(c.get({slot(frame,0,0),Value("back")}),slot(frame,0,0)));
        slot(frame,0,0)={};
        c.collect();
        VERIFY(escaped.expired());
        auto graph=c.make();
        for (unsigned i=0;i<512;i++){
            auto item=c.make();
            item.ptr->parent=graph;
            graph.ptr->items.push_back(item);
        }
        escaped=graph.ptr;
        std::vector<std::weak_ptr<Object>> discarded;
        for(unsigned i=0;i<144000;++i) {
            auto cycle=c.make();
            cycle.ptr->parent=cycle;
            if (i%4000==0) discarded.emplace_back(cycle.ptr);
        }
        VERIFY(graph.ptr->items.size()==512&&same(graph.ptr->items[74].ptr->parent,graph));
        c.collect();
        for(auto &w:discarded)VERIFY(w.expired());
        std::cout << "Hard allocation limit recovered cyclic garbage without losing a live graph\n";
    }
    VERIFY(escaped.expired());
    std::cout << "Context teardown released cyclic roots\n";
}
#undef VERIFY

} // namespace

int main(int argc,char **argv) {
    const bool surface=argc==2&&std::string_view(argv[1])=="--surface";
    if (argc!=1&&!surface) return 2;
    const auto groups=compiledExamples();
    const auto &modules=JudasCompiled::projectModules();
    std::string_view location="lifetime";
    try {
        if (!surface) lifetime();
        require(groups.size()==modules.size(),"module count mismatch");
        size_t count=0,failed=0,imports=0;
        for (size_t index=0;index<modules.size();++index) {
            const auto &module=modules[index];
            const auto start=module.path.find_last_of('/');
            if (surface!=(module.path.substr(start+1)=="CompiledSurface.js")) continue;
            if (groups[index].empty()) continue;
            if (!module.imports.empty()) { ++imports;continue; }
            location=module.path;
            failed+=compare(module,groups[index],surface);
            count+=groups[index].size();
        }
        require(count!=0,"no checks ran");
        if (surface) return count==1?0:1;
        if (failed) { std::cerr<<"FAIL "<<failed<<" differences\n"; return 1; }
        std::cout<<"PASS "<<count<<" independent functions matched QuickJS. "
                 <<imports<<" modules with imports require the player.\n";
    } catch (const JudasCompiled::Fault &fault) {
        std::cerr<<"FAIL "<<location<<" "<<(fault.category?fault.category:"uncaught")<<" "<<fault.value.str()<<'\n';
        return 1;
    } catch (const std::exception &error) {
        std::cerr<<"FAIL "<<location<<" "<<error.what()<<'\n';
        return 1;
    }
}
