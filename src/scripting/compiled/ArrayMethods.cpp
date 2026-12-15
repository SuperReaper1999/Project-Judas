#include "ArrayGuards.h"
#include "Proxy.h"
#include "Text.h"
#include <algorithm>
#include <limits>
#include <numeric>

namespace JudasCompiled {
namespace {
using V=Value;
double integer(const V &x) {
    const double d=x.num();
    return std::isnan(d)?0:std::trunc(d);
}
size_t boundary(Context &c,const V &x,size_t length,size_t fallback=0) {
    if (x.none()) return fallback;
    const double n=integer(c.primitive(x));
    return size_t(std::clamp(n<0?n+double(length):n,0.,double(length)));
}
bool present(const List &items,size_t i) {
    return i<items.size() && items[i].type!=Tag::Hole;
}
void room(size_t n) {
    if (n>Context::maxArray) throw Limit("array size limit");
}
// Species lookup can execute script even when it ultimately chooses Array.
// Keep the compact vector for ordinary output. On a custom result define
// each property immediately, so traps observe writes between callbacks.
struct ArrayOutput {
    Context &c;
    V custom;
    List data;
    size_t count=0;
    explicit ArrayOutput(Context &c):c(c) {}
    ArrayOutput(Context &c,const V &source,size_t initial=0):c(c) {
        if (intrinsicArraySpecies(c,source)) c.step();
        else if (isArray(source)) {
            auto ctor=c.get({source,V("constructor")});
            if (ctor.ptr) {
                ctor=c.get({ctor,V(c.speciesKey)});
                if (ctor.type==Tag::Null) ctor={};
            }
            if (!ctor.none()&&!same(ctor,c.builtin("Array")))
                custom=c.create({{ctor,{}},{V(double(initial))}});
        }
        if (!custom.ptr) data.reserve(initial);
    }
    void add(V item) {
        room(count+1);
        if (!custom.ptr) data.push_back(std::move(item));
        else if (item.type!=Tag::Hole) {
            auto d=c.make();
            d.ptr->prototype={};
            d.ptr->store("value",std::move(item));
            for (auto key:{"writable","enumerable","configurable"}) d.ptr->store(key,V(true));
            c.objectMethod("Object.defineProperty",{}, {custom,V(double(count)),d});
        }
        ++count;
    }
    V finish(bool setLength=false) {
        if (!custom.ptr) return c.array(std::move(data));
        if (setLength) c.put({{custom,V("length")},V(double(count))});
        return std::move(custom);
    }
};
void flatten(Context &c,ArrayOutput &out,const V &v,double depth,unsigned nesting=0) {
    if (depth>0 && isArray(v)) {
        if (nesting>=128) throw Limit("array nesting limit");
        auto length=arrayLength(c,v);
        for (size_t i=0;i<length;++i) {
            c.step();
            auto key=std::to_string(i);
            if (c.hasProperty(v,key)) flatten(c,out,c.get({v,V(key)}),depth-1,nesting+1);
        }
    } else out.add(v);
}

// Compare positions, not references into a possibly mutable receiver.
// A user comparator need not define a strict weak ordering, so keep
// the iteration bounds independent of the answers it returns.
template<class After> void sortPositions(std::vector<size_t> &order,size_t count,After after) {
    // Like the reference, use insertion order comparisons on short
    // runs. Avoid a second allocation and preserve observable calls.
    if (count<=6) {
        for (size_t i=1;i<count;++i) {
            const size_t key=order[i];
            size_t j=i;
            while (j&&after(order[j-1],key)) {
                order[j]=order[j-1];
                --j;
            }
            order[j]=key;
        }
        return;
    }
    std::vector<size_t> aux(order.size());
    for (size_t width=1;width<count;width*=2) {
        for (size_t start=0;start<count;start+=2*width) {
            const size_t mid=std::min(start+width,count),end=std::min(mid+width,count);
            size_t i=start,j=mid;
            for (size_t k=start;k<end;++k) {
                const bool right=i==mid||(j<end&&after(order[i],order[j]));
                aux[k]=right?order[j++]:order[i++];
            }
        }
        order.swap(aux);
    }
}

// Typed comparators see live elements. A resize may remove some of the
// original indices, and a detach may remove all of them. Never retain
// backing pointers across a callback or reorder beyond the original view.
void sortView(Context &c,Object &view,const V &compare) {
    const size_t length=view.viewLength();
    if (length<2) return;
    std::vector<size_t> order(length);
    std::iota(order.begin(),order.end(),size_t(0));
    sortPositions(order,length,[&](size_t i,size_t j) {
        c.step();
        if (std::max(i,j)>=view.viewLength()) return false;
        return c.primitive(c.invoke(compare,{},{view.read(i),view.read(j)})).num()>0;
    });
    const auto count=std::min(length,view.viewLength());
    if (!count) return;
    const auto width=view.width();
    auto *data=view.backing.ptr->bytes.data()+view.offset;
    std::vector<uint8_t> saved(data,data+count*width);
    for (size_t i=0;i<count;++i) if (order[i]<count&&order[i]!=i)
        std::copy_n(saved.data()+order[i]*width,width,data+i*width);
}

// Compare a detached snapshot by index. The source may change during
// value conversion or callback execution and the comparator need not
// impose a strict ordering. Keep each default string key with its original
// position, including when two elements refer to the same object.
std::vector<size_t> sortOrder(Context &c,const List &items,const V &compare) {
    const size_t n=items.size();
    std::vector<size_t> order(n);
    size_t count=0;
    for (size_t i=0;i<n;++i) if (!items[i].none()) order[count++]=i;
    List keys(compare.none()&&count>1?n:0);
    auto key=[&](size_t i) -> const std::string & {
        if (items[i].type==Tag::String) return items[i].text();
        if (keys[i].none()) keys[i]=V(c.textOf(items[i]));
        return keys[i].text();
    };
    auto after=[&](size_t i,size_t j) {
        c.step();
        if (compare.none()) {
            const auto &a=key(i);
            const auto &b=key(j);
            if (asciiOnly(a)&&asciiOnly(b)) return a>b;
            return utf16(a).compare(utf16(b))>0;
        }
        return c.primitive(c.invoke(compare,{},{items[i],items[j]})).num()>0;
    };
    sortPositions(order,count,after);
    // Explicit undefineds precede holes. Neither enters the comparator.
    for (size_t i=0;i<n;++i) if (items[i].none()&&items[i].type!=Tag::Hole) order[count++]=i;
    for (size_t i=0;i<n;++i) if (items[i].type==Tag::Hole) order[count++]=i;
    return order;
}
} // namespace

Value Context::arrayMethod(const std::string &key,const Value &receiver,const List &args,bool typedBuiltin) {
    const V first=arg(args,0), second=arg(args,1), third=arg(args,2);
    if (key=="from"||key=="of") {
        const bool from=key=="from";
        if (from&&!second.none()&&!callable(second)) fail("expected an array callback");
        if (from&&first.empty()) fail("cannot convert null or undefined to an array");
        // The reference selects the iterable branch before invoking the
        // constructor, then looks up the iterator again when acquiring it.
        const bool iterable=from&&!get({first,V(iteratorKey)}).none();
        const auto size=iterable?size_t(0):from?arrayLength(*this,first):args.size();
        room(size);
        ArrayOutput out(*this);
        if (constructible(receiver)&&!same(receiver,builtin("Array"))) {
            List params;
            if (!iterable) params.emplace_back(double(size));
            out.custom=create({{receiver,{}},std::move(params)});
        } else {
            if (!from) return array(args);
            out.data.reserve(size);
        }
        auto append=[&](V item) {
            if (from) {
                step();
                if (!second.none()) item=invoke(second,third,{item,V(double(out.count))});
            }
            out.add(std::move(item));
        };
        if (iterable) {
            auto it=iterator(first);
            IteratorScope close{*this,it};
            V item;
            // Array.from closes its iterator even on a throwing next,
            // done or value read. Ordinary loops abandon it in that case.
            while (advanceGeneric(it,item,true)) append(item);
        } else for (size_t i=0;i<size;++i)
            append(from?get({first,V(std::to_string(i))}):args[i]);
        return out.finish(true);
    }
    if ((key=="sort"||key=="toSorted")&&!first.none()&&!callable(first))
        fail("expected a comparison function");
    if (receiver.empty()) fail("invalid array receiver");
    if (typedBuiltin&&key=="sort") {
        sortView(*this,*receiver.ptr,first);
        return receiver;
    }
    // Generic methods box a primitive once. Callbacks and the returned
    // object must see the same receiver across the operation.
    V wrapper;
    const auto &self=receiver.ptr?receiver:(wrapper=box(receiver));
    const bool typed=self.kind(Kind::Typed);
    if (key=="concat") {
        ArrayOutput result(*this,self);
        auto append=[&](const V &v) {
            auto marker=v.ptr?get({v,V(concatKey)}):V{};
            if (!(marker.none()?isArray(v):marker.truth())) {
                result.add(v);
                return;
            }
            double count=integer(primitive(get({v,V("length")})));
            if (count>maxArray-result.count) throw Limit("array size limit");
            for (size_t index=0;index<count;++index) {
                step();
                auto k=std::to_string(index);
                result.add(hasProperty(v,k)?get({v,V(k)}):hole);
            }
        };
        append(self);
        for (const auto &v:args) append(v);
        return result.finish(true);
    }
    const bool arrayReceiver=self.kind(Kind::Array);
    List empty;
    auto &items=arrayReceiver?self.ptr->items:empty;
    // Borrowed Array methods observe the public length, even for a typed
    // receiver. TypedArray built-ins use the actual view length instead.
    const double len=arrayReceiver?double(items.size()):typedBuiltin?double(self.ptr->viewLength()):
            std::max(0.,integer(primitive(get({self,V("length")}))));
    if (len>maxArray) throw Limit("array-like length limit");
    const size_t n=size_t(len);
    // A coercion, callback, species lookup or output proxy can change the
    // input array while we hold its original length. Recheck before direct
    // vector access, including the ranges used by splice and copyWithin.
    auto generic=[&] {
        return !arrayReceiver || items.size()!=n || self.ptr->indexed || !self.ptr->extensible ||
            !self.ptr->lengthWritable || self.ptr->prototype.ptr!=arrayProto.ptr ||
            arrayProto.ptr->prototype.ptr!=objectProto.ptr || arrayProto.ptr->indexed || objectProto.ptr->indexed;
    };
    auto name=[](size_t i){return V(std::to_string(i));};
    auto exists=[&](size_t i){
        // An ordinary Array method sees holes beyond the live typed view.
        if (typed) return typedBuiltin || i<self.ptr->viewLength();
        return generic()?hasProperty(self,std::to_string(i)):present(items,i);
    };
    auto read=[&](size_t i){
        if (typed) return self.ptr->read(i);
        return generic()?get({self,name(i)}):canonical(arg(items,i));
    };
    auto write=[&](size_t i,V value){ put({{self,name(i)},std::move(value)}); };
    auto remove=[&](size_t i){ erase({self,name(i)}); };
    auto resize=[&](size_t size){ put({{self,V("length")},V(double(size))}); };
    auto transfer=[&](size_t dst,size_t src){
        if (exists(src)) write(dst,read(src)); else remove(dst);
    };
    // Copy-by-change methods in the bundled runtime ask whether an
    // input key exists, then materialise a missing key as undefined.
    // A proxy can observe both the presence check and the read.
    auto copied=[&](size_t i,bool dense=true) {
        return exists(i)?read(i):dense?V{}:hole;
    };
    auto copy=[&](size_t begin,size_t end,bool dense=false){
        List out;
        out.reserve(end-begin);
        for (size_t i=begin;i<end;++i) out.push_back(copied(i,dense));
        return out;
    };
    if (key=="push"||key=="unshift") {
        room(n+args.size());
        if (generic()) {
            if (key=="unshift"&&!args.empty())
                for (size_t i=n;i>0;--i) transfer(i-1+args.size(),i-1);
            for (size_t i=0;i<args.size();++i) write((key=="push"?n:0)+i,args[i]);
            resize(n+args.size());
            return V(double(n+args.size()));
        }
        items.insert(key=="push"?items.end():items.begin(),args.begin(),args.end());
        return V(double(items.size()));
    }
    if (key=="pop"||key=="shift") {
        if (!n) { if (generic()) resize(0); return {}; }
        if (generic()) {
            V result=read(key=="pop"?n-1:0);
            if (key=="shift") for (size_t i=1;i<n;++i) transfer(i-1,i);
            remove(n-1);
            resize(n-1);
            return result;
        }
        auto i=key=="pop"?items.end()-1:items.begin();
        V result=canonical(*i);
        items.erase(i);
        return result;
    }
    if (key=="join"||key=="toLocaleString") {
        if (self.ptr && std::find(joining.begin(),joining.end(),self.ptr.get())!=joining.end()) return V("");
        joining.push_back(self.ptr.get());
        struct Guard { std::vector<Object*> &items; ~Guard(){ items.pop_back(); } } guard{joining};
        const auto sep=key=="toLocaleString"||first.none()?",":textOf(first);
        std::string out;
        for (size_t i=0;i<n;++i) {
            if (i) out+=sep;
            auto value=read(i);
            if (!value.empty()) {
                if (key=="toLocaleString")
                    value=invoke(get({value,V("toLocaleString")}),value,{});
                out+=textOf(value);
            }
            if (out.size()>(1u<<24)) throw Limit("joined string too large");
        }
        return V(std::move(out));
    }
    if (key=="at"||key=="with") {
        double i=integer(primitive(first));
        if (i<0) i+=double(n);
        if (!(i>=0 && i<n)) {
            if (key=="at") return {};
            fail("invalid index","RangeError");
        }
        if (key=="at") return read(size_t(i));
        List result;
        for (size_t j=0;j<n;++j) result.push_back(j==size_t(i)?second:copied(j));
        return array(std::move(result));
    }
    if (key=="toReversed"||key=="toSorted"||key=="toSpliced") {
        if (key=="toReversed") {
            List out;
            for (size_t i=n;i>0;--i) out.push_back(copied(i-1));
            return array(std::move(out));
        }
        if (key=="toSpliced") {
            const size_t start=boundary(*this,first,n);
            const size_t count=args.empty()?0:args.size()==1?n-start:
                    size_t(std::clamp(integer(primitive(second)),0.,double(n-start)));
            room(n-count+(args.size()>2?args.size()-2:0));
            auto out=copy(0,start,true);
            if (args.size()>2) out.insert(out.end(),args.begin()+2,args.end());
            for (size_t i=start+count;i<n;++i) out.push_back(copied(i));
            return array(std::move(out));
        }
        auto values=copy(0,n,true);
        List out;
        out.reserve(n);
        for (auto i:sortOrder(*this,values,first)) out.push_back(std::move(values[i]));
        return array(std::move(out));
    }
    if (key=="slice"||key=="splice") {
        const size_t from=boundary(*this,first,n);
        size_t end=from;
        if (key=="splice") {
            end=args.empty()?from:args.size()==1?n:from+size_t(std::clamp(integer(primitive(second)),0.,double(n-from)));
            room(n-(end-from)+(args.size()>2?args.size()-2:0));
        } else end=std::max(from,boundary(*this,second,n,n));
        ArrayOutput removed(*this,self,end-from);
        for (size_t i=from;i<end;++i) removed.add(exists(i)?read(i):hole);
        auto result=removed.finish(true);
        if (key=="splice"&&generic()) {
            const size_t count=args.size()>2?args.size()-2:0;
            if (count<end-from) {
                for (size_t i=end;i<n;++i) transfer(i-(end-from)+count,i);
                for (size_t i=n;i>n-(end-from)+count;--i) remove(i-1);
            } else if (count>end-from) {
                for (size_t i=n;i>end;--i) transfer(i-1-(end-from)+count,i-1);
            }
            for (size_t i=0;i<count;++i) write(from+i,args[i+2]);
            resize(n-(end-from)+count);
        } else if (key=="splice") {
            items.erase(items.begin()+from,items.begin()+end);
            if (args.size()>2) items.insert(items.begin()+from,args.begin()+2,args.end());
        }
        return result;
    }
    if (key=="copyWithin") {
        const size_t to=boundary(*this,first,n),from=boundary(*this,second,n);
        const size_t count=std::min(n-to,std::max(from,boundary(*this,third,n,n))-from);
        if (generic()) {
            for (size_t i=0;i<count;++i) {
                const size_t j=to>from&&to<from+count?count-1-i:i;
                transfer(to+j,from+j);
            }
        } else if (to<from) std::copy_n(items.begin()+from,count,items.begin()+to);
        else if (to>from) std::copy_backward(items.begin()+from,items.begin()+from+count,items.begin()+to+count);
        return self;
    }
    if (key=="fill") {
        const size_t start=boundary(*this,second,n),end=boundary(*this,third,n,n);
        for (size_t i=start;i<end;++i) {
            if (generic()) write(i,first); else items[i]=first;
        }
        return self;
    }
    if (key=="sort"||key=="reverse") {
        if (key=="reverse"&&!generic()) std::reverse(items.begin(),items.end());
        else if (key=="reverse") {
            for (size_t i=0;i<n/2;++i) {
                const size_t j=n-i-1;
                const bool l=exists(i);
                const auto left=l?read(i):V{};
                const bool r=exists(j);
                const auto right=r?read(j):V{};
                if (r) write(i,right); else if (l) remove(i);
                if (l) write(j,left); else if (r) remove(j);
            }
        } else {
            auto out=copy(0,n);
            const auto order=sortOrder(*this,out,first);
            // Like the migration runtime, leave an element at its original
            // position alone. Always write explicit undefineds. A frozen
            // input only fails when an actual write or deletion fails.
            for (size_t i=0;i<n;++i) {
                const auto source=order[i];
                if (out[source].type==Tag::Hole) remove(i);
                else if (source!=i||out[source].none()) write(i,out[source]);
            }
        }
        return self;
    }
    if (key=="indexOf"||key=="includes"||key=="lastIndexOf") {
        const bool reverse=key=="lastIndexOf", includes=key=="includes";
        if (!n) return includes?V(false):V(-1.);
        double start=reverse?(args.size()<2?double(n)-1:integer(primitive(second))):integer(primitive(second));
        if (start<0) start+=double(n);
        start=reverse?std::min(start,double(n)-1):std::max(start,0.);
        for (double i=start;i>=0&&i<n;i+=reverse?-1:1) {
            if (!includes&&!exists(size_t(i))) continue;
            auto v=read(size_t(i));
            if (same(first,v)||(includes&&std::isnan(first.number)&&std::isnan(v.number)))
                return includes?V(true):V(i);
        }
        return includes?V(false):V(-1.);
    }
    const bool flat=key=="flat", map=key=="map", reduce=key=="reduce"||key=="reduceRight";
    const bool findIndex=key=="findIndex"||key=="findLastIndex";
    const bool find=findIndex||key=="find"||key=="findLast";
    const bool reverse=key=="reduceRight"||key=="findLast"||key=="findLastIndex";
    if (!flat&&!callable(first)) fail("expected an array callback");
    const double depth=flat?(first.none()?1:integer(primitive(first))):0;
    const bool creates=map||flat||key=="flatMap"||key=="filter";
    ArrayOutput result(*this,creates?self:V{},map?n:0);
    bool seeded=args.size()>1;
    V acc=second;
    // invoke borrows a const list only for the synchronous call. Escaping
    // arguments objects, parameters and rest arrays already own their values.
    List callback;
    if (!flat&&n) {
        callback.resize(reduce?4:3);
        // The legacy runtime passes the original this value to the find family.
        callback.back()=find?receiver:self;
    }
    for (size_t k=0;k<n;++k) {
        step();
        const size_t i=reverse?n-k-1:k;
        if (!find&&!exists(i)) {
            if (map) result.add(hole);
            continue;
        }
        const auto v=read(i);
        if (flat) { flatten(*this,result,v,depth); continue; }
        if (reduce&&!seeded) { acc=v; seeded=true; continue; }
        callback[reduce?1:0]=v;
        callback[reduce?2:1]=V(double(i));
        if (reduce) {
            callback[0]=std::move(acc);
            acc=invoke(first,{},callback);
            continue;
        }
        auto r=invoke(first,second,callback);
        if (map) result.add(std::move(r));
        else if (key=="flatMap") flatten(*this,result,r,1);
        else if (key=="filter"&&r.truth()) result.add(v);
        else if (key=="every"&&!r.truth()) return V(false);
        else if (key=="some"&&r.truth()) return V(true);
        else if (find&&r.truth()) return findIndex?V(double(i)):v;
    }
    if (key=="every") return V(true);
    if (key=="some") return V(false);
    if (reduce) {
        if (!seeded) fail("empty reduction");
        return acc;
    }
    if (findIndex) return V(-1.);
    if (find||key=="forEach") return {};
    if (creates) return result.finish();
    fail("unknown array method "+key);
}
} // namespace JudasCompiled
