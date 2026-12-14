// Compare pure, independent authored modules against the engine's QuickJS.
// This is a validation executable. No export or player links this adapter.
#include "scripting/compiled/Values.h"
#include "scripting/compiled/Numeric.h"
#include <quickjs.h>
#include <iostream>
#include <dlfcn.h>
#include <sys/stat.h>
#include <unistd.h>
#include <stdexcept>

std::vector<std::vector<std::string>> compiledExamples();
size_t migrationContractCount();
std::vector<std::string> migrationContract(const std::string &,const std::string &);

namespace {
using namespace JudasCompiled;
using Names=std::vector<std::string>;

void require(bool ok,const std::string &reason) {
    if (!ok) throw std::runtime_error(reason);
}

void mapPolicy() {
    MapPolicy cheap;
    for (int i=0;i<5;++i) cheap.record(i==2?100000:12000,false);
    require(!cheap.request()&&cheap.remaining,"cheap map sampled workers after one outlier");
    for (int cost : {84000,86000}) {
        MapPolicy site;
        for (int i=0;i<5;++i) {
            require(!site.request(),"expected a serial baseline");
            site.record(100000,false);
        }
        for (int i=0;i<5;++i) {
            require(site.request(),"missing worker trial");
            site.record(i==0?200000:cost,true);
        }
        require(site.request()==(cost==84000),"unexpected 15 percent decision");
        for (int i=0;i<240;++i) site.record(cost,site.request());
        require(!site.request()&&!site.remaining,"expired map policy failed to remeasure");
        for (int i=0;i<5;++i) site.record(100000,false);
        site.record(1000,false);
        require(!site.request(),"unavailable workers counted as a win");
    }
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
    unsigned interrupts=0;
    std::unique_ptr<JSRuntime,decltype(&JS_FreeRuntime)> runtime(JS_NewRuntime(),JS_FreeRuntime);
    require(bool(runtime),"cannot create reference runtime");
    // Keep a faulty generated or reduced program from starving its batch.
    JS_SetInterruptHandler(runtime.get(),[](JSRuntime *,void *opaque)->int {
        return ++*static_cast<unsigned *>(opaque)>1000;
    },&interrupts);
    JS_SetMemoryLimit(runtime.get(),64u<<20);
    std::unique_ptr<JSContext,decltype(&JS_FreeContext)> context(JS_NewContext(runtime.get()),JS_FreeContext);
    auto *ctx=context.get();
    require(ctx,"cannot create reference context");
    std::string program(module.source);
    program+="\nglobalThis.__result__ = [";
    for (const auto &name:names)
        program+="()=>"+name+(surface?"(globalThis),":"(),");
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
        Handle run(ctx,JS_GetPropertyUint32(ctx,results.value,uint32_t(i)));
        Handle result(ctx,JS_Call(ctx,run.value,JS_UNDEFINED,0,nullptr));
        if (JS_IsException(result.value)) throw std::runtime_error(names[i]+": "+Handle(ctx,JS_GetException(ctx)).text());
        // Observe mutations made by a checkpoint before serialising its result.
        unsigned jobs=0;
        while (JS_IsJobPending(runtime.get())) {
            require(++jobs<=Context::maxJobs,"reference microtask budget exceeded");
            JSContext *job=nullptr;
            if (JS_ExecutePendingJob(runtime.get(),&job)<0)
                throw std::runtime_error(names[i]+": "+Handle(ctx,JS_GetException(ctx)).text());
        }
        Handle value(ctx,JS_JSONStringify(ctx,result.value,JS_UNDEFINED,JS_UNDEFINED));
        require(JS_IsString(value.value),names[i]+" must return JSON");
        out.push_back(value.text());
    }
    return out;
}

size_t compare(const Module &module,const Names &names,bool surface,bool generated=false,size_t *contracts=nullptr) {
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
        // Exercise out-of-order completion and a late bounds miss against
        // QuickJS. Real concurrent dispatch is covered by the player replay.
        const bool reverseRows=!surface&&!generated&&names[i]=="rowScores";
        size_t batches=0;
        if (reverseRows) mapDispatch={&batches,[](void *) { return 2u; },
            [](void *counter,unsigned,size_t count,const std::function<void(size_t)> &row) {
                ++*static_cast<size_t *>(counter);
                for (size_t j=count;j>0;--j) row(j-1);
                return count;
            },true};
        const auto fn=c.get({ns,Value(names[i])});
        Value actual;
        try {
            auto result=c.invoke(fn,{},surface?List{c.global}:List{});
            if (reverseRows) {
                mapDispatch={};
                require(batches==2,"missing reverse-order typed loop trials");
            }
            c.drainJobs();
            actual=c.invoke(stringify,json,{result});
        } catch (const Fault &fault) {
            if (reverseRows) mapDispatch={};
            if (generated) {
                std::cout<<expected[i]<<'\t'<<"<uncaught native fault>"<<'\n';
                ++failed;
                continue;
            }
            auto error=c.caught(fault);
            std::cerr<<"FAIL "<<module.path<<" "<<names[i]<<" threw "<<c.textOf(error);
            if (error.ptr) std::cerr<<" "<<c.get({error,Value("stack")}).str();
            std::cerr<<'\n';
            ++failed;
            continue;
        }
        if (generated) {
            std::cout<<expected[i]<<'\t'<<(actual.type==Tag::String?actual.text():"<no JSON>")<<'\n';
            failed+=actual.type!=Tag::String||actual.text()!=expected[i];
        } else if (surface) {
            require(actual.type==Tag::String,"invalid compiled surface");
            std::cout<<"{\"reference\":"<<expected[i]<<",\"compiled\":"<<actual.text()<<"}\n";
        } else if (const auto answers=migrationContract(std::string(module.path),names[i]); !answers.empty()) {
            if (contracts) ++*contracts;
            if (actual.type!=Tag::String||actual.text()!=answers.at(0)||expected[i]!=answers.at(1)) {
                std::cerr<<"FAIL "<<module.path<<" "<<names[i]<<" migration contract"
                         <<"\n  compiled "<<actual.text()<<" expected "<<answers[0]
                         <<"\n  QuickJS  "<<expected[i]<<" expected "<<answers[1]<<'\n';
                ++failed;
            }
        } else if (actual.type!=Tag::String||actual.text()!=expected[i]) {
            std::cerr<<"FAIL "<<module.path<<" "<<names[i]<<"\n  compiled "<<actual.text()
                     <<"\n  QuickJS  "<<expected[i]<<'\n';
            ++failed;
        }
        c.collect();
    }
    return failed;
}

#define VERIFY(expr) require(bool(expr),#expr)
void patternLimits() {
    Context c;
    auto exec=[&](std::string pattern,std::string text) {
        auto re=c.regex(pattern,"");
        return c.regexMethod("regex.exec",re,{Value(std::move(text))});
    };
    // A simple run can backtrack across long input without an entry for
    // every character. Pathological branching and nesting must stop the
    // operation deterministically, leaving the next matcher usable.
    const std::string longLine(128*1024,'a');
    auto result=exec("^a+a$",longLine);
    VERIFY(result.kind(Kind::Array)&&result.ptr->items[0].text()==longLine);
    auto bounded=[&](const std::string &pattern,const std::string &s,std::string_view expected) {
        try { exec(pattern,s); }
        catch (const Limit &e) { return std::string_view(e.what()).find(expected)!=std::string_view::npos; }
        return false;
    };
    VERIFY(bounded("^(a+)+$",std::string(29,'a')+"!","operation limit"));
    VERIFY(bounded("^(a)*$",longLine,"backtracking limit"));
    VERIFY(bounded(std::string(64,'(')+"x"+std::string(64,')'),"x","nesting limit"));
    VERIFY(exec("(?<=(a+))b","aaab").ptr->items[1].text()=="aaa");
    std::cout<<"Pattern work, backtracking and nesting limits passed\n";
}

void referenceQueue() {
    // Compare against a concrete result as well as against the compiled
    // implementation. A pending promise can otherwise hide lost work.
    constexpr auto source=R"JS(
        function run() {
            const out=[[],[],[]];
            async function* fail(){ yield Promise.reject('bad'); }
            async function* end(){ return await 1; }
            const a=fail(), b=end(), c=end();
            const requests=[[a.next(),a.next(),a.throw(5),a.return(6)],
                [b.return(7),b.next()], [c.next(),c.next(),c.next(),c.next()]];
            requests.forEach((queue,i)=>queue.forEach((p,j)=>
                p.then(step=>out[i][j]=[step.done,step.value],error=>out[i][j]=['error',error])));
            return out;
        }
    )JS";
    const auto result=reference(Module{"","queue.js",source,nullptr,{}},{"run"},false);
    constexpr auto expected=R"JS([[["error","bad"],[true,null],["error",5],[true,6]],[[true,7],[true,null]],[[true,1],[true,null],[true,null],[true,null]]])JS";
    VERIFY(result.size()==1&&result[0]==expected);
    std::cout<<"Reference async generator queue completion passed\n";
}

void jobLifetime() {
    Context c;
    const auto enqueue=c.globalValue("queueMicrotask");
    auto post=[&](const Value &task){ c.invoke(enqueue,{},{task}); };
    auto job=c.function([](Context &,const Value &state,const Value &,const List &){
        state.ptr->store("done",Value(true));
        return Value{};
    },c.make());
    WeakObject pending=job.ptr;
    post(job);
    job={};
    c.collect();
    VERIFY(!pending.expired());
    const auto state=pending.lock()->parent;
    c.drainJobs();
    VERIFY(pending.expired()&&state.ptr->own("done")->value.truth());
    auto again=c.function([](Context &ctx,const Value &task,const Value &,const List &){
        return ctx.invoke(ctx.globalValue("queueMicrotask"),{},{task});
    },{});
    again.ptr->parent=again;
    post(again);
    bool limited=false;
    try { c.drainJobs(); }
    catch (const Limit &e) { limited=std::string_view(e.what())=="microtask budget exceeded"; }
    VERIFY(limited&&c.jobs.empty());
    c.begin();
    post(c.function([](Context &,const Value &,const Value &,const List &)->Value {
        fail("failed microtask");
    },{}));
    post(again);
    bool failed=false;
    try { c.drainJobs(); } catch (const Fault &) { failed=true; }
    VERIFY(failed&&c.jobs.empty());
    std::cout<<"Microtask roots, bounded recursive jobs and fault isolation passed\n";
}

void propertyIndex() {
    Properties fields;
    // All of these keys have the same length and initial. Cross the
    // index threshold and several resizes, then reinsert after erasure.
    for (int i=100;i<300;++i) fields.push_back({"q"+std::to_string(i),Value(double(i)),{},{}});
    fields.push_back({"",Value(-1.),{},{}});
    fields.push_back({"q100",Value(7.),{},{},false,true});
    VERIFY(fields.find("",false)->value.number==-1.);
    VERIFY(!fields.find("q999",false)&&!fields.find("q200",true));
    for (int i=100;i<300;++i) VERIFY(fields.find("q"+std::to_string(i),false)->value.number==i);
    fields.erase(fields.begin());
    VERIFY(!fields.find("q100",false)&&fields.find("q100",true)->value.number==7.);
    fields.push_back({"q100",Value(8.),{},{}});
    VERIFY(fields.find("q100",false)->value.number==8.);
    VERIFY(fields.find("q299",false)->value.number==299.);
    std::cout<<"Property collisions, private keys, resizing and replacement passed\n";
}

// These invariants concern reachability, which a script cannot reliably
// observe by waiting a particular number of frames for collection.
void lifetime() {
    WeakObject escaped, abandoned;
    {
        // Cascading destruction must not use one stack frame per owner.
        Context c;
        auto root=c.make();
        WeakObject tail=root.ptr;
        for (unsigned i=0;i<65536;++i) {
            auto node=c.make();
            node.ptr->parent=std::move(root);
            root=std::move(node);
        }
        VERIFY(!tail.expired());
        root={};
        VERIFY(tail.expired());
        c.collect();
    }
    {
        // Storing a closure in a parent that supplies only immutable
        // captures must not retain all the other locals until collection.
        Context c;
        auto frame=c.scope({},3);
        slot(frame,0,2)=c.make();
        WeakObject parent=frame.ptr, captured=slot(frame,0,2).ptr;
        auto read=[](Context &,const Value &scope,const Value &,const List &) {
            return slot(scope,0,2);
        };
        auto fn=captureConstants(c.function(read,frame,"read",0,Flavor::Method),{2});
        slot(frame,0,0)=fn;
        frame={};
        VERIFY(parent.expired()&&!captured.expired());
        c.collect();
        VERIFY(c.invoke(fn,{},{}).ptr==captured.lock());
        fn={};
        VERIFY(captured.expired());
        std::cout<<"Constant capture released its parent and retained the live value\n";
    }
    {
        // Ordinary sweeps must discover external stack roots left out
        // of the host hint, including an edge back into a known root.
        Context c;
        auto instance=c.make(),other=c.make(),discard=c.make();
        instance.ptr->store("child",c.make());
        instance.ptr->parent=instance;
        other.ptr->items={instance,other};
        discard.ptr->items={discard,other};
        WeakObject kept=instance.ptr,stack=other.ptr,dead=discard.ptr;
        c.host=&instance;
        c.hostRoots=[](void *host,Context::StrongRoots &roots) {
            roots.mark(*static_cast<Value *>(host));
        };
        discard={};
        c.collect();
        VERIFY(dead.expired()&&!kept.expired()&&!stack.expired());
        VERIFY(same(other.ptr->items[0],instance)&&same(other.ptr->items[1],other));
        other={};
        c.collect();
        VERIFY(stack.expired()&&!kept.expired());
        instance={};
        c.collect();
        VERIFY(kept.expired());
        std::cout<<"Host and stack roots preserved, detached cycles collected\n";
    }
    {
        // The engine can hold a value while the owning context tears down.
        // An expired weak observer must not follow a recycled address.
        Value survivor;
        {
            Context c;
            survivor=c.make();
            auto old=c.make();
            escaped=survivor.ptr;
            abandoned=old.ptr;
            old={};
            for (int i=0;i<8192;++i) c.make();
            VERIFY(abandoned.expired()&&!abandoned.lock());
            VERIFY(!escaped.expired()&&escaped.lock()==survivor.ptr);
            c.collect();
        }
        VERIFY(escaped.lock()==survivor.ptr);
        survivor={};
        VERIFY(escaped.expired()&&!escaped.lock());
    }
    {
        Context c;
        auto construct=[&](const std::string &s,List a=List{}){
            return c.create({{c.globalValue(s),{}},a});
        };
        auto method=[&](const Value &v,const std::string &s,List a=List{}){
            return c.invoke(c.get({v,Value(s)}),v,a);
        };
        {
            const auto seen=c.array();
            auto cleanup=c.function([](Context &,const Value &log,const Value &receiver,const List &args) {
                if (!receiver.none()||args.size()!=1) fail("invalid finalizer arguments");
                log.ptr->items.push_back(args[0]);
                return Value{};
            },seen);
            auto registry=construct("FinalizationRegistry",{cleanup});
            auto held=c.make(), target=c.make(), token=c.make();
            target.ptr->store("cycle",target);
            held.ptr->store("indirect",target);
            const WeakObject watched=target.ptr, saved=held.ptr, cancel=token.ptr;
            method(registry,"register",{target,held,token});
            method(registry,"register",{target,Value(2.)});
            target=token={};
            c.collect();
            // The holding is a strong edge and can itself keep the target alive.
            VERIFY(cancel.expired()&&!watched.expired()&&c.jobs.empty());
            held.ptr->store("indirect",{});
            held={};
            c.collect();
            VERIFY(watched.expired()&&!saved.expired()&&c.jobs.size()==2&&seen.ptr->items.empty());
            c.collect();
            VERIFY(c.jobs.size()==2&&!saved.expired());
            c.drainJobs();
            VERIFY(seen.ptr->items.size()==2&&seen.ptr->items[0].ptr==saved.lock());
            VERIFY(seen.ptr->items[1].number==2.);
            seen.ptr->items.clear();
            c.collect();
            VERIFY(saved.expired()&&c.jobs.empty());

            auto targetSymbol=c.invoke(c.globalValue("Symbol"),{},{Value("local")});
            method(registry,"register",{targetSymbol,Value{}});
            c.collect();
            VERIFY(c.jobs.empty());
            targetSymbol={};
            c.collect();
            VERIFY(c.jobs.size()==1);
            c.drainJobs();
            VERIFY(seen.ptr->items.size()==1&&seen.ptr->items[0].none());
            auto doomed=construct("FinalizationRegistry",{cleanup});
            doomed.ptr->store("loop",doomed);
            method(doomed,"register",{c.make(),Value(3.)});
            doomed={};
            c.collect();
            VERIFY(c.jobs.empty());
            std::cout<<"Registry reachability, tokens, deferred cleanup and exactly-once delivery passed\n";
        }
        // Callable identity belongs to the target even after revocation.
        // A sweep must not classify proxies using their incoming edge count.
        auto plain=construct("Proxy",{c.make(),c.make()});
        auto holderForProxy=c.make();
        holderForProxy.ptr->store("item",plain);
        auto fun=construct("Proxy",{c.globalValue("String"),c.make()});
        auto pair=method(c.globalValue("Proxy"),"revocable",{fun,c.make()});
        auto revoked=c.get({pair,Value("proxy")});
        method(pair,"revoke");
        VERIFY(!callable(plain)&&callable(fun)&&callable(revoked));
        c.collect();
        VERIFY(!callable(plain)&&callable(fun)&&callable(revoked));
        VERIFY(c.invoke(fun,{}, {Value(7.)}).text()=="7");
        bool threw=false;
        try { c.invoke(revoked,{},{}); } catch (const Fault &) { threw=true; }
        VERIFY(threw);
        auto map=construct("WeakMap");
        auto other=construct("WeakMap");
        auto key=c.make(),next=c.make(),end=c.make();
        end.ptr->store("back",key);
        method(map,"set",{key,next});
        method(other,"set",{next,end});
        WeakObject ka=key.ptr,kb=next.ptr,kc=end.ptr;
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
        std::vector<WeakObject> discarded;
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

// The host harness compiles a batch through the export emitter. Only
// this explicit validation mode loads its just-built, owner-only file.
// Each case gets a fresh native Context and a fresh reference runtime.
void generatedBatch() {
    struct stat info{};
    require(fstat(3,&info)==0&&S_ISREG(info.st_mode)&&info.st_uid==geteuid()&&
        !(info.st_mode&0077),"expected private generated batch on fd 3");
    auto *handle=dlopen("/proc/self/fd/3",RTLD_NOW|RTLD_LOCAL);
    if (!handle) throw std::runtime_error(dlerror());
    auto batch=reinterpret_cast<const std::vector<Module> &(*)()>(dlsym(handle,"generatedCases"));
    require(batch,"missing generated case entry");
    const auto &modules=batch();
    require(!modules.empty()&&modules.size()<=256,"invalid generated batch size");
    for (const auto &module:modules) {
        require(module.imports.empty(),"generated tests must be self-contained");
        compare(module,{"run"},false,true);
    }
    dlclose(handle);
}
} // namespace

int main(int argc,char **argv) {
    const bool surface=argc==2&&std::string_view(argv[1])=="--surface";
    const bool generated=argc==2&&std::string_view(argv[1])=="--generated";
    if (argc!=1&&!surface&&!generated) return 2;
    const auto groups=compiledExamples();
    const auto &modules=JudasCompiled::projectModules();
    std::string_view location="lifetime";
    try {
        if (generated) { generatedBatch(); return 0; }
        if (!surface) { mapPolicy(); lifetime(); patternLimits(); propertyIndex(); jobLifetime(); referenceQueue(); }
        require(groups.size()==modules.size(),"module count mismatch");
        size_t count=0,failed=0,imports=0,contracts=0;
        for (size_t index=0;index<modules.size();++index) {
            const auto &module=modules[index];
            const auto start=module.path.find_last_of('/');
            if (surface!=(module.path.substr(start+1)=="CompiledSurface.js")) continue;
            if (groups[index].empty()) continue;
            if (!module.imports.empty()) { ++imports;continue; }
            location=module.path;
            failed+=compare(module,groups[index],surface,false,&contracts);
            count+=groups[index].size();
        }
        require(count!=0,"no checks ran");
        if (surface) return count==1?0:1;
        require(contracts==migrationContractCount(),"incomplete migration contract coverage");
        if (failed) { std::cerr<<"FAIL "<<failed<<" differences\n"; return 1; }
        std::cout<<"PASS "<<(count-contracts)<<" independent functions matched QuickJS. "
                 <<contracts<<" distinct migration contracts passed. "
                 <<imports<<" modules with imports require the player.\n";
    } catch (const JudasCompiled::Fault &fault) {
        std::cerr<<"FAIL "<<location<<" "<<(fault.category?fault.category:"uncaught")<<" "<<fault.value.str()<<'\n';
        return 1;
    } catch (const std::exception &error) {
        std::cerr<<"FAIL "<<location<<" "<<error.what()<<'\n';
        return 1;
    }
}
