#include "Values.h"
#include "Text.h"
#include <optional>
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
// The player resolves a whole-minute offset, even for historical zones
// whose UTC offset included seconds. Apply the same offset to every field.
int localMinutes(double value) {
    const auto stamp=std::time_t(value/1000.);
    std::tm local{};
    if (!localtime_r(&stamp,&local)) throw Limit("timezone lookup failed");
    return int(local.tm_gmtoff/60);
}
Parts decompose(double value,bool local) {
    const int offset=local?localMinutes(value):0;
    value+=offset*60000.;
    const auto seconds=std::time_t(std::floor(value/1000.));
    std::tm time{};
    if (!gmtime_r(&seconds,&time)) throw Limit("calendar conversion failed");
    return {{double(time.tm_year+1900),double(time.tm_mon),double(time.tm_mday),
             double(time.tm_hour),double(time.tm_min),double(time.tm_sec),value-1000.*double(seconds)},
            time.tm_wday,offset};
}
// Normalize month and day overflow in UTC before resolving a local wall
// time. No process-wide mutation of TZ or timezone state is required.
double compose(Fields f,bool local,bool historical=false) {
    for (double &x:f) {
        if (!std::isfinite(x)) return invalid;
        x=std::trunc(x);
    }
    if (historical&&f[0]>=0&&f[0]<100) f[0]+=1900;
    const double y=f[0]+std::floor(f[1]/12.);
    if (y < -271821 || y > 275760) return invalid;
    auto month=std::fmod(f[1],12.);
    if (month<0) month+=12;
    std::tm t{};
    t.tm_year=int(y)-1900;
    t.tm_mon=int(month);
    t.tm_mday=1;
    errno=0;
    const auto first=timegm(&t);
    if (first==-1&&errno==EOVERFLOW) return invalid;
    const auto days=double(first)/86400.+f[2]-1;
    const auto clock=f[3]*3600000.+f[4]*60000.+f[5]*1000.+f[6];
    const auto value=days*86400000.+clock;
    if (!local) return clip(value);
    if (!(std::abs(value)<=maxTime+86400000.)) return invalid;
    // Resolve the zone at normalized wall time, including the repeated
    // hour at a daylight saving transition.
    return clip(value-60000.*localMinutes(value));
}

// Date's legacy input has intentionally different rules from ISO. Only a
// syntactic miss should try the other grammar; an out-of-range ISO value
// (e.g. 24:01) must stay invalid. Neither grammar uses the process locale.
struct DateText {
    std::string_view rest;
    bool eat(char ch) {
        if (rest.empty()||rest.front()!=ch) return false;
        rest.remove_prefix(1);
        return true;
    }
    bool word(std::string_view spelling) {
        if (rest.size()<spelling.size()) return false;
        const auto upper=[](char c){return c>='a'&&c<='z'?c-'a'+'A':int(c);};
        for (size_t i=0;i<spelling.size();++i)
            if (upper(rest[i])!=upper(spelling[i])) return false;
        rest.remove_prefix(spelling.size());
        return true;
    }
    bool digit() const { return !rest.empty()&&rest.front()>='0'&&rest.front()<='9'; }
    int read(size_t width=0,bool exact=true) {
        int value=0;
        size_t count=0;
        while (digit()&&(!width||count<width)) {
            if (value>=100000000) return -1;
            value=value*10+(rest.front()-'0');
            rest.remove_prefix(1);
            ++count;
        }
        return !count||(exact&&count<width)?-1:value;
    }
    bool seconds(Fields& f,bool exact) {
        // Legacy hour/minute text needs a space before another field,
        // whereas the ISO grammar permits an immediately adjacent zone.
        if (!eat(':')) return exact||rest.empty()||rest.front()==' ';
        f[5]=read(2,exact);
        if (f[5]<0) return false;
        if (!eat('.')&&!eat(',')) return true;
        if (!digit()) return !exact;
        int scale=100;
        f[6]=0;
        for (int i=0;i<9&&digit();++i) {
            f[6]+=scale*(rest.front()-'0');
            scale/=10;
            rest.remove_prefix(1);
        }
        return true;
    }
    // Called after the sign. A compact zone may include minutes.
    int offset(bool exact) {
        auto size=rest.size();
        int hour=read();
        size-=rest.size();
        if (hour<0||(exact&&size!=2&&size!=4)) return -1;
        while (size>4) { hour/=100; size-=2; }
        int minute=0;
        if (size>2) { minute=hour%100; hour/=100; }
        else if (eat(':')) minute=read(2);
        return hour>23||minute<0||minute>59?-1:hour*60+minute;
    }
    static double finish(const Fields& f,bool local,int offset) {
        if (f[1]<0||f[1]>11||f[2]<1||f[2]>31||f[3]<0||f[3]>24||
            f[4]<0||f[4]>59||f[5]<0||f[5]>59||
            (f[3]==24&&(f[4]||f[5]||f[6]))) return invalid;
        return compose(f,local)-offset*60000.;
    }
    std::optional<double> iso() {
        Fields f=epoch;
        const bool negative=eat('-');
        const bool expanded=negative||eat('+');
        int year=read(expanded?6:4);
        if (year<0||(negative&&!year)) return {};
        f[0]=negative?-year:year;
        if (eat('-')) {
            f[1]=read(2)-1;
            if (f[1]<0) return {};
            if (eat('-')) {
                f[2]=read(2);
                if (f[2]<1) return {};
            }
        }
        const bool clock=eat('T');
        if (clock) {
            f[3]=read(2);
            if (f[3]<0||!eat(':')) return invalid;
            f[4]=read(2);
            if (f[4]<0) return invalid;
            if (!seconds(f,true)) return {};
        }
        if (rest.empty()) return finish(f,clock,0);
        int minutes=0;
        if (!eat('Z')) {
            const bool west=eat('-');
            if (!west&&!eat('+')) return {};
            minutes=offset(true);
            if (minutes<0) return {};
            if (west) minutes=-minutes;
        }
        if (!rest.empty()) return {};
        return finish(f,false,minutes);
    }
    void skipTo(std::string_view stops) {
        rest.remove_prefix(std::min(rest.size(),rest.find_first_of(stops)));
    }
    bool comment() {
        size_t depth=1;
        while (!rest.empty()) {
            if (eat('(')) ++depth;
            else if (eat(')')) { if (!--depth) return true; }
            else rest.remove_prefix(1);
        }
        return false;
    }
    int monthName() {
        for (int i=0;i<12;++i) if (word(months[i])) {
            skipTo("0123456789 -/(");
            return i;
        }
        return -1;
    }
    std::optional<int> zoneName() {
        static constexpr struct { std::string_view abbreviation; int hours; } zones[]={
            {"UTC",0},{"UT",0},{"GMT",0},{"Z",0},{"WET",0},{"WEST",1},
            {"CET",1},{"CEST",2},{"EET",2},{"EEST",3},{"EDT",-4},
            {"EST",-5},{"CDT",-5},{"CST",-6},{"MDT",-6},{"MST",-7},
            {"PDT",-7},{"PST",-8}
        };
        for (auto zone:zones) if (word(zone.abbreviation)) return zone.hours*60;
        return {};
    }
    double calendar() {
        Fields f={2001,0,1,0,0,0,0};
        int parts[3]{}, count=0;
        bool year=false, month=false, clock=false;
        std::optional<int> zone;
        auto shortYear=[](int n){return n+(n<50?2000:n<100?1900:0);};
        while (!rest.empty()) {
            if (eat(' ')) continue;
            if (digit()) {
                const auto size=rest.size();
                int n=read();
                if (n<0) {
                    // A leading word is ignored in calendar text. An
                    // overlong decimal token is not a numeric field.
                    if (year||month||clock||count) return invalid;
                    skipTo(" -/(");
                } else if (eat(':')) {
                    f[3]=n;
                    f[4]=read(2,false);
                    if (f[4]<0||!seconds(f,false)) return invalid;
                    clock=true;
                } else if (size-rest.size()>2||!n||n>31) {
                    f[0]=size-rest.size()>2?n:shortYear(n);
                    year=true;
                } else {
                    if (count==3) return invalid;
                    parts[count++]=n;
                }
            } else if (rest.front()=='-'||rest.front()=='+') {
                const bool negative=rest.front()=='-';
                rest.remove_prefix(1);
                auto copy=*this;
                const int minutes=clock?copy.offset(false):-1;
                if (minutes>=0) {
                    rest=copy.rest;
                    zone=negative?-minutes:minutes;
                } else if (digit()) {
                    int n=read();
                    if (n<0||(negative&&!n)) return invalid;
                    year=true;
                    f[0]=negative?-n:n;
                }
            } else if (eat('(')) {
                if (!comment()) return invalid;
            } else if (int m=monthName();m>=0) {
                month=true;
                f[1]=m;
            } else if (clock&&word("pm")) {
                if (f[3]!=12) f[3]+=12;
                continue;
            } else if (clock&&word("am")) {
                if (f[3]>12) return invalid;
                if (f[3]==12) f[3]=0;
                continue;
            } else if (const auto named=zoneName()) {
                zone=named;
                continue;
            } else {
                if (rest.front()==')'||year||month||clock||count) return invalid;
                skipTo(" -/(");
            }
            while (eat('-')||eat('/')||eat(',')||eat('.')) {}
        }
        // Fill unlabelled fields in month/day/year order. An explicit
        // month (e.g. "14 Dec 26") leaves only the day and year.
        if (count+year+month>3||(!count&&!year)) return invalid;
        int i=0;
        if (i<count&&!month) f[1]=parts[i++]-1;
        if (i<count) f[2]=parts[i++];
        if (i<count) f[0]=shortYear(parts[i]);
        return finish(f,!zone,zone.value_or(0));
    }
};
double parseDate(const std::string& text) {
    // The reference parser consumes at most 127 UTF-16 code units. Read
    // only a bounded prefix, even when a script passes a very long string.
    auto input=std::string_view(text).substr(0,127);
    std::string normalized;
    if (!asciiOnly(input)) {
        auto units=utf16(text.substr(0,127*4));
        for (int i=0;i<std::min(127,units.length());++i) {
            const auto ch=units[i];
            normalized+=ch==0x2212?'-':ch<128?char(ch):'x';
        }
        input=normalized;
    }
    input=input.substr(0,input.find('\0'));
    if (auto d=DateText{input}.iso()) return *d;
    return DateText{input}.calendar();
}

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
    if (name=="Date.parse") return V(parseDate(textOf(first)));
    auto number=[&](const V &v){ return primitive(v).num(); };
    if (name=="Date"||name=="Date.UTC") {
        const bool utc=name=="Date.UTC";
        if (!utc&&newTarget().none()) return V(render("toString",now()));
        double value;
        if (args.empty()) value=utc?invalid:now();
        else if (!utc&&args.size()==1) {
            auto input=first.kind(Kind::Date)?first.ptr->backing:primitive(first,Hint::Default);
            value=clip(input.type==Tag::String?parseDate(input.text()):input.num());
        } else {
            Fields input=epoch;
            for (size_t i=0;i<std::min(input.size(),args.size());++i) {
                input[i]=number(args[i]);
                if (!std::isfinite(input[i])) break;
            }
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
    // setYear converts its argument before reading the old calendar fields.
    // Other setters take the snapshot first. Coercion may mutate this Date.
    const auto legacyYear=method=="setYear"?number(first):0.;
    if (std::isnan(legacyYear)) return time=V(invalid);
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
    if (args.empty()) return time=V(invalid);
    parts.values[start]=legacy?legacyYear:number(first);
    for (size_t i=start+1;i<upper&&i-start<args.size();++i) parts.values[i]=number(args[i-start]);
    // Every supplied field above is converted, including after a failed
    // conversion. A nonfinite field returns NaN without overwriting the
    // receiver, which may have been changed by a conversion.
    if (!valid&&start!=0) return V(invalid);
    for (size_t i=start;i<upper;++i)
        if (!std::isfinite(parts.values[i])) return V(invalid);
    return time=V(compose(parts.values,local,legacy));
}
} // namespace JudasCompiled
