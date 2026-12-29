// Compare emitted C++ with recorded observations. Generated cases are
// evaluated independently by the driver in a separate process.
#include "scripting/compiled/Values.h"
#include "scripting/compiled/Numeric.h"
#include <iostream>
#include <cstdlib>
#include <ctime>
#include <dlfcn.h>
#include <sys/stat.h>
#include <unistd.h>
#include <stdexcept>

std::vector<std::vector<std::string>> compiledExamples();
size_t migrationContractCount();
std::vector<std::vector<std::string>> compiledExpectations();
std::vector<std::vector<std::string>> calendarExpectations();

namespace {
using namespace JudasCompiled;
using Names=std::vector<std::string>;

void require(bool ok,const std::string &reason) {
    if (!ok) throw std::runtime_error(reason);
}

// Only the standalone test binary changes its calendar. Generated batches
// stay in the same time zone as their independent reference process.
void calendarZone(const char *zone) {
    require(setenv("TZ", zone, 1)==0,"cannot set calendar test zone");
    tzset();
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

size_t compare(const Module &module,const Names &names,bool surface,const Names &expected={}) {
    const bool generated=expected.empty();
    require(generated||expected.size()==names.size(),"missing recorded observation");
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
        // recorded values. The player replay covers real concurrent dispatch.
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
                std::cout<<"<uncaught native fault>"<<'\n';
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
            std::cout<<(actual.type==Tag::String?actual.text():"<no JSON>")<<'\n';
        } else if (surface) {
            require(actual.type==Tag::String,"invalid compiled surface");
            std::cout<<"{\"reference\":"<<expected[i]<<",\"compiled\":"<<actual.text()<<"}\n";
        } else if (actual.type!=Tag::String||actual.text()!=expected[i]) {
            std::cerr<<"FAIL "<<module.path<<" "<<names[i]<<"\n  compiled "<<actual.text()
                     <<"\n  expected "<<expected[i]<<'\n';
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
    const auto after=c.get({c.globalValue("queueAsyncTask"),Value("after")});
    auto repeat=c.function([](Context &ctx,const Value &task,const Value &,const List &){
        return ctx.invoke(ctx.get({ctx.globalValue("queueAsyncTask"),Value("after")}),{},{task});
    },{},"repeat",0,Flavor::Normal);
    repeat.ptr->parent=repeat;
    c.begin();
    c.invoke(after,{},{repeat});
    limited=false;
    try { c.drainJobs(); }
    catch (const Limit &e) { limited=std::string_view(e.what())=="microtask budget exceeded"; }
    VERIFY(limited&&c.jobs.empty());
    c.begin();
    auto setup=c.function([](Context &,const Value &state,const Value &,const List &){
        state.ptr->store("ready",Value(true));
        return Value{};
    },c.make(),"setup",0,Flavor::Normal);
    WeakObject retained=setup.ptr;
    c.invoke(after,{},{setup});
    setup={};
    c.collect();
    VERIFY(!retained.expired());
    const auto result=retained.lock()->parent;
    c.drainJobs();
    VERIFY(retained.expired()&&result.ptr->own("ready")->value.truth());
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
        Context c;
        auto record=c.make(), child=c.make();
        WeakObject old=record.ptr, nested=child.ptr;
        record.ptr->store("id",std::move(child));
        record.ptr->own("id")->playLocked=true;
        record.ptr->frozen=true;
        record.ptr->extensible=false;
        record.ptr->prototype={};
        auto *address=record.ptr.get();
        auto retained=record;
        record={};
        VERIFY(old.lock()==retained.ptr&&!nested.expired());
        auto other=c.make();
        VERIFY(other.ptr.get()!=address);
        retained={};
        VERIFY(old.expired()&&nested.expired());
        auto fresh=c.make();
        VERIFY(fresh.ptr.get()==address&&!old.lock());
        VERIFY(fresh.ptr->properties.empty()&&fresh.ptr->prototype.ptr==c.objectProto.ptr);
        VERIFY(!fresh.ptr->frozen&&fresh.ptr->extensible);
        fresh.ptr->store("id",Value("new"));
        VERIFY(!fresh.ptr->own("id")->playLocked&&fresh.ptr->own("id")->value.text()=="new");
        WeakObject current=fresh.ptr;
        c.collect();
        VERIFY(current.lock()==fresh.ptr&&!old.lock());
    }
    {
        // Drain beyond the spare limit through property edges, then reuse
        // storage with many simultaneous distinct owners.
        Context c;
        auto root=c.make();
        WeakObject first=root.ptr;
        for (unsigned i=0;i<1024;++i) {
            auto next=c.make();
            next.ptr->store("prev",std::move(root));
            root=std::move(next);
        }
        root={};
        VERIFY(first.expired());
        List records;
        for (unsigned i=0;i<1024;++i) {
            auto v=c.make();
            VERIFY(!v.ptr->own("prev"));
            v.ptr->store("n",Value(double(i)));
            records.push_back(std::move(v));
        }
        for (unsigned i=0;i<records.size();++i)
            VERIFY(records[i].ptr->own("n")->value.number==i);
    }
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
        compare(module,{"run"},false);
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
        if (!surface) calendarZone("Europe/London");
        if (!surface) { mapPolicy(); lifetime(); patternLimits(); propertyIndex(); jobLifetime(); }
        require(groups.size()==modules.size(),"module count mismatch");
        const auto expected=compiledExpectations();
        require(expected.size()==modules.size(),"recorded module count mismatch");
        size_t count=0,failed=0,imports=0;
        for (size_t index=0;index<modules.size();++index) {
            const auto &module=modules[index];
            const auto start=module.path.find_last_of('/');
            if (surface!=(module.path.substr(start+1)=="CompiledSurface.js")) continue;
            if (groups[index].empty()) continue;
            if (!module.imports.empty()) { ++imports;continue; }
            location=module.path;
            require(!expected[index].empty(),"no recorded answers for "+std::string(module.path));
            failed+=compare(module,groups[index],surface,expected[index]);
            if (module.path.substr(start+1)=="dates.js") {
                for (const auto &row:calendarExpectations()) {
                    require(row.size()==groups[index].size()+1,"invalid recorded calendar");
                    calendarZone(row.front().c_str());
                    const auto differences=compare(module,groups[index],false,Names(row.begin()+1,row.end()));
                    if (differences) std::cerr<<"calendar zone "<<row.front()<<'\n';
                    failed+=differences;
                }
                calendarZone("Europe/London");
            }
            count+=groups[index].size();
        }
        require(count!=0,"no checks ran");
        if (surface) return count==1&&!failed?0:1;

        if (failed) { std::cerr<<"FAIL "<<failed<<" differences\n"; return 1; }
        std::cout<<"PASS "<<count<<" independent functions matched recorded expectations including "
                 <<migrationContractCount()<<" migration contracts. "
                 <<imports<<" modules with imports require the player.\n";
    } catch (const JudasCompiled::Fault &fault) {
        std::cerr<<"FAIL "<<location<<" "<<(fault.category?fault.category:"uncaught")<<" "<<fault.value.str()<<'\n';
        return 1;
    } catch (const std::exception &error) {
        std::cerr<<"FAIL "<<location<<" "<<error.what()<<'\n';
        return 1;
    }
}
