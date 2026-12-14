#include "Generators.h"
#include <algorithm>

namespace JudasCompiled {
namespace {
using V=Value;
// Labels and try ranges come from the build-time TypeScript pass. A suspended
// activation owns only traced graph edges, never a C++ stack or continuation.
enum class Action { Next=0, Raise=1, Return=2, Jump=3, Yield=4, Delegate=5, Failure=6, EndFinally=7 };
enum StateSlot { Receiver, Body, Input, Throwing, Delegate, Advance, Pending, SlotCount };
enum Phase : size_t { Initial, Suspended, Executing, Completed };

V result(Context &c,V value,bool done) {
    auto out=c.make();
    out.ptr->store("value",std::move(value));
    out.ptr->store("done",V(done));
    return out;
}
V create(Context &c,const V &receiver,const V &body) {
    if (!callable(body)) fail("missing generator body");
    auto g=c.make(Kind::Generator);
    // The compiler's private resume helper is called directly by the
    // generator. Consult its current prototype on every new activation.
    const auto *fn=c.depth>=2?c.calling[c.depth-2]:nullptr;
    if (!fn||!fn->ptr||fn->ptr->flavor!=Flavor::Generator) throw Limit("missing generator function");
    const auto &proto=fn->ptr->own("prototype")->value;
    g.ptr->prototype=proto.ptr?proto:c.builtin("generator.generator").ptr->backing;
    auto frame=c.make();
    g.ptr->backing=frame;
    frame.ptr->items.resize(SlotCount);
    frame.ptr->items[Receiver]=receiver;
    frame.ptr->items[Body]=body;
    frame.ptr->items[Pending]=c.array();
    frame.ptr->store("label",V(0.));
    frame.ptr->store("trys",c.array());
    frame.ptr->store("sent",c.builtin("generator.sent"));
    return g;
}
struct Operation {
    Action code;
    V value;
};
Operation decode(const V &instruction) {
    if (!instruction.kind(Kind::Array)) throw Limit("invalid generated instruction");
    auto code=arg(instruction.ptr->items,0);
    if (code.type!=Tag::Number||!(code.number>=0&&code.number<=7&&code.number==std::trunc(code.number)))
        throw Limit("invalid generated action");
    return {Action(int(code.number)),arg(instruction.ptr->items,1)};
}
V execute(Context &c,const V &frame,Operation op) {
    auto &slots=frame.ptr->items;
    auto &pending=slots[Pending].ptr->items;
    auto &handlers=frame.ptr->own("trys")->value.ptr->items;
    auto &label=frame.ptr->own("label")->value;
    for (;;) {
        c.step();
        if (slots[Delegate].ptr) {
            auto target=slots[Delegate];
            try {
                const auto key=op.code==Action::Return?"return":"throw";
                V fn;
                if (op.code==Action::Next) fn=slots[Advance];
                else fn=c.get({target,V(key)});
                if (op.code==Action::Raise&&fn.empty()) {
                    auto close=c.get({target,V("return")});
                    if (!close.empty()&&!c.invoke(close,target,{}).ptr) fail("invalid delegated return");
                    fail("delegated iterator has no throw method");
                }
                if (op.code!=Action::Return||!fn.empty()) {
                    auto record=c.invoke(fn,target,{op.value});
                    if (!record.ptr) fail("invalid delegated iterator result");
                    if (!c.get({record,V("done")}).truth()) return record;
                    op.value=c.get({record,V("value")});
                    if (op.code!=Action::Return) op.code=Action::Next;
                }
            } catch (const Fault &fault) { op={Action::Failure,c.caught(fault)}; }
            slots[Delegate]=slots[Advance]={};
        }
        if (op.code==Action::Yield) {
            label=V(label.num()+1);
            return result(c,op.value,false);
        }
        if (op.code==Action::Delegate) {
            label=V(label.num()+1);
            try {
                slots[Advance]=c.get({op.value,V("next")});
                slots[Delegate]=op.value;
                op={Action::Next,{}};
            } catch (const Fault &fault) { op={Action::Failure,c.caught(fault)}; }
            continue;
        }
        if (op.code==Action::EndFinally) {
            if (handlers.empty()||pending.empty()) throw Limit("missing generator completion");
            handlers.pop_back();
            op=decode(pending.back());
            pending.pop_back();
            continue;
        }
        if (op.code==Action::Jump||op.code==Action::Return||op.code==Action::Failure) {
            // A jump wholly inside this protected range must not enter
            // finally. A resume from yield can carry a pending return.
            if (handlers.empty()) {
                if (op.code==Action::Failure) throw Fault{op.value};
                if (op.code==Action::Return) return result(c,op.value,true);
                label=op.value;
            } else {
                auto &range=handlers.back().ptr->items;
                const double here=label.num();
                const bool jump=op.code==Action::Jump&&op.value.num()>arg(range,0).num()&&
                                op.value.num()<arg(range,3).num();
                if (jump) label=op.value;
                else if (op.code==Action::Failure&&here<arg(range,1).num()) label=arg(range,1);
                else if (here<arg(range,2).num()) {
                    pending.push_back(c.array({V(double(int(op.code))),op.value}));
                    label=arg(range,2);
                } else {
                    if (!arg(range,2).none()&&!pending.empty()) pending.pop_back();
                    handlers.pop_back();
                    continue;
                }
            }
            op.code=Action::Next;
        }
        slots[Input]=op.value;
        slots[Throwing]=V(op.code==Action::Raise);
        try { op=decode(c.invoke(slots[Body],slots[Receiver],{frame})); }
        catch (const Fault &fault) { op={Action::Failure,c.caught(fault)}; }
    }
}

V resume(Context &c,const V &g,Action action,const V &value) {
    if (!g.kind(Kind::Generator)) fail("invalid generator receiver");
    auto &phase=g.ptr->count;
    if (phase==Executing) fail("generator already executing");
    if (phase==Completed||(phase==Initial&&action!=Action::Next)) {
        phase=Completed;
        g.ptr->backing={};
        if (action==Action::Raise) throw Fault{value};
        return result(c,action==Action::Return?value:V{},true);
    }
    const auto initial=phase==Initial;
    phase=Executing;
    try {
        auto out=execute(c,g.ptr->backing,{action,initial?V{}:value});
        // A delegated result can be an accessor object. The decision to
        // suspend was already made when consumed, so never read it twice.
        if (g.ptr->backing.ptr->items[Delegate].ptr||!c.get({out,V("done")}).truth()) phase=Suspended;
        else { phase=Completed; g.ptr->backing={}; }
        return out;
    } catch (...) {
        phase=Completed;
        g.ptr->backing={};
        throw;
    }
}
} // namespace

void installGeneratorFunction(Context &c,const V &fn) {
    // The two intrinsic prototypes are shared across the context. Every
    // declaration gets a distinct object between instances and the
    // shared iteration methods, even for generator methods on a class.
    const bool async=fn.ptr->flavor==Flavor::AsyncGenerator;
    auto &proto=c.builtin(async?"generator.asyncGenerator":"generator.generator").ptr->backing;
    auto ctor=c.builtin(async?"AsyncGeneratorFunction":"GeneratorFunction");
    if (!proto.ptr) {
        auto family=c.make();
        family.ptr->prototype=c.functionProto;
        ctor.ptr->prototype=c.builtin("Function");
        ctor.ptr->constructor=true;
        ctor.ptr->store("prototype",family,false);
        ctor.ptr->own("prototype")->configurable=ctor.ptr->own("prototype")->writable=false;
        if (async) {
            auto stream=c.get({c.standard,V("AsyncSequence")});
            proto=c.get({stream,V("prototype")});
        } else {
            proto=c.make();
            proto.ptr->prototype=c.get({c.globalValue("Iterator"),V("prototype")});
            for (auto key:{"next","return","throw"})
                proto.ptr->store(key,c.builtin(std::string("generator.")+key),false);
        }
        auto readonly=[](const V &target,const std::string &key,const V &value) {
            target.ptr->store(key,value,false);
            target.ptr->own(key)->writable=false;
        };
        readonly(proto,"constructor",family);
        readonly(proto,c.tagKey,V(async?"AsyncGenerator":"Generator"));
        readonly(family,"constructor",ctor);
        readonly(family,"prototype",proto);
        readonly(family,c.tagKey,V(async?"AsyncGeneratorFunction":"GeneratorFunction"));
    }
    fn.ptr->prototype=ctor.ptr->own("prototype")->value;
    auto own=c.make();
    own.ptr->prototype=proto;
    fn.ptr->store("prototype",own,false);
    fn.ptr->own("prototype")->configurable=false;
}

V generatorMethod(Context &c,const std::string &name,const V &self,const List &args) {
    const auto first=arg(args,0),second=arg(args,1);
    if (name=="generator.generator") return create(c,first,second);
    if (name=="generator.propertyKey") return c.propertyKey(c.keyOf(first));
    if (name=="generator.superKey") {
        // The receiver is kept by the computed reference itself. Preserve
        // the chosen base and converted key even across a yield on the RHS.
        auto key=c.keyOf(first);
        auto state=c.make(Kind::Scope);
        state.type=Tag::SuperKey;
        state.ptr->name=std::move(key);
        state.ptr->parent=c.prototypeOf(second);
        return state;
    }
    if (name=="generator.sent") {
        if (!self.ptr||self.ptr->items.size()!=SlotCount) fail("invalid generator frame");
        if (self.ptr->items[Throwing].truth()) throw Fault{self.ptr->items[Input]};
        return self.ptr->items[Input];
    }
    if (name=="generator.asyncGenerator") {
        const auto *fn=c.depth>=2?c.calling[c.depth-2]:nullptr;
        if (!fn||!fn->ptr||fn->ptr->flavor!=Flavor::AsyncGenerator)
            throw Limit("missing async generator function");
        auto proto=fn->ptr->own("prototype")->value;
        auto stream=c.invoke(c.get({c.standard,V("asyncGenerator")}),{},args);
        if (proto.ptr) stream.ptr->prototype=proto;
        return stream;
    }
    if (name=="generator.await")
        return c.invoke(c.get({c.standard,V("suspendValue")}),{},args);
    if (name=="generator.asyncDelegator"||name=="generator.asyncValues"||name=="generator.awaiter"||
        name=="generator.addDisposableResource"||name=="generator.disposeResources")
        return c.invoke(c.get({c.standard,V(name.substr(10))}),{},args);
    if (name=="generator.values") {
        auto it=c.iterator(first);
        return it.ptr->name=="external"?it.ptr->backing:it;
    }
    if (name=="generator.read") {
        auto it=c.iterator(first);
        IteratorScope close{c,it};
        List out;
        V v;
        while ((second.none()||out.size()<second.num())&&c.advance(it,v)) {
            c.step();
            if (out.size()>=Context::maxArray) throw Limit("generator pattern too large");
            out.push_back(v);
        }
        return c.array(std::move(out));
    }
    if (name=="generator.spreadArray") {
        auto left=c.arrayLike(first);
        auto right=c.arrayLike(second);
        left.insert(left.end(),right.begin(),right.end());
        return c.array(std::move(left));
    }
    if (name=="generator.rest") return c.omit(first,c.arrayLike(second));
    if (name=="generator.assign") return c.objectMethod("Object.assign",{},args);
    if (name=="generator.next") return resume(c,self,Action::Next,first);
    if (name=="generator.return") return resume(c,self,Action::Return,first);
    if (name=="generator.throw") return resume(c,self,Action::Raise,first);
    throw Limit("unknown generator helper");
}
} // namespace JudasCompiled
