#include "Integers.h"
#include "Numbers.h"
#include <algorithm>
#include <charconv>
#include <cstring>

namespace JudasCompiled {
namespace {
using V=Value;
// Values cross the engine boundary as canonical decimal BigInts. Carry
// signed magnitudes internally, switching to two's complement only for
// bitwise operations. The size bound also caps scratch space for division.
constexpr unsigned maxBits=4096;
using Words=std::vector<uint32_t>;
unsigned bits(const Words &w) {
    if (w.empty()) return 0;
    unsigned n=unsigned(w.size()-1)*32;
    for (auto v=w.back();v;v>>=1) ++n;
    return n;
}
void trim(Words &w) {
    while (!w.empty()&&!w.back()) w.pop_back();
}
void check(const Words &w) {
    if (bits(w)>maxBits) throw Limit("compiled BigInt exceeds 4096 bits");
}
int compare(const Words &a,const Words &b) {
    if (a.size()!=b.size()) return a.size()<b.size()?-1:1;
    for (size_t i=a.size();i>0;--i)
        if (a[i-1]!=b[i-1]) return a[i-1]<b[i-1]?-1:1;
    return 0;
}
void accumulate(Words &w,uint32_t base,uint32_t digit) {
    uint64_t carry=digit;
    for (auto &limb:w) {
        carry+=uint64_t(limb)*base;
        limb=uint32_t(carry);
        carry>>=32;
    }
    if (carry) w.push_back(uint32_t(carry));
}
uint32_t divSmall(Words &w,uint32_t divisor) {
    uint64_t rem=0;
    for (size_t i=w.size();i>0;--i) {
        const uint64_t n=(rem<<32)|w[i-1];
        w[i-1]=uint32_t(n/divisor);
        rem=n%divisor;
    }
    trim(w);
    return uint32_t(rem);
}
std::string render(Words w,unsigned radix=10) {
    if (w.empty()) return "0";
    std::string out;
    do {
        out.push_back("0123456789abcdefghijklmnopqrstuvwxyz"[divSmall(w,radix)]);
    } while (!w.empty());
    std::reverse(out.begin(),out.end());
    return out;
}
struct Integer {
    Words mag;
    bool negative=false;
    void normalize() {
        trim(mag);
        negative=negative&&!mag.empty();
        check(mag);
    }
    std::string str(unsigned radix=10) const {
        return (negative&&!mag.empty()?"-":"")+render(mag,radix);
    }
    V value() const {
        check(mag);
        return V(str(),Tag::Integer);
    }
};
Integer parse(const std::string &s) {
    Integer out;
    out.negative=s[0]=='-';
    const bool sign=out.negative||s[0]=='+';
    size_t start=sign;
    unsigned base=10;
    if (s.empty()) return out;
    if (s.size()>=2&&s[0]=='0') {
        if (s[1]=='b'||s[1]=='B') base=2;
        if (s[1]=='o'||s[1]=='O') base=8;
        if (s[1]=='x'||s[1]=='X') base=16;
        if (base!=10) start=2;
    }
    if (start==s.size()) fail("invalid BigInt","SyntaxError");
    for (size_t i=start;i<s.size();++i) {
        const char c=s[i];
        const unsigned digit=c>='0'&&c<='9'?unsigned(c-'0'):
            c>='a'&&c<='f'?unsigned(c-'a'+10):c>='A'&&c<='F'?unsigned(c-'A'+10):16;
        if (digit>=base) fail("invalid BigInt","SyntaxError");
        accumulate(out.mag,base,digit);
        check(out.mag);
    }
    out.normalize();
    return out;
}
Integer fromDouble(double n) {
    if (!std::isfinite(n)||n!=std::trunc(n)) fail("expected integral number","RangeError");
    char buffer[328];
    auto end=std::to_chars(buffer,buffer+sizeof(buffer),n,std::chars_format::fixed,0);
    if (end.ec!=std::errc()) throw Limit("BigInt conversion failed");
    return parse(std::string(buffer,end.ptr));
}
Integer convert(const V &v) {
    if (v.type==Tag::Integer) return parse(v.text());
    if (v.type==Tag::String) return parse(trimNumeric(v.text()));
    if (v.type==Tag::Boolean) return parse(v.truth()?"1":"0");
    fail("expected a BigInt");
}
int order(const Integer &a,const Integer &b) {
    if (a.negative!=b.negative) return a.negative?-1:1;
    return compare(a.mag,b.mag)*(a.negative?-1:1);
}
// Requires a >= b. All borrows and carries use unsigned arithmetic.
void subtract(Words &a,const Words &b) {
    uint64_t borrow=0;
    for (size_t i=0;i<a.size();++i) {
        const uint64_t difference=uint64_t(a[i])-borrow-(i<b.size()?b[i]:0);
        a[i]=uint32_t(difference);
        borrow=difference>>63;
    }
    trim(a);
}
Integer add(Integer a,Integer b) {
    if (a.negative!=b.negative) {
        if (compare(a.mag,b.mag)<0) std::swap(a,b);
        subtract(a.mag,b.mag);
    } else {
        a.mag.resize(std::max(a.mag.size(),b.mag.size()));
        uint64_t carry=0;
        for (size_t i=0;i<a.mag.size();++i) {
            carry+=a.mag[i];
            if (i<b.mag.size()) carry+=b.mag[i];
            a.mag[i]=uint32_t(carry);
            carry>>=32;
        }
        if (carry) a.mag.push_back(uint32_t(carry));
    }
    a.normalize();
    return a;
}
Integer multiply(const Integer &a,const Integer &b) {
    Integer result;
    result.negative=a.negative!=b.negative;
    result.mag.resize(a.mag.size()+b.mag.size());
    for (size_t i=0;i<a.mag.size();++i) {
        uint64_t carry=0;
        for (size_t j=0;j<b.mag.size();++j) {
            carry+=uint64_t(a.mag[i])*b.mag[j]+result.mag[i+j];
            result.mag[i+j]=uint32_t(carry);
            carry>>=32;
        }
        result.mag[i+b.mag.size()]=uint32_t(carry);
    }
    result.normalize();
    return result;
}
Integer divide(const Integer &a,const Integer &b,bool remainder) {
    if (b.mag.empty()) fail("BigInt division by zero","RangeError");
    Integer result;
    result.negative=remainder?a.negative:a.negative!=b.negative;
    if (b.mag.size()==1) {
        result.mag=a.mag;
        auto rem=divSmall(result.mag,b.mag[0]);
        if (remainder) result.mag={rem};
    } else {
        Words rem;
        result.mag.resize(a.mag.size());
        for (unsigned i=bits(a.mag);i>0;--i) {
            const unsigned index=(i-1)/32,offset=(i-1)%32;
            accumulate(rem,2,(a.mag[index]>>offset)&1u);
            if (compare(rem,b.mag)>=0) {
                subtract(rem,b.mag);
                result.mag[index]|=uint32_t(1)<<offset;
            }
        }
        if (remainder) result.mag=std::move(rem);
    }
    result.normalize();
    return result;
}
void invert(Words &words) {
    uint64_t carry=1;
    for (auto &v:words) {
        carry+=~v;
        v=uint32_t(carry);
        carry>>=32;
    }
}
Words twos(const Integer &v,size_t count) {
    auto words=v.mag;
    words.resize(count);
    if (v.negative) invert(words);
    return words;
}
Integer unpack(Words w,bool negative) {
    if (negative) invert(w);
    Integer result{std::move(w),negative};
    result.normalize();
    return result;
}
Integer narrow(const Integer &a,unsigned width,bool signedResult) {
    if (!width) return {};
    if (width>maxBits) {
        if (signedResult||!a.negative) return a;
        throw Limit("compiled BigInt exceeds 4096 bits");
    }
    Words w=twos(a,(width+31)/32);
    const uint32_t sign=uint32_t(1)<<((width-1)%32);
    const uint32_t mask=(sign-1)|sign;
    const bool negative=signedResult&&(w.back()&sign);
    w.back()=negative?w.back()|~mask:w.back()&mask;
    return unpack(std::move(w),negative);
}
Integer bitwise(const Integer &a,const Integer &b,Op op) {
    const size_t size=std::max(a.mag.size(),b.mag.size())+1;
    auto x=twos(a,size),y=twos(b,size);
    for (size_t i=0;i<size;++i)
        x[i]=op==Op::BitAnd?x[i]&y[i]:op==Op::BitOr?x[i]|y[i]:x[i]^y[i];
    const bool negative=(x.back()&0x80000000u)!=0;
    return unpack(std::move(x),negative);
}
unsigned bounded(const Integer &n) {
    return n.mag.empty()?0:n.mag.size()>1?maxBits+1:std::min(n.mag[0],maxBits+1);
}
Integer shift(Integer a,const Integer &b,bool left) {
    const auto amount=bounded(b);
    if (a.mag.empty()||!amount) return a;
    if (left!=b.negative) {
        if (bits(a.mag)+amount>maxBits) throw Limit("compiled BigInt exceeds 4096 bits");
        a.mag.insert(a.mag.begin(),amount/32,0);
        accumulate(a.mag,uint32_t(1)<<(amount%32),0);
    } else {
        if (amount>=bits(a.mag)) return a.negative?parse("-1"):Integer{};
        const auto start=a.mag.begin()+amount/32;
        bool lost=std::any_of(a.mag.begin(),start,[](auto w){return w!=0;});
        a.mag.erase(a.mag.begin(),start);
        if (amount%32) lost=divSmall(a.mag,uint32_t(1)<<(amount%32))!=0||lost;
        if (a.negative&&lost) accumulate(a.mag,1,1);
    }
    a.normalize();
    return a;
}
Integer exponentiate(Integer base,const Integer &exponent) {
    if (exponent.negative) fail("negative BigInt exponent","RangeError");
    if (exponent.mag.empty()) return parse("1");
    if (base.mag.empty()) return {};
    if (base.mag.size()==1&&base.mag[0]==1) {
        base.negative=base.negative&&(exponent.mag[0]&1);
        return base;
    }
    auto n=bounded(exponent);
    if (n>=maxBits) throw Limit("compiled BigInt exceeds 4096 bits");
    Integer result=parse("1");
    while (n) {
        if (n&1) result=multiply(result,base);
        n>>=1;
        if (n) base=multiply(base,base);
    }
    return result;
}
std::optional<int> compareOther(const Integer &a,const V &b,bool equality) {
    if (b.none()||(equality&&b.type==Tag::Null)) return {};
    if (b.type==Tag::Number||b.type==Tag::Null) {
        auto x=b.num();
        if (std::isnan(x)) return {};
        if (std::isinf(x)) return x>0?-1:1;
        int cmp=order(a,fromDouble(std::trunc(x)));
        if (!cmp&&x!=std::trunc(x)) cmp=x<0?1:-1;
        return cmp;
    }
    try { return order(a,convert(b.ptr?V(b.str()):b)); }
    catch (const Fault &) { return {}; }
}
} // namespace

// All finite binary64 values are integers in units of 2^-1074. Add
// magnitudes separately so even a temporarily overflowing subtotal can
// cancel. Each significand touches at most three words before carry.
static void addBinary64(Words &sum,double value) {
    uint64_t raw;
    static_assert(sizeof(raw)==sizeof(value));
    std::memcpy(&raw,&value,sizeof(raw));
    const auto exponent=unsigned(raw>>52)&2047;
    const auto offset=exponent?exponent-1:0;
    const uint64_t significand=(raw&((uint64_t(1)<<52)-1))|(uint64_t(exponent!=0)<<52);
    size_t i=offset/32;
    const unsigned shift=offset%32;
    if (sum.size()<i+2) sum.resize(i+2);
    uint64_t low=uint64_t(uint32_t(significand))<<shift;
    low+=sum[i];
    sum[i++]=uint32_t(low);
    uint64_t carry=((significand>>32)<<shift)+(low>>32);
    while (carry) {
        if (i==sum.size()) sum.push_back(0);
        carry+=sum[i];
        sum[i++]=uint32_t(carry);
        carry>>=32;
    }
    trim(sum);
}
static double roundedMagnitude(const Words &sum,int scale) {
    const auto width=bits(sum);
    const unsigned discarded=width>53?width-53:0;
    auto bit=[&](unsigned i){return (sum[i/32]>>(i%32))&1;};
    uint64_t top=0;
    for (unsigned i=width;i>discarded;--i) top=(top<<1)|bit(i-1);
    if (discarded&&bit(discarded-1)) {
        bool up=top&1;
        for (unsigned i=0;!up&&i<discarded-1;++i) up=bit(i);
        if (up) ++top;
    }
    return std::ldexp(double(top),int(discarded)+scale);
}

// Accumulate the validated input exactly. Rounding the partial value at
// each digit can lose bits that decide a halfway case much later.
double parseRadixInteger(std::string_view digits,unsigned radix) {
    Words magnitude;
    for (char c:digits) {
        const unsigned d=c>='0'&&c<='9'?unsigned(c-'0'):unsigned((c|32)-'a')+10;
        accumulate(magnitude,radix,d);
        if (magnitude.size()>32) return INFINITY;
    }
    return roundedMagnitude(magnitude,0);
}

static Words scaled(uint64_t n,unsigned power) {
    Words result(power/32,0);
    result.push_back(uint32_t(n));
    if (n>>32) result.push_back(uint32_t(n>>32));
    if (power%32) accumulate(result,uint32_t(1)<<(power%32),0);
    return result;
}

// Express the magnitude and its binary rounding interval over one exact
// denominator. In units of one quarter of an ulp, the upper midpoint is
// two units away. An exact power of two above the smallest normal has a
// closer lower neighbour. Subnormals all have the same spacing.
std::string formatRadixMagnitude(double value,unsigned radix) {
    uint64_t raw;
    std::memcpy(&raw,&value,sizeof(raw));
    const int exponent=int(raw>>52);
    const uint64_t leading=uint64_t(1)<<52;
    const uint64_t significand=(raw&(leading-1))|(exponent?leading:0);
    const int shift=std::max(1,exponent)-1023-52-2;
    const unsigned left=unsigned(std::max(0,shift));
    auto num=scaled(4*significand,left);
    auto lower=scaled(exponent>1&&significand==leading?1:2,left);
    auto upper=scaled(2,left);
    auto den=scaled(1,unsigned(std::max(0,-shift)));
    int point=0;
    while (compare(num,den)>=0) {
        accumulate(den,radix,0);
        ++point;
    }

    uint64_t prefix=0,best=0;
    int scale=0;
    Words complement;
    for (;;) {
        accumulate(num,radix,0);
        accumulate(lower,radix,0);
        accumulate(upper,radix,0);
        // At most radix-1 subtractions per significant digit. Before
        // the last step the lower margin is less than one digit unit,
        // so the prefix always fits in 55 bits plus one radix digit.
        prefix*=radix;
        while (compare(num,den)>=0) { subtract(num,den); ++prefix; }
        --point;
        if (!prefix) continue;
        complement=den;
        subtract(complement,num);
        const int side=compare(num,complement);
        const bool up=side>0||(side==0&&(prefix&1));
        const int edge=up?compare(complement,upper):compare(num,lower);
        // The reference shortens the nearest numeral only while each
        // precision round-trips. With unequal margins a shorter value
        // can work even when the next longer one fails.
        if (edge>0||(edge==0&&(significand&1))) best=0;
        else if (!best) { best=prefix+up; scale=point; }
        if (num.empty()||compare(lower,den)>=0) break;
    }
    char buffer[65];
    auto end=std::to_chars(buffer,buffer+sizeof(buffer),best,int(radix));
    std::string out(buffer,end.ptr);
    const int position=int(out.size())+scale;
    while (out.size()>1&&out.back()=='0') out.pop_back();
    if (position<=0) return "0."+std::string(size_t(-position),'0')+out;
    if (size_t(position)>=out.size()) out.resize(size_t(position),'0');
    else out.insert(size_t(position),1,'.');
    return out;
}

V preciseSum(Context &c,const V &input) {
    auto it=c.iterator(input);
    Words positive,negative;
    bool minusZero=true;
    double special=0;
    V item;
    while (c.advance(it,item)) {
        if (item.type!=Tag::Number) {
            IteratorScope close{c,it};
            fail("Math.sumPrecise requires numbers");
        }
        const auto d=item.number;
        if (!std::isfinite(d)) special+=d;
        else if (d!=0) addBinary64(d<0?negative:positive,d);
        minusZero=minusZero&&d==0&&std::signbit(d);
    }
    if (!std::isfinite(special)) return V(special);
    if (minusZero) return V(-0.);
    const bool negate=compare(positive,negative)<0;
    if (negate) positive.swap(negative);
    subtract(positive,negative);
    const auto magnitude=roundedMagnitude(positive,-1074);
    return V(negate?-magnitude:magnitude);
}

V bigint(const std::string &text) { return parse(trimNumeric(text)).value(); }

V integerOperation(Op op,const V &a,const V &b) {
    const bool equality=op==Op::Loose||op==Op::Ne;
    if (equality||op==Op::Less||op==Op::Le||op==Op::Greater||op==Op::Ge) {
        const bool left=a.type==Tag::Integer;
        auto cmp=compareOther(convert(left?a:b),left?b:a,equality);
        if (!cmp) return V(op==Op::Ne);
        const int order=left?*cmp:-*cmp;
        if (equality) return V((order==0)==(op==Op::Loose));
        return V(op==Op::Less?order<0:op==Op::Le?order<=0:op==Op::Greater?order>0:order>=0);
    }
    if (a.type!=Tag::Integer||b.type!=Tag::Integer) fail("cannot mix BigInt and Number");
    auto x=convert(a),y=convert(b);
    switch (op) {
    case Op::Sub: y.negative=!y.negative; [[fallthrough]];
    case Op::Add: return add(x,y).value();
    case Op::Mul: return multiply(x,y).value();
    case Op::Div: case Op::Mod: return divide(x,y,op==Op::Mod).value();
    case Op::Pow: return exponentiate(x,y).value();
    case Op::BitAnd: case Op::BitOr: case Op::Xor: return bitwise(x,y,op).value();
    case Op::Shr: case Op::Shl: return shift(x,y,op==Op::Shl).value();
    case Op::UShr: fail("BigInt has no unsigned right shift");
    default: throw Limit("invalid compiled BigInt operation");
    }
}
V integerMethod(const std::string &name,const V &self,const List &args) {
    const auto first=arg(args,0);
    if (name=="BigInt") return (first.type==Tag::Number?fromDouble(first.number):convert(first)).value();
    if (name=="integer.toString"||name=="integer.valueOf") {
        if (self.type!=Tag::Integer) fail("expected a BigInt receiver");
        if (name=="integer.valueOf") return self;
        auto radix=first.none()?10:std::trunc(first.num());
        if (!(radix>=2&&radix<=36)) fail("invalid radix","RangeError");
        return V(convert(self).str(unsigned(radix)));
    }
    auto width=std::trunc(first.num());
    if (std::isnan(width)) width=0;
    if (width<0||width>9007199254740991.) fail("invalid BigInt width","RangeError");
    return narrow(convert(arg(args,1)),unsigned(std::min(width,double(maxBits+1))),name=="BigInt.asIntN").value();
}
V toNumeric(const V &value) {
    return value.type==Tag::Integer?value:V(value.num());
}
V increment(const V &value,double amount) {
    if (value.type==Tag::Integer)
        return integerOperation(Op::Add,value,bigint(amount<0?"-1":"1"));
    return V(value.num()+amount);
}
V negate(const V &value) {
    if (value.type!=Tag::Integer) return V(-value.num());
    auto result=convert(value);
    result.negative=!result.negative;
    return result.value();
}
V complement(const V &value) {
    if (value.type==Tag::Integer) return integerOperation(Op::Xor,value,bigint("-1"));
    return V(double(int32_t(~uint32(value.num()))));
}
} // namespace JudasCompiled
