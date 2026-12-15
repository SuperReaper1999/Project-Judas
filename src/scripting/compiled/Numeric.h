#pragma once
// Guards for closed numeric functions in the export emitter. No user code,
// observable writes or allocations on the JS heap occur until commit.
#include "ArrayGuards.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <limits>

namespace JudasCompiled {
// Braced pairs keep JS evaluation order even when both sides have effects.
// A miss passes those same values on for ordinary coercion and exceptions.
template<Op op> inline Value numberPair(Context &c,Pair p) {
    if (p.left.type==Tag::Number&&p.right.type==Tag::Number) {
        const double x=p.left.number,y=p.right.number;
        if constexpr (op==Op::Add) return Value(x+y);
        if constexpr (op==Op::Sub) return Value(x-y);
        if constexpr (op==Op::Mul) return Value(x*y);
        if constexpr (op==Op::Div) return Value(x/y);
        if constexpr (op==Op::Less) return Value(x<y);
        if constexpr (op==Op::Le) return Value(x<=y);
        if constexpr (op==Op::Greater) return Value(x>y);
        if constexpr (op==Op::Ge) return Value(x>=y);
        if constexpr (op==Op::Strict||op==Op::Loose) return Value(x==y);
        if constexpr (op==Op::StrictNe||op==Op::Ne) return Value(x!=y);
    }
    return c.binary(op,std::move(p));
}

inline Value readElement(Context &c,const Ref &r,bool safe) {
    if (r.receiver.kind(Kind::Array)&&r.key.type==Tag::Number) {
        const double i=r.key.number;
        const auto &items=r.receiver.ptr->items;
        if (i>=0&&i<items.size()&&i==std::trunc(i)&&items[size_t(i)].type!=Tag::Hole)
            return items[size_t(i)];
    }
    return c.get(r,safe);
}

struct NumericMiss {};

// The identity guard excludes proxies and calls through rebound names.
// Intermediates stay as numbers. Only the escaping result needs a record.
inline bool helperCode(const Value &v,Code expected) {
    return v.kind(Kind::Function)&&v.ptr->code==expected;
}
struct NumericMember { const char *name; double value; };
inline Value numericRecord(Context &c,std::initializer_list<NumericMember> fields) {
    auto out=c.make();
    auto &props=out.ptr->properties;
    props.reserve(fields.size());
    for (auto f:fields) props.push_back({f.name,Value(f.value),{},{}});
    return out;
}

inline bool intrinsicMath(const Context &c,std::string_view name) {
    auto *math=c.global.ptr->own("Math");
    if (!math||math->accessor||!math->value.kind(Kind::Plain)) return false;
    const auto *field=math->value.ptr->own(name.substr(5));
    return field&&!field->accessor&&field->value.kind(Kind::Function)&&field->value.ptr->builtin==name;
}

// Keep the actual loop and call charges. If the budget would run out,
// replay the ordinary emitted body so its prior writes and stop site survive.
struct NumericBudget {
    size_t left;
    explicit NumericBudget(const Context &c) : left(c.limit-c.ticks) {}
    void step() {
        if (!left) throw NumericMiss{};
        --left;
    }
    void commit(Context &c) const { c.ticks=c.limit-left; }
};

inline double numericValue(const Value &value) {
    if (value.type!=Tag::Number) throw NumericMiss{};
    return value.number;
}
// Spread reads all enumerable properties, including symbols and keys
// that are later overwritten. A getter anywhere requires the normal
// path, even when its value is never used by the arithmetic.
inline void guardNumericSpread(const Value &value) {
    if (!value.kind(Kind::Plain)) throw NumericMiss{};
    for (const auto &p:value.ptr->properties)
        if (p.visible&&!p.restricted&&p.accessor) throw NumericMiss{};
}
inline const Value &numericField(const Value &value,std::string_view key,bool copied=false) {
    if (value.kind(Kind::Plain)) {
        auto *p=value.ptr->own(key);
        if (p&&!p->accessor&&(!copied||p->visible)) return p->value;
    }
    throw NumericMiss{};
}
inline double numericIndex(const Value &value,double i) {
    if (!value.kind(Kind::Array)||!(i>=0&&i<value.ptr->items.size()&&i==std::trunc(i))) throw NumericMiss{};
    return numericValue(value.ptr->items[size_t(i)]);
}
inline double numericIndex(std::initializer_list<double> items,double i) {
    if (!(i>=0&&i<items.size()&&i==std::trunc(i))) throw NumericMiss{};
    return items.begin()[size_t(i)];
}

inline double numericExtremum(double a,double b,bool maximum) {
    if (std::isnan(b)||(maximum?b>a:b<a)||(b==0&&a==0&&std::signbit(b)!=maximum)) return b;
    return a;
}

// Bound only while the owning thread dispatches fixed updates. Standalone
// value tests and non-game hosts keep the serial implementation.
struct MapDispatch {
    using Run = size_t (*)(void *, unsigned, size_t, const std::function<void(size_t)> &);
    void *pool = nullptr;
    unsigned (*lanes)(void *) = nullptr;
    Run run = nullptr;
    bool force = false, trace = false, serial = false;
};
inline thread_local MapDispatch mapDispatch;

// One policy per generated lambda and size band. Sample actual calls, never
// replay a script for timing. Cold, cheap and inconclusive sites stay serial.
struct MapPolicy {
    using Clock = std::chrono::steady_clock;
    long long serial[5]{}, parallel[5]{};
    unsigned samples=0, remaining=0;
    bool preferred=false;

    bool request() const {
        return remaining ? preferred : samples>=5;
    }
    static long long median(long long (&values)[5]) {
        std::sort(values,values+5);
        return values[2];
    }
    void record(long long ns,bool ran) {
        if (remaining) {
            // A sustained change in cost or worker availability warrants
            // another serial baseline before using helpers again.
            if (preferred&&(!ran||ns>serial[2]*2)) remaining=std::min(remaining,8u);
            --remaining;
            return;
        }
        if (samples<5) {
            serial[samples++]=ns;
            if (samples<5||median(serial)>=45000) return;
            preferred=false;
        } else {
            if (ran) {
                parallel[samples++-5]=ns;
                if (samples<10) return;
                preferred=median(parallel)*100<=serial[2]*85;
            } else preferred=false;
        }
        samples=0;
        remaining=240;
    }
};

// Only index-local operations on guarded, non-shared typed views enter here.
// The owner waits before touching staged writes and folds in source order.
template<class F,class Fold>
inline void numericRows(NumericBudget &budget,size_t count,F row,Fold fold,
                        MapPolicy::Clock::time_point begin={}) {
    const auto dispatch=mapDispatch;
    const bool eligible=dispatch.run&&count>=1024&&count<=8192&&count<=budget.left/2;
    static thread_local MapPolicy bands[4];
    auto &policy=bands[(count>=2048)+(count>=4096)+(count>=8192)];
    const auto start=begin!=MapPolicy::Clock::time_point{}?begin:
        eligible?MapPolicy::Clock::now():MapPolicy::Clock::time_point{};
    const unsigned lanes=eligible&&!dispatch.serial&&(dispatch.force||policy.request())
        ? dispatch.lanes(dispatch.pool) : 0;
    size_t workers=0;
    if (lanes>1) {
        struct Result { double value; size_t steps; };
        std::vector<Result> results(count);
        workers=dispatch.run(dispatch.pool,lanes,count,[&](size_t i) {
            NumericBudget local=budget;
            try {
                const double x=row(local,double(i));
                results[i]={x,budget.left-local.left};
            } catch (const NumericMiss &) {
                results[i]={0,std::numeric_limits<size_t>::max()};
            }
        });
        for (const auto &r:results) {
            budget.step(); // length getter
            budget.step(); // loop
            if (r.steps>budget.left) throw NumericMiss{};
            budget.left-=r.steps;
            fold(r.value);
        }
    } else {
        for (size_t i=0;i<count;++i) {
            budget.step();
            budget.step();
            fold(row(budget,double(i)));
        }
    }
    budget.step(); // final length getter
    if (eligible) {
        const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(MapPolicy::Clock::now()-start).count();
        if (!dispatch.force&&!dispatch.serial) policy.record(ns,workers!=0);
        if (dispatch.trace)
            std::fprintf(stderr,"[JudasJS loop] rows=%zu workers=%zu ns=%lld preferred=%d\n",
                         count,workers,static_cast<long long>(ns),int(policy.preferred));
    }
}

enum class NumericFold { hypot, min, max };
inline void guardNumericMap(const Context &c,const Value &input) {
    if (c.depth+2>=Context::maxDepth||!intrinsicArraySpecies(c,input)||
        input.ptr->own("map")||input.ptr->indexed||c.arrayProto.ptr->indexed||c.objectProto.ptr->indexed)
        throw NumericMiss{};
    auto *map=c.arrayProto.ptr->own("map");
    if (!map||map->accessor||!map->value.kind(Kind::Function)||map->value.ptr->builtin!="array.map"||
        !c.defaultArrayIterator()) throw NumericMiss{};
}

using VelocityWrite=bool (*)(void *,const Value &,const Value &);
inline thread_local VelocityWrite writeVelocityBatch=nullptr;
inline bool velocityBatch(Context &c,const Value &list,const Value &value) {
    if (!writeVelocityBatch||!list.kind(Kind::Array)||list.ptr->prototype.ptr!=c.arrayProto.ptr||
        list.ptr->indexed||list.ptr->own(c.iteratorKey)||!c.defaultArrayIterator()||
        c.arrayProto.ptr->indexed||c.objectProto.ptr->indexed||c.depth+3>Context::maxDepth) return false;
    const auto *bridge=c.standard.ptr->own("__judas");
    if (!bridge||bridge->accessor||!bridge->value.kind(Kind::Function)||
        bridge->value.ptr->builtin!="__judas") return false;
    const auto count=list.ptr->items.size();
    // Loop, setter, call helper and native dispatch.
    if (count<2||count>256||count>(c.limit-c.ticks)/4||!writeVelocityBatch(c.host,list,value)) return false;
    c.ticks+=4*count;
    if (mapDispatch.trace) std::fprintf(stderr,"[JudasJS velocity] rows=%zu\n",count);
    return true;
}

// The host validates the standard Entity getter and resolves live positions
// synchronously. Only these three numbers cross the worker boundary.
struct PositionSample { double x,y,z; };
using PositionRead=bool (*)(void *,const Value &,PositionSample &);
inline thread_local PositionRead positionRead=nullptr;

template<class F> double positionMap(const Context &c,NumericBudget &budget,const Value &input,
                                    NumericFold fold,size_t reads,F transform) {
    if (!positionRead||c.depth+5>=Context::maxDepth) throw NumericMiss{};
    const auto *bridge=c.standard.ptr->own("__judas");
    if (!bridge||bridge->accessor||!bridge->value.kind(Kind::Function)||
        bridge->value.ptr->builtin!="__judas") throw NumericMiss{};
    guardNumericMap(c,input);
    const auto &items=input.ptr->items;
    if (items.empty()||items.size()>8192) throw NumericMiss{};
    const auto start=MapPolicy::Clock::now();
    budget.step(); // map
    budget.step(); // species
    // Preserve getter, library call and native bridge charges for each
    // original property chain. Conditional reads are excluded by the emitter.
    const size_t charges=3*reads*items.size();
    if (charges>budget.left) throw NumericMiss{};
    budget.left-=charges;
    std::vector<PositionSample> positions;
    positions.reserve(items.size());
    for (const auto &entity:items) {
        PositionSample sample;
        if (!positionRead(c.host,entity,sample)) throw NumericMiss{};
        positions.push_back(sample);
    }
    const auto snapshot=MapPolicy::Clock::now()-start;
    double result=fold==NumericFold::hypot?0.:fold==NumericFold::max?-INFINITY:INFINITY;
    bool first=true;
    // numericRows charges two steps per row (element and callback here)
    // and one trailing step (the Math call).
    numericRows(budget,positions.size(),[&](NumericBudget &local,double i) {
        return transform(local,positions[size_t(i)],i);
    },[&](double x) {
        if (fold==NumericFold::hypot) result=first?std::abs(x):std::hypot(result,x);
        else result=numericExtremum(result,x,fold==NumericFold::max);
        first=false;
    },start);
    if (mapDispatch.trace)
        std::fprintf(stderr,"[JudasJS snapshot] rows=%zu ns=%lld\n",positions.size(),
                     static_cast<long long>(std::chrono::duration_cast<std::chrono::nanoseconds>(snapshot).count()));
    return result;
}

// No speculative getter, iterator, constructor or callback invocation.
// A custom map, hole, non-number or budget failure replays the original
// chain once. The JS result array and closure do not escape this expression.
template<class F> double numericMap(const Context &c,NumericBudget &budget,const Value &input,
                                    NumericFold fold,bool pureRows,F transform) {
    guardNumericMap(c,input);
    budget.step(); // map
    budget.step(); // species
    double result=fold==NumericFold::hypot?0.:fold==NumericFold::max?-INFINITY:INFINITY;
    auto &items=input.ptr->items;
    struct Row { double input,output; size_t steps; };
    std::vector<Row> rows;
    const auto dispatch=mapDispatch;
    const bool eligible=pureRows&&dispatch.run&&items.size()>=1024&&items.size()<=8192&&items.size()<=budget.left/2;
    static thread_local MapPolicy bands[4];
    auto &policy=bands[(items.size()>=2048)+(items.size()>=4096)+(items.size()>=8192)];
    const auto start=eligible?MapPolicy::Clock::now():MapPolicy::Clock::time_point{};
    size_t workers=0;
    const unsigned lanes=eligible&&!dispatch.serial&&(dispatch.force||policy.request())
        ? dispatch.lanes(dispatch.pool) : 0;
    if (lanes>1) {
        rows.reserve(items.size());
        for (const auto &v:items) rows.push_back({numericValue(v),0,0});
        const auto limit=budget.left;
        workers=dispatch.run(dispatch.pool,lanes,rows.size(),[&](size_t i) {
            auto &row=rows[i];
            NumericBudget local=budget;
            row.output=transform(local,row.input,double(i));
            row.steps=limit-local.left;
        });
    }
    for (size_t i=0;i<items.size();++i) {
        budget.step(); // element
        budget.step(); // callback
        double x;
        if (rows.empty()) x=transform(budget,numericValue(items[i]),double(i));
        else {
            if (rows[i].steps>budget.left) throw NumericMiss{};
            budget.left-=rows[i].steps;
            x=rows[i].output;
        }
        if (fold==NumericFold::hypot) result=i?std::hypot(result,x):std::abs(x);
        else result=numericExtremum(result,x,fold==NumericFold::max);
    }
    budget.step(); // final Math call
    if (eligible) {
        const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(MapPolicy::Clock::now()-start).count();
        if (!dispatch.force&&!dispatch.serial) policy.record(ns,workers!=0);
        if (dispatch.trace)
            std::fprintf(stderr,"[JudasJS map] rows=%zu workers=%zu ns=%lld preferred=%d\n",
                         items.size(),workers,static_cast<long long>(ns),int(policy.preferred));
    }
    return result;
}

// A literal field initially containing null is only a number after
// assignment. A read before that point replays the complete JS body.
class NumericCell {
    double data=0;
    bool numeric=false;
public:
    NumericCell()=default;
    explicit NumericCell(double x):data(x),numeric(true) {}
    double &read() {
        if (!numeric) throw NumericMiss{};
        return data;
    }
    double &write() { numeric=true; return data; }
};

class NumericBuffer {
    Object *view=nullptr;
    size_t count=0;
    uint8_t *bytes=nullptr;
    std::vector<uint8_t> staged;

    size_t index(double i) const {
        if (!(i>=0 && i<count && std::trunc(i)==i)) throw NumericMiss{};
        return size_t(i);
    }
    template<class T> T load(size_t i) const {
        T x;
        std::memcpy(&x,bytes+i*sizeof(T),sizeof(T));
        return x;
    }
    template<class T> void store(size_t i,T x) {
        std::memcpy(bytes+i*sizeof(T),&x,sizeof(T));
    }
    bool standardLength() const {
        for (auto *p=view;p;p=p->prototype.ptr.get()) {
            if (p->kind==Kind::Proxy||(p!=view&&p->kind!=Kind::Plain)) return false;
            if (auto *field=p->own("length"))
                return field->accessor&&field->getter.kind(Kind::Function)&&
                    field->getter.ptr->builtin=="typed.get length";
        }
        return false;
    }
public:
    // A typed view can share a buffer with another argument, have a
    // non-zero offset or acquire a custom length getter. Never invoke that
    // getter speculatively. Aliases involving a write take the general path.
    bool bind(const Value &input,bool write,bool length) {
        if (!input.kind(Kind::Typed)) return false;
        view=input.ptr.get();
        if (view->element!=Element::Double&&view->element!=Element::Float&&view->element!=Element::I32)
            return false;
        auto &buffer=*view->backing.ptr;
        if (buffer.shared||view->invalidView()||(length&&!standardLength())) return false;
        count=view->viewLength();
        if (count) bytes=buffer.bytes.data()+view->offset;
        if (write) {
            const size_t n=count*view->width();
            if (buffer.immutable||view->frozen||n>65536) return false;
            if (n) staged.assign(bytes,bytes+n);
            bytes=staged.data();
        }
        return true;
    }
    bool aliases(const NumericBuffer &other) const {
        return view->backing.ptr==other.view->backing.ptr;
    }
    double length() const { return double(count); }
    double read(double key) const {
        const size_t i=index(key);
        if (view->element==Element::Double) return load<double>(i);
        if (view->element==Element::Float) return load<float>(i);
        return load<int32_t>(i);
    }
    void write(double key,double x) {
        const size_t i=index(key);
        if (view->element==Element::Double) store(i,x);
        else if (view->element==Element::Float) store(i,float(x));
        else store(i,uint32(x));
    }
    void commit() const {
        if (!staged.empty())
            std::memcpy(view->backing.ptr->bytes.data()+view->offset,staged.data(),staged.size());
    }
};
} // namespace JudasCompiled
