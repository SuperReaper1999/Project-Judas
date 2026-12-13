#include "Values.h"
#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <limits>

namespace JudasCompiled {
namespace {
using V=Value;
constexpr double invalid=std::numeric_limits<double>::quiet_NaN(),maxTime=8.64e15;
using Fields=std::array<double,7>; // year, zero-based month, day, hour, minute, second, millisecond
constexpr Fields epoch={1970,0,1,0,0,0,0};
constexpr const char *fields[]={"FullYear","Month","Date","Hours","Minutes","Seconds","Milliseconds"};
constexpr const char *weekdays[]={"Sun","Mon","Tue","Wed","Thu","Fri","Sat"};
constexpr const char *months[]={"Jan","Feb","Mar","Apr","May","Jun","Jul","Aug","Sep","Oct","Nov","Dec"};

double clip(double n) { return std::abs(n)<=maxTime?std::trunc(n)+0.:invalid; }
double now() {
    return double(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count());
}

struct Parts {
    Fields values=epoch;
    int weekday=0,offset=0;
};
Parts decompose(double value,bool local) {
    const auto seconds=std::time_t(std::floor(value/1000.));
    std::tm time{};
    if (!(local?localtime_r(&seconds,&time):gmtime_r(&seconds,&time))) throw Limit("calendar conversion failed");
    return {{double(time.tm_year+1900),double(time.tm_mon),double(time.tm_mday),
             double(time.tm_hour),double(time.tm_min),double(time.tm_sec),value-1000.*double(seconds)},
            time.tm_wday,int(time.tm_gmtoff/60)};
}
// Normalize month and day overflow in UTC before resolving a local wall
// time. No process-wide mutation of TZ or timezone state is required.
double compose(Fields f,bool local,bool historical=false) {
    for (double &x:f) {
        if (!std::isfinite(x)) return invalid;
        x=std::trunc(x);
    }
    if (historical&&f[0]>=0&&f[0]<100) f[0]+=1900;
    const auto years=std::floor(f[1]/12.);
    const double y=f[0]+years,month=f[1]-12.*years;
    if (!(std::abs(y)<=1000000&&month>=0&&month<12)) return invalid;
    std::tm t{};
    t.tm_year=int(y)-1900;
    t.tm_mon=int(month);
    t.tm_mday=1;
    errno=0;
    const auto first=timegm(&t);
    if (first==-1&&errno==EOVERFLOW) return invalid;
    const double value=1000.*double(first)+(f[2]-1)*86400000.+f[3]*3600000.+f[4]*60000.+f[5]*1000.+f[6];
    if (!local) return clip(value);
    if (!(std::abs(value)<=maxTime+86400000.)) return invalid;
    const auto seconds=std::time_t(std::floor(value/1000.));
    // The mixed player queries the offset at the normalized wall time,
    // including during the repeated hour at a daylight saving transition.
    if (!localtime_r(&seconds,&t)) return invalid;
    return clip(value-60000.*double(t.tm_gmtoff/60));
}

struct Iso {
    std::string_view text;
    size_t pos=0;
    bool take(char ch) {
        if (pos>=text.size()||text[pos]!=ch) return false;
        ++pos;
        return true;
    }
    int digit() const {
        if (pos>=text.size()||text[pos]<'0'||text[pos]>'9') return -1;
        return text[pos]-'0';
    }
    int number(unsigned width) {
        int n=0;
        for (unsigned j=0;j<width;++j) {
            if (digit()<0) return -1;
            n=n*10+digit();
            ++pos;
        }
        return n;
    }
    // Accept the canonical text produced by both toString and toUTCString.
    // Avoid locale-dependent strptime and platform-specific year ranges.
    double calendar() {
        Fields f=epoch;
        pos=3;
        const bool utc=take(',');
        if (!take(' ')) return invalid;
        if (utc) {
            f[2]=number(2);
            if (!take(' ')) return invalid;
        }
        auto part=text.substr(pos,3);
        auto month=std::find(std::begin(months),std::end(months),part);
        if (month==std::end(months)) return invalid;
        f[1]=double(month-std::begin(months));
        pos+=3;
        if (!take(' ')) return invalid;
        if (!utc) {
            f[2]=number(2);
            if (!take(' ')) return invalid;
        }
        const bool negative=take('-');
        int year=number(4);
        if (year<0) return invalid;
        for (int i=0;i<2&&digit()>=0;++i) {
            year=10*year+digit();
            ++pos;
        }
        f[0]=negative?-year:year;
        if (!utc&&pos==text.size()&&f[2]>=1&&f[2]<=31) return compose(f,true);
        if (!take(' ')) return invalid;
        f[3]=number(2);
        if (!take(':')) return invalid;
        f[4]=number(2);
        if (!take(':')) return invalid;
        f[5]=number(2);
        if (f[2]<1||f[2]>31||f[3]<0||f[3]>23||f[4]<0||f[4]>59||f[5]<0||f[5]>59||
            text.substr(pos,4)!=" GMT") return invalid;
        pos+=4;
        if (!utc) {
            const bool minus=take('-');
            if (!minus&&!take('+')) return invalid;
            auto h=number(2),m=number(2);
            if (h<0||h>23||m<0||m>59) return invalid;
            f[4]+=(minus?1:-1)*(60*h+m);
        }
        return pos==text.size()?compose(f,false):invalid;
    }
    double parse() {
        if (text.size()>=15&&std::find(std::begin(weekdays),std::end(weekdays),text.substr(0,3))!=std::end(weekdays))
            return calendar();
        Fields f=epoch;
        bool negative=take('-'),expanded=negative||take('+');
        auto y=number(expanded?6:4);
        if (y<0||(negative&&!y)) return invalid;
        f[0]=negative?-y:y;
        if (take('-')) {
            f[1]=number(2)-1;
            if (take('-')) f[2]=number(2);
        }
        bool time=take('T')||take('t')||take(' ');
        if (time) {
            f[3]=number(2);
            if (!take(':')) return invalid;
            f[4]=number(2);
            if (take(':')) {
                f[5]=number(2);
                if (take('.')) {
                    if (digit()<0) return invalid;
                    int place=100;
                    while (digit()>=0) {
                        f[6]+=digit()*place;
                        place/=10;
                        ++pos;
                    }
                }
            }
        }
        if (f[1]<0||f[1]>11||f[2]<1||f[2]>31||f[3]<0||f[3]>24||f[4]<0||f[4]>59||f[5]<0||f[5]>59||
            (f[3]==24&&(f[4]||f[5]||f[6]))) return invalid;
        if (pos==text.size()) return compose(f,time);
        if (!take('Z')&&!take('z')) {
            bool minus=take('-');
            if (!minus&&!take('+')) return invalid;
            auto h=number(2);
            take(':');
            auto m=number(2);
            if (h<0||h>23||m<0||m>59) return invalid;
            f[4]+=(minus?1:-1)*(60*h+m);
        }
        return pos==text.size()?compose(f,false):invalid;
    }
};

std::string render(const std::string &method,double value) {
    const bool iso=method=="toISOString",gmt=method=="toUTCString"||method=="toGMTString";
    if (!std::isfinite(value)) {
        if (iso) fail("invalid time value","RangeError");
        return "Invalid Date";
    }
    auto p=decompose(value,!gmt&&!iso);
    auto fields=p.values;
    const int year=int(fields[0]),month=int(fields[1]),day=int(fields[2]);
    const int hour=int(fields[3]),minute=int(fields[4]),second=int(fields[5]),ms=int(fields[6]);
    char buffer[96]{};
    if (iso) {
        const char *format=year<0||year>9999?"%+07d-%02d-%02dT%02d:%02d:%02d.%03dZ":"%04d-%02d-%02dT%02d:%02d:%02d.%03dZ";
        std::snprintf(buffer,sizeof(buffer),format,year,month+1,day,hour,minute,second,ms);
        return buffer;
    }
    if (gmt) {
        std::snprintf(buffer,sizeof(buffer),"%s, %02d %s %0*d %02d:%02d:%02d GMT",weekdays[p.weekday],day,
                      months[month],4+(year<0),year,hour,minute,second);
        return buffer;
    }
    char date[60]{},time[60]{};
    if (method.rfind("toLocale",0)==0) {
        std::snprintf(date,sizeof(date),"%02d/%02d/%0*d",month+1,day,4+(year<0),year);
        std::snprintf(time,sizeof(time),"%02d:%02d:%02d %cM",(hour+11)%12+1,minute,second,hour<12?'A':'P');
    } else {
        std::snprintf(date,sizeof(date),"%s %s %02d %0*d",weekdays[p.weekday],months[month],day,4+(year<0),year);
        std::snprintf(time,sizeof(time),"%02d:%02d:%02d GMT%c%02d%02d",hour,minute,second,p.offset<0?'-':'+',
            std::abs(p.offset)/60,std::abs(p.offset)%60);
    }
    if (method.find("DateString")!=std::string::npos) return date;
    if (method.find("TimeString")!=std::string::npos) return time;
    return std::string(date)+(method=="toLocaleString"?", ":" ")+time;
}
} // namespace

void Context::installDate() {
    auto ctor=builtin("Date"),proto=make();
    global.ptr->store("Date",ctor,false);
    ctor.ptr->store("prototype",proto,false);
    ctor.ptr->own("prototype")->configurable=ctor.ptr->own("prototype")->writable=false;
    proto.ptr->store("constructor",ctor,false);
    for (const char *name:{"now","parse","UTC"}) ctor.ptr->store(name,builtin(std::string("Date.")+name),false);
    auto method=[&](const std::string &key){proto.ptr->store(key,builtin("date."+key),false);};
    for (const char *key:{"getTime","setTime","getYear","setYear","getDay","getUTCDay","valueOf","getTimezoneOffset",
            "toJSON","toISOString","toUTCString","toString","toDateString","toTimeString",
            "toLocaleDateString","toLocaleTimeString","toLocaleString"}) method(key);
    for (const char *prefix:{"get","getUTC","set","setUTC"})
        for (const auto field:fields) method(std::string(prefix)+field);
    proto.ptr->store("toGMTString",builtin("date.toUTCString"),false);
    proto.ptr->store(primitiveKey,builtin("date.primitive"),false);
    proto.ptr->own(primitiveKey)->writable=false;
}
V Context::dateMethod(const std::string &name,const V &self,const List &args) {
    const auto first=arg(args,0);
    if (name=="Date.now") return V(now());
    if (name=="Date.parse") return V(Iso{textOf(first)}.parse());
    auto number=[&](const V &v){ return primitive(v).num(); };
    if (name=="Date"||name=="Date.UTC") {
        const bool utc=name=="Date.UTC";
        if (!utc&&newTarget().none()) return V(render("toString",now()));
        double value;
        if (args.empty()) value=utc?invalid:now();
        else if (!utc&&args.size()==1) {
            auto input=first.kind(Kind::Date)?first.ptr->backing:primitive(first,Hint::Default);
            value=input.type==Tag::String?Iso{input.text()}.parse():clip(input.num());
        } else {
            Fields input=epoch;
            for (size_t i=0;i<std::min(input.size(),args.size());++i) input[i]=number(args[i]);
            value=compose(input,!utc,true);
        }
        if (utc) return V(value);
        self.ptr->kind=Kind::Date;
        self.ptr->backing=V(value);
        return self;
    }
    auto method=name.substr(5);
    if (method=="primitive") {
        if (!self.ptr||first.type!=Tag::String||(first.text()!="default"&&first.text()!="number"&&first.text()!="string"))
            fail("invalid date conversion");
        return ordinaryPrimitive(self,first.text()=="number"?Hint::Number:Hint::String);
    }
    if (method=="toJSON") {
        if (self.empty()) fail("invalid JSON receiver");
        auto object=box(self);
        const auto value=primitive(object);
        if (value.type==Tag::Number&&!std::isfinite(value.number)) return nullValue;
        return invoke(get({object,V("toISOString")}),object,{});
    }
    if (!self.kind(Kind::Date)) fail("invalid Date receiver");
    auto &time=self.ptr->backing;
    const bool valid=std::isfinite(time.number);
    if (method=="valueOf"||method=="getTime") return time;
    if (method=="setTime") return time=V(clip(number(first)));
    if (method.rfind("to",0)==0) return V(render(method,time.number));
    const bool local=method.compare(3,3,"UTC")!=0;
    auto parts=valid?decompose(time.number,local):Parts{};
    if (method=="getTimezoneOffset") return V(valid?double(-parts.offset):invalid);
    const bool write=method.rfind("set",0)==0;
    const auto key=method.substr(local?3:6);
    if (key=="Day") return V(valid?double(parts.weekday):invalid);
    const bool legacy=key=="Year";
    const auto pos=std::find(std::begin(fields),std::end(fields),legacy?"FullYear":key);
    if (pos==std::end(fields)) fail("invalid Date method");
    const auto start=size_t(pos-std::begin(fields));
    if (!write) return V(valid?parts.values[start]-(legacy?1900:0):invalid);
    const auto upper=legacy?1u:start<3?3u:7u;
    parts.values[start]=number(first);
    for (size_t i=start+1;i<upper&&i-start<args.size();++i) parts.values[i]=number(args[i-start]);
    if (!valid&&start!=0) return V(invalid);
    return time=V(compose(parts.values,local,legacy));
}
} // namespace JudasCompiled
