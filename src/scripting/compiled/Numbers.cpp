#include "Numbers.h"
#include "Half.h"
#include "Text.h"
#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <limits>
#include <random>

namespace JudasCompiled {
namespace {
using V=Value;
constexpr double notNumber=std::numeric_limits<double>::quiet_NaN();
constexpr char digits[]="0123456789abcdefghijklmnopqrstuvwxyz";
bool space(unsigned c) {
    return (9<=c&&c<=13)||c==32||c==160||c==0x1680||(0x2000<=c&&c<=0x200a)||
        c==0x2028||c==0x2029||c==0x202f||c==0x205f||c==0x3000||c==0xfeff;
}
std::string trim(const std::string &text) {
    size_t i=0,end=text.size();
    while (i<end&&space(uint8_t(text[i]))) ++i;
    while (end>i&&space(uint8_t(text[end-1]))) --end;
    if (i==end || (uint8_t(text[i])<128&&uint8_t(text[end-1])<128)) return text.substr(i,end-i);
    auto s=utf16(text);
    int32_t l=0,r=s.length();
    while (l<r&&space(s.charAt(l))) ++l;
    while (r>l&&space(s.charAt(r-1))) --r;
    return utf8(s.tempSubStringBetween(l,r));
}
unsigned digit(char c) {
    if (c>='0'&&c<='9') return unsigned(c-'0');
    if (c>='a'&&c<='z') return unsigned(c-'a')+10;
    if (c>='A'&&c<='Z') return unsigned(c-'A')+10;
    return 36;
}
double integer(const std::string &text,unsigned radix,size_t start,bool whole) {
    uint64_t n=0;
    size_t i=start;
    for (;i<text.size();++i) {
        const auto d=digit(text[i]);
        if (d>=radix) break;
        // A final multiply by at most 36 still fits in 64 bits. Keep
        // scanning for invalid suffixes even after a long input overflows.
        if (n<(uint64_t(1)<<53)) n=n*radix+d;
    }
    if (i==start||(whole&&i<text.size())) return notNumber;
    if (n<(uint64_t(1)<<53)) return double(n);
    return parseRadixInteger(std::string_view(text).substr(start,i-start),radix);
}
double prefixInteger(const std::string &input,int radix) {
    const auto s=trim(input);
    if (radix!=0&&(radix<2||radix>36)) return notNumber;
    const bool negative=s[0]=='-';
    size_t start=negative||s[0]=='+';
    if ((!radix||radix==16)&&s.size()>=start+2&&s[start]=='0'&&(s[start+1]=='X'||s[start+1]=='x')) {
        start+=2;
        radix=16;
    }
    const double n=integer(s,radix?unsigned(radix):10,start,false);
    return negative?-n:n;
}
// Validate the JS grammar first. In particular, C's hex floats, "inf" and
// "nan(...)" are not numeric prefixes for parseFloat.
double decimal(const std::string &s,bool whole) {
    const bool negative=s[0]=='-';
    const size_t start=negative||s[0]=='+';
    size_t i=start;
    if (start+8<=s.size()&&s.compare(start,8,"Infinity")==0)
        return whole&&s.size()!=start+8?notNumber:negative?-INFINITY:INFINITY;
    auto skip=[&] {
        const auto before=i;
        while (i<s.size()&&digit(s[i])<10) ++i;
        return i>before;
    };
    bool any=skip();
    if (i<s.size()&&s[i]=='.') { ++i; any=skip()||any; }
    if (!any) return notNumber;
    if (i<s.size()&&(s[i]=='e'||s[i]=='E')) {
        const auto e=i++;
        if (i<s.size()&&(s[i]=='+'||s[i]=='-')) ++i;
        if (!skip()) i=e;
    }
    if (whole&&i!=s.size()) return notNumber;
    double n=0;
#if defined(__ANDROID__) || defined(JUDAS_TEST_ANDROID_DECIMAL)
    // NDK libc++ lacks floating-point from_chars. Bionic only supports
    // a C numeric locale. Parse only the decimal token validated above.
    const std::string token=s.substr(start,i-start);
    char *end=nullptr;
    n=std::strtod(token.c_str(),&end);
    if (end!=token.c_str()+token.size()) return notNumber;
#else
    auto parsed=std::from_chars(s.data()+start,s.data()+i,n,std::chars_format::general);
    if (parsed.ec==std::errc::result_out_of_range)
        n=std::strtod(s.substr(start,i-start).c_str(),nullptr);
    else if (parsed.ec!=std::errc()||parsed.ptr!=s.data()+i) return notNumber;
#endif
    return negative?-n:n;
}
int precision(const V &value,int min,int max) {
    const double n=std::trunc(value.num());
    if (std::isnan(n)&&min==0) return 0;
    if (!(n>=min&&n<=max)) fail("invalid number precision or radix","RangeError");
    return int(n);
}
std::string radixText(double x,int base) {
    if (base==10||!std::isfinite(x)||x==0) return numberText(x);
    const double m=std::abs(x);
    std::string s;
    if (m<0x1p53&&m==std::trunc(m)) {
        char buffer[64];
        auto end=std::to_chars(buffer,buffer+sizeof(buffer),uint64_t(m),base);
        s.assign(buffer,end.ptr);
    } else if ((base&(base-1))==0) {
        // Power-of-two bases can extract digits without any rounding.
        double whole=std::floor(m),fraction=m-whole;
        do {
            s.push_back(digits[int(std::fmod(whole,base))]);
            whole=std::floor(whole/base);
        } while (whole>0);
        std::reverse(s.begin(),s.end());
        if (fraction) s+='.';
        while (fraction>0) {
            fraction*=base;
            const int part=int(fraction);
            s+=digits[part];
            fraction-=part;
        }
    } else s=formatRadixMagnitude(m,unsigned(base));
    return x<0?"-"+s:s;
}
// Binary64 has at most 1074 fractional bits. Obtain its exact decimal
// expansion once, then perform the JS half-up rounding on its magnitude.
std::string format(double x,const std::string &method,const V &count) {
    const bool fixed=method=="toFixed", exp=method=="toExponential";
    if (!fixed&&count.none()) return numberText(x,exp);
    if (!fixed&&!std::isfinite(x)) {
        // Conversion can throw even when the range check is skipped.
        (void)count.num();
        return numberText(x);
    }
    const int n=precision(count,method=="toPrecision"?1:0,100);
    if (fixed&&(!std::isfinite(x)||std::abs(x)>=1e21)) return numberText(x);
    char buffer[1120];
    const auto mode=std::chars_format::scientific;
    auto end=std::to_chars(buffer,buffer+sizeof(buffer),std::abs(x),mode,1075);
    if (end.ec!=std::errc()) fail("number format failed");
    std::string s(buffer,end.ptr);
    const auto pos=s.find('e');
    int e=std::atoi(s.c_str()+pos+1);
    s.resize(pos);
    if (s.size()>1) s.erase(1,1);
    int keep=fixed?e+1+n:exp?n+1:n;
    if (keep<0) { s="0"; e=0; }
    else if (size_t(keep)<s.size()) {
        bool increment=s[size_t(keep)]>='5';
        s.resize(size_t(keep));
        for (auto i=s.rbegin();i!=s.rend()&&increment;++i) {
            increment=*i=='9';
            *i=increment?'0':char(*i+1);
        }
        if (increment) {
            ++e;
            s.insert(0,1,'1');
            if (!fixed) s.pop_back();
        }
        if (s.empty()) { s="0"; e=0; }
    }
    if (exp||(!fixed&&(e<-6||e>=n))) {
        if (s.size()>1) s.insert(1,1,'.');
        s+=(e<0?"e":"e+")+std::to_string(e);
    } else {
        if (e<0) s="0."+std::string(size_t(-e-1),'0')+s;
        else if (size_t(e+1)<s.size()) s.insert(size_t(e+1),1,'.');
        else s.append(size_t(e+1)-s.size(),'0');
        if (fixed&&n>0) {
            if (s.find('.')==std::string::npos) s+='.';
            s.resize(s.find('.')+1+size_t(n),'0');
        }
    }
    return x<0?"-"+s:s;
}
} // namespace

std::string trimNumeric(const std::string &text) { return trim(text); }

double parseNumber(const std::string &text) {
    const auto s=trim(text);
    if (s.empty()) return 0;
    if (s.size()>=2&&s[0]=='0') {
        if (s[1]=='x'||s[1]=='X') return integer(s,16,2,true);
        if (s[1]=='o'||s[1]=='O') return integer(s,8,2,true);
        if (s[1]=='b'||s[1]=='B') return integer(s,2,2,true);
    }
    return decimal(s,true);
}
double power(double x,double y) {
    if (std::isnan(y)||(std::abs(x)==1&&std::isinf(y))) return notNumber;
    return std::pow(x,y);
}

void installNumbers(Context &c) {
    auto number=c.globalValue("Number"),math=c.globalValue("Math");
    auto constant=[](V target,const char *key,double value) {
        target.ptr->store(key,V(value),false);
        auto p=target.ptr->own(key);
        p->writable=p->configurable=false;
    };
    constant(c.global,"NaN",notNumber);
    constant(c.global,"Infinity",std::numeric_limits<double>::infinity());
    c.global.ptr->store("undefined",{},false);
    auto *undefined=c.global.ptr->own("undefined");
    undefined->writable=undefined->configurable=false;
    for (auto key:{"parseInt","parseFloat","isFinite","isNaN"}) c.global.ptr->store(key,c.builtin(key),false);
    for (auto key:{"parseInt","parseFloat"}) number.ptr->store(key,c.builtin(key),false);
    for (auto key:{"isFinite","isInteger","isSafeInteger","isNaN"})
        number.ptr->store(key,c.builtin(std::string("Number.")+key),false);
    constant(number,"MAX_SAFE_INTEGER",9007199254740991.);
    constant(number,"MIN_SAFE_INTEGER",-9007199254740991.);
    constant(number,"MAX_VALUE",std::numeric_limits<double>::max());
    constant(number,"MIN_VALUE",std::numeric_limits<double>::denorm_min());
    constant(number,"EPSILON",std::numeric_limits<double>::epsilon());
    constant(number,"POSITIVE_INFINITY",INFINITY);
    constant(number,"NEGATIVE_INFINITY",-INFINITY);
    constant(number,"NaN",notNumber);
    constant(math,"PI",std::acos(-1.));
    constant(math,"E",std::exp(1.));
    constant(math,"SQRT2",std::sqrt(2.));
    constant(math,"SQRT1_2",std::sqrt(.5));
    constant(math,"LN2",std::log(2.));
    constant(math,"LN10",std::log(10.));
    constant(math,"LOG2E",std::log2(std::exp(1.)));
    constant(math,"LOG10E",std::log10(std::exp(1.)));
    for (auto key:{"max","min","abs","round","floor","ceil","sin","cos","tan","sqrt","hypot","sign",
                   "exp","log","pow","asin","acos","atan","atan2","imul","trunc","fround","f16round","sumPrecise","log2","log10","cbrt",
                   "clz32","acosh","asinh","atanh","cosh","sinh","tanh","expm1","log1p","random"})
        math.ptr->store(key,c.builtin(std::string("Math.")+key),false);
}

template<class Args> static V calculate(const std::string &name,const V &self,const Args &a) {
    const V absent;
    const V &first=a.size()?*a.begin():absent;
    const V &second=a.size()>1?*(a.begin()+1):absent;
    // Keep the common numeric calls on the same path for borrowed
    // argument lists, spread calls and methods invoked via an alias.
    if (name=="Math.abs") return V(std::abs(first.num()));
    if (name=="Math.max"||name=="Math.min") {
        const bool maximum=name=="Math.max";
        double result=maximum?-INFINITY:INFINITY;
        for (const auto &v:a) {
            const double n=v.num();
            // Even after a NaN, subsequent conversions can still throw.
            if (std::isnan(n)||(maximum?n>result:n<result)||
                (n==0&&result==0&&std::signbit(n)!=maximum)) result=n;
        }
        return V(result);
    }
    if (name=="Math.hypot") {
        double length=0;
        if (a.size()) {
            length=std::abs(first.num());
            for (auto i=a.begin()+1;i!=a.end();++i) length=std::hypot(length,i->num());
        }
        return V(length);
    }
    if (name=="parseInt") return V(prefixInteger(first.str(),int32_t(uint32(second.num()))));
    if (name=="parseFloat") return V(decimal(trim(first.str()),false));
    if (name=="isFinite") return V(std::isfinite(first.num()));
    if (name=="isNaN") return V(std::isnan(first.num()));
    if (name.rfind("number.",0)==0) {
        if (self.type!=Tag::Number) fail("expected a numeric receiver");
        if (name=="number.toLocaleString") return V(numberText(self.number));
        if (name=="number.valueOf") return self;
        if (name=="number.toString") return V(radixText(self.number,first.none()?10:precision(first,2,36)));
        return V(format(self.number,name.substr(7),first));
    }
    if (name=="Math.random") {
        static thread_local std::mt19937_64 generator(std::random_device{}());
        return V(std::generate_canonical<double,53>(generator));
    }
    if (name.rfind("Number.",0)==0) {
        if (first.type!=Tag::Number) return V(false);
        if (name=="Number.isNaN") return V(std::isnan(first.number));
        if (name=="Number.isFinite") return V(std::isfinite(first.number));
        return V(std::isfinite(first.number) && first.number==std::trunc(first.number) &&
                (name!="Number.isSafeInteger" || std::abs(first.number)<=9007199254740991.));
    }
    if (name.rfind("Math.",0)==0) {
        const double x=first.num();
        if (name=="Math.sign") return V(x==0 || std::isnan(x)?x:std::copysign(1.,x));
        if (name=="Math.round") {
            const auto f=std::floor(x);
            return V(x<0 && x>=-.5 ? -0. : (x-f>=.5?f+1:f));
        }
        if (name=="Math.ceil") return V(std::ceil(x));
        if (name=="Math.floor") return V(std::floor(x));
        if (name=="Math.sqrt") return V(std::sqrt(x));
        if (name=="Math.cbrt") return V(std::cbrt(x));
        if (name=="Math.exp") return V(std::exp(x));
        if (name=="Math.log") return V(std::log(x));
        if (name=="Math.log2") return V(std::log2(x));
        if (name=="Math.log10") return V(std::log10(x));
        if (name=="Math.sin") return V(std::sin(x));
        if (name=="Math.cos") return V(std::cos(x));
        if (name=="Math.tan") return V(std::tan(x));
        if (name=="Math.atan") return V(std::atan(x));
        if (name=="Math.asin") return V(std::asin(x));
        if (name=="Math.acos") return V(std::acos(x));
        if (name=="Math.atan2") return V(std::atan2(x,second.num()));
        if (name=="Math.pow") return V(power(x,second.num()));
        if (name=="Math.sinh") return V(std::sinh(x));
        if (name=="Math.cosh") return V(std::cosh(x));
        if (name=="Math.tanh") return V(std::tanh(x));
        if (name=="Math.asinh") return V(std::asinh(x));
        if (name=="Math.acosh") return V(std::acosh(x));
        if (name=="Math.atanh") return V(std::atanh(x));
        if (name=="Math.log1p") return V(std::log1p(x));
        if (name=="Math.expm1") return V(std::expm1(x));
        if (name=="Math.clz32") {
            uint32_t bits=uint32(x);
            int n=32;
            for (;bits;bits>>=1) --n;
            return V(double(n));
        }
        if (name=="Math.trunc") return V(std::trunc(x));
        if (name=="Math.f16round") return V(halfValue(halfBits(x)));
        if (name=="Math.fround") return V(double(float(x)));
        if (name=="Math.imul") return V(double(int32_t(uint32(x)*uint32(second.num()))));
    }
    fail("unknown number operation "+name);
}
V numberMethod(const std::string &name,const V &self,const List &args) {
    return calculate(name,self,args);
}
V Context::mathCall(const MathCall &op) {
    // Math methods may be reassigned or supplied by a getter. Resolve the
    // actual function before evaluating arguments and specialize only a
    // builtin with numeric operands, which cannot call back into script.
    const auto &fn=op.target.fn;
    if (depth<maxDepth && callable(fn) && fn.ptr->builtin.rfind("Math.",0)==0 &&
        fn.ptr->builtin!="Math.sumPrecise" &&
        std::all_of(op.args.begin(),op.args.end(),[](const V &v){ return v.type==Tag::Number; })) {
        at(op.site);
        step();
        return calculate(fn.ptr->builtin,op.target.self,op.args);
    }
    return call({op.target,List(op.args),op.site});
}
} // namespace JudasCompiled
