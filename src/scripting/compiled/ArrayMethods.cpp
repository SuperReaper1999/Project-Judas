#include "Values.h"
#include <algorithm>
#include <limits>

namespace JudasCompiled {
namespace {
using V=Value;
double integer(const V &x) {
    const double d=x.num();
    return std::isnan(d)?0:std::trunc(d);
}
size_t boundary(const V &x,size_t length,size_t fallback=0) {
    if (x.none()) return fallback;
    const double n=integer(x);
    return size_t(std::clamp(n<0?n+double(length):n,0.,double(length)));
}
bool present(const List &items,size_t i) {
    return i<items.size() && items[i].type!=Tag::Hole;
}
void room(size_t n) {
    if (n>Context::maxArray) throw Limit("array size limit");
}
void flatten(Context &c,List &out,const V &v,double depth,unsigned nesting=0) {
    if (depth>0 && v.kind(Kind::Array)) {
        if (nesting>=128) throw Limit("array nesting limit");
        for (const V &item:v.ptr->items) {
            c.step();
            if (item.type!=Tag::Hole) flatten(c,out,item,depth-1,nesting+1);
        }
    } else {
        room(out.size()+1);
        out.push_back(v);
    }
}

// Comparator code can modify the source array or be inconsistent. Merge
// detached elements without imposing std::sort's strict ordering precondition.
void stableSort(Context &c,List &items,const V &compare) {
    if (!compare.none()&&!callable(compare)) fail("expected a comparison function");
    List data=items, aux(items.size());
    const size_t n=data.size();
    auto less=[&](const V &x,const V &y) {
        c.step();
        if (x.type==Tag::Hole || y.type==Tag::Hole) return y.type==Tag::Hole && x.type!=Tag::Hole;
        if (x.none() || y.none()) return y.none()&&!x.none();
        if (compare.none()) return x.str()<y.str();
        return c.invoke(compare,{},{x,y}).num()<0;
    };
    for (size_t width=1;width<n;width*=2) {
        for (size_t start=0;start<n;start+=2*width) {
            const size_t mid=std::min(start+width,n),end=std::min(mid+width,n);
            size_t i=start,j=mid;
            for (size_t k=start;k<end;++k) {
                const bool right=i==mid || (j<end && less(data[j],data[i]));
                aux[k]=std::move(data[right?j++:i++]);
            }
        }
        data.swap(aux);
    }
    if (items.size()<n) items.resize(n,hole);
    std::move(data.begin(),data.end(),items.begin());
}
} // namespace

Value Context::arrayMethod(const std::string &key,const Value &self,const List &args) {
    const V first=arg(args,0), second=arg(args,1), third=arg(args,2);
    const bool typed=self.kind(Kind::Typed);
    if (!self.kind(Kind::Array)&&!typed) {
        // Generic nonmutating methods are often borrowed for arguments
        // or a plain object with numeric keys and a length.
        if (self.empty()) fail("invalid array receiver");
        if (key=="push"||key=="pop"||key=="unshift"||key=="shift"||key=="fill"||
            key=="copyWithin"||key=="sort"||key=="reverse"||key=="splice")
            fail("mutating borrowed array method requires an array");
        return arrayMethod(key,array(self.type==Tag::String?values(self):arrayLike(self)),args);
    }
    if (typed&&key=="slice") return arrayMethod(key,array(values(self)),args);
    auto &items=self.ptr->items;
    const size_t n=typed?self.ptr->count:items.size();
    auto exists=[&](size_t i){return typed || present(items,i);};
    auto read=[&](size_t i){return typed?self.ptr->read(i):canonical(arg(items,i));};
    auto writable=[&]{
        if (typed || self.ptr->frozen) fail("array is not writable");
    };
    if (key=="push"||key=="unshift") {
        writable();
        room(n+args.size());
        items.insert(key=="push"?items.end():items.begin(),args.begin(),args.end());
        return V(double(items.size()));
    }
    if (key=="pop"||key=="shift") {
        writable();
        if (!n) return {};
        auto i=key=="pop"?items.end()-1:items.begin();
        V result=canonical(*i);
        items.erase(i);
        return result;
    }
    if (key=="join") {
        const auto sep=first.none()?",":first.str();
        std::string out;
        for (size_t i=0;i<n;++i) {
            if (i) out+=sep;
            auto value=read(i);
            if (!value.empty()) out+=value.str();
            if (out.size()>(1u<<24)) throw Limit("joined string too large");
        }
        return V(std::move(out));
    }
    if (key=="at"||key=="with") {
        double i=integer(first);
        if (i<0) i+=double(n);
        if (!(i>=0 && i<n)) {
            if (key=="at") return {};
            fail("invalid index","RangeError");
        }
        if (key=="at") return read(size_t(i));
        auto copy=values(self);
        copy[size_t(i)]=second;
        return array(std::move(copy));
    }
    if (key=="concat") {
        List copy=typed?List{self}:items;
        for (const auto &v:args) {
            if (v.kind(Kind::Array)) {
                room(copy.size()+v.ptr->items.size());
                copy.insert(copy.end(),v.ptr->items.begin(),v.ptr->items.end());
            } else {
                room(copy.size()+1);
                copy.push_back(v);
            }
        }
        return array(std::move(copy));
    }
    if (key=="toReversed"||key=="toSorted"||key=="toSpliced") {
        V copy=array(values(self));
        arrayMethod(key=="toReversed"?"reverse":key=="toSorted"?"sort":"splice",copy,args);
        return copy;
    }
    if (key=="slice"||key=="splice") {
        const size_t from=boundary(first,n);
        size_t end=std::max(from,boundary(second,n,n));
        if (key=="splice") {
            writable();
            end=args.empty()?from:args.size()==1?n:from+size_t(std::clamp(integer(second),0.,double(n-from)));
            room(n-(end-from)+(args.size()>2?args.size()-2:0));
        }
        List result(items.begin()+from,items.begin()+end);
        if (key=="splice") {
            items.erase(items.begin()+from,items.begin()+end);
            if (args.size()>2) items.insert(items.begin()+from,args.begin()+2,args.end());
        }
        return array(std::move(result));
    }
    if (key=="copyWithin") {
        writable();
        const size_t to=boundary(first,n),from=boundary(second,n);
        const size_t count=std::min(n-to,std::max(from,boundary(third,n,n))-from);
        if (to<from) std::copy_n(items.begin()+from,count,items.begin()+to);
        else if (to>from) std::copy_backward(items.begin()+from,items.begin()+from+count,items.begin()+to+count);
        return self;
    }
    if (key=="fill") {
        writable();
        const size_t end=boundary(third,n,n);
        for (size_t i=boundary(second,n);i<end;++i) items[i]=first;
        return self;
    }
    if (key=="sort"||key=="reverse") {
        writable();
        if (key=="reverse") std::reverse(items.begin(),items.end());
        else stableSort(*this,items,first);
        return self;
    }
    if (key=="indexOf"||key=="includes"||key=="lastIndexOf") {
        const bool reverse=key=="lastIndexOf", includes=key=="includes";
        double start=reverse?(args.size()<2?double(n)-1:integer(second)):integer(second);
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
    List result;
    if (map) result.resize(n,hole);
    const double depth=flat?(first.none()?1:integer(first)):0;
    bool seeded=args.size()>1;
    V acc=second;
    for (size_t k=0;k<n;++k) {
        step();
        const size_t i=reverse?n-k-1:k;
        if (!find&&!exists(i)) continue;
        const auto v=read(i);
        if (flat) { flatten(*this,result,v,depth); continue; }
        if (reduce) {
            if (!seeded) { acc=v; seeded=true; }
            else acc=invoke(first,{},{acc,v,V(double(i)),self});
            continue;
        }
        auto r=invoke(first,second,{v,V(double(i)),self});
        if (map) result[i]=std::move(r);
        else if (key=="flatMap") flatten(*this,result,r,1);
        else if (key=="filter"&&r.truth()) result.push_back(v);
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
    if (map||flat||key=="flatMap"||key=="filter") return array(std::move(result));
    fail("unknown array method "+key);
}
} // namespace JudasCompiled
