#include "Text.h"
#include "Values.h"
#include <algorithm>
#include <limits>
#include <unicode/locid.h>
#include <unicode/regex.h>
#include <unicode/uchar.h>

namespace JudasCompiled {
using V = Value;
using Text = icu::UnicodeString;
namespace {
constexpr int32_t maxText = 1 << 24;

double integer(const V &v) {
    double n = v.num();
    return std::isnan(n) ? 0 : std::trunc(n);
}
int32_t boundary(const V &v, int32_t length, int32_t fallback, bool relative = false) {
    if (v.none()) return fallback;
    auto n = integer(v);
    if (relative && n < 0) n += length;
    return int32_t(std::clamp(n, 0., double(length)));
}
bool space(char16_t ch) {
    return (ch >= 9 && ch <= 13) || ch == 0xfeff || ch == 0x2028 || ch == 0x2029 ||
           u_charType(ch) == U_SPACE_SEPARATOR;
}
void checkTextSize(const Text &s) {
    if (s.isBogus() || s.length() > maxText) throw Limit("string limit exceeded");
}
void verify(UErrorCode status) {
    if (U_SUCCESS(status)) return;
    if (status == U_REGEX_TIME_OUT || status == U_REGEX_STACK_OVERFLOW) throw Limit("regular expression limit");
    fail(std::string("regular expression: ") + u_errorName(status));
}
// ICU's default character classes are Unicode. The ordinary JudasJS digit
// and word escapes are ASCII, including when used inside a character set.
Text patternFor(const std::string &source) {
    std::string out;
    bool inside = false;
    for (size_t i = 0; i < source.size(); ++i) {
        auto ch = source[i];
        if (ch == '\\' && i + 1 < source.size()) {
            auto next = source[++i];
            if (next == 'd' || next == 'D' || next == 'w' || next == 'W') {
                bool complement = next == 'D' || next == 'W';
                if (!inside || complement) out += complement ? "[^" : "[";
                out += next == 'd' || next == 'D' ? "0-9" : "a-zA-Z0-9_";
                if (!inside || complement) out += ']';
            } else {
                out += ch;
                out += next;
            }
        } else {
            if (ch == '[') inside = true;
            if (ch == ']') inside = false;
            out += ch;
        }
    }
    return utf16(out);
}
// Substitute JavaScript's special replacement strings without feeding the
// authored replacement to ICU, which uses different escaping rules.
Text substitute(const Text &replacement, const Text &s, int32_t from, int32_t to, const List &groups) {
    Text result;
    for (int32_t i = 0; i < replacement.length(); ++i) {
        auto ch = replacement.charAt(i);
        if (ch != '$' || i + 1 == replacement.length()) { result.append(ch); continue; }
        auto next = replacement.charAt(i + 1);
        if (next == '$') result.append(u'$');
        else if (next == '&') result.append(s, from, to - from);
        else if (next == 96) result.append(s, 0, from);
        else if (next == 39) result.append(s, to, s.length() - to);
        else if (next >= '0' && next <= '9') {
            size_t index = next - '0';
            int second = replacement.charAt(i + 2) - '0';
            if (second >= 0 && second <= 9 && index * 10 + second < groups.size()) {
                index = index * 10 + second;
                ++i;
            }
            if (!index || index >= groups.size()) { result.append(ch); continue; }
            if (!groups[index].none()) result.append(utf16(groups[index].str()));
        } else { result.append(ch); continue; }
        ++i;
        checkTextSize(result);
    }
    return result;
}
} // namespace

struct RegexProgram {
    std::unique_ptr<icu::RegexPattern> pattern;
};
std::shared_ptr<const RegexProgram> Context::prepareRegex(const std::string &pattern,const std::string &flags) {
    const auto key=std::make_pair(pattern,flags);
    if (auto found=regexPrograms.find(key); found!=regexPrograms.end()) return found->second;
    uint32_t options=0;
    if (flags.find('i')!=std::string::npos) options|=UREGEX_CASE_INSENSITIVE;
    if (flags.find('m')!=std::string::npos) options|=UREGEX_MULTILINE;
    if (flags.find('s')!=std::string::npos) options|=UREGEX_DOTALL;
    auto program=std::make_shared<RegexProgram>();
    UErrorCode status=U_ZERO_ERROR;
    program->pattern.reset(icu::RegexPattern::compile(patternFor(pattern),options,status));
    verify(status);
    if (!program->pattern) throw Limit("regular expression allocation");
    if (regexPrograms.size()<128) regexPrograms.emplace(key,program);
    return program;
}
V Context::regex(const std::string &pattern, const std::string &flags) {
    auto out = make(Kind::RegExp);
    out.ptr->name = pattern;
    out.ptr->builtin = flags;
    out.ptr->store("source",V(pattern),false);
    out.ptr->store("flags",V(flags),false);
    out.ptr->store("global",V(flags.find('g') != std::string::npos),false);
    out.ptr->store("lastIndex",V(0.),false);
    return out;
}
V Context::textMethod(const std::string &name, const V &self, const List &args) {
    const auto first = arg(args,0), second = arg(args,1);
    const bool exec = name == "regex.exec" || name == "regex.test";
    const auto input = exec ? first : self;
    if (!exec && self.empty()) fail("invalid string receiver");
    const auto s = utf16(textOf(input));
    const int32_t n = s.length();
    if (name == "string.trim" || name == "string.trimStart" || name == "string.trimEnd") {
        int32_t left = 0, right = n;
        if (name != "string.trimEnd") while (left < right && space(s[left])) ++left;
        if (name != "string.trimStart") while (right > left && space(s[right-1])) --right;
        return V(utf8(s.tempSubStringBetween(left,right)));
    }
    if (name == "string.toUpperCase" || name == "string.toLocaleUpperCase" ||
        name == "string.toLowerCase" || name == "string.toLocaleLowerCase") {
        auto locale = name.find("Locale") != std::string::npos && !first.none() ?
            icu::Locale(first.str().c_str()) : icu::Locale::getRoot();
        auto result = s;
        if (name.find("Upper") != std::string::npos) result.toUpper(locale);
        else result.toLower(locale);
        return V(utf8(result));
    }
    if (name == "string.padStart" || name == "string.padEnd" || name == "string.repeat") {
        double count = integer(first);
        if (name == "string.repeat") {
            if (count < 0 || !std::isfinite(count) || count*n > maxText) fail("invalid repeat count","RangeError");
            if (!n) return V("");
            Text out;
            for (int32_t i = 0; i < count; ++i) out.append(s);
            return V(utf8(out));
        }
        auto pad = utf16(second.none() ? " " : second.str());
        if (count <= n || pad.isEmpty()) return self;
        if (count > maxText) throw Limit("padding limit exceeded");
        Text prefix;
        while (prefix.length() < count-n)
            prefix.append(pad,0,std::min(pad.length(),int32_t(count)-n-prefix.length()));
        return V(utf8(name == "string.padStart" ? prefix + s : s + prefix));
    }
    if (name == "string.slice" || name == "string.substring") {
        const bool slice = name == "string.slice";
        auto from = boundary(first,n,0,slice), to = boundary(second,n,n,slice);
        if (!slice && from > to) std::swap(from,to);
        return V(utf8(s.tempSubStringBetween(from,std::max(from,to))));
    }
    if (name == "string.charCodeAt" || name == "string.codePointAt" || name == "string.at" || name == "string.charAt") {
        auto i = integer(first);
        if (i < 0 && name == "string.at") i += n;
        if (i < 0 || i >= n) {
            if (name == "string.charAt") return V("");
            if (name == "string.charCodeAt") return V(std::numeric_limits<double>::quiet_NaN());
            return {};
        }
        auto pos = int32_t(i);
        if (name == "string.charCodeAt") return V(double(s[pos]));
        if (name == "string.codePointAt")
            return V(double(U16_IS_TRAIL(s[pos]) ? s[pos] : s.char32At(pos)));
        return V(utf8(s.tempSubString(pos,1)));
    }
    if (name == "string.startsWith" || name == "string.endsWith" || name == "string.includes" ||
        name == "string.indexOf" || name == "string.lastIndexOf") {
        auto needle = utf16(textOf(first));
        bool last = name == "string.lastIndexOf";
        auto pos = last && std::isnan(second.num()) ? n :
                   boundary(second,n,last || name == "string.endsWith" ? n : 0);
        if (name == "string.startsWith") return V(s.compare(pos,needle.length(),needle) == 0);
        if (name == "string.endsWith")
            return V(pos >= needle.length() && s.compare(pos-needle.length(),needle.length(),needle) == 0);
        auto index = needle.isEmpty() ? pos : last ?
            s.lastIndexOf(needle,0,std::min(n,pos+needle.length())) : s.indexOf(needle,pos);
        if (name == "string.includes") return V(index >= 0);
        return V(double(index));
    }
    const bool split = name == "string.split";
    const bool replace = name == "string.replace" || name == "string.replaceAll";
    const bool search = name == "string.search";
    const auto count = split && !second.none() ? uint32(second.num()) : UINT32_MAX;
    if (split && count == 0) return array({});
    if (split && first.none()) return array({self});
    if (split && first.type == Tag::String && first.text.empty()) {
        // Splitting on empty text uses UTF-16 units, including lone halves.
        const auto length = std::min(count,uint32_t(n));
        if (length>maxArray) throw Limit("string result limit");
        List parts;
        parts.reserve(length);
        for (uint32_t i=0;i<length;++i) parts.emplace_back(utf8(s.tempSubString(int32_t(i),1)));
        return array(std::move(parts));
    }
    V re = exec ? self : first;
    const bool literal = !re.kind(Kind::RegExp);
    if (exec && literal) fail("invalid regular expression receiver");
    if (literal && (search || name == "string.match"))
        fail("search and match require an authored regular expression");
    const auto flags = literal ? "" : re.ptr->builtin;
    bool global = flags.find('g') != std::string::npos;
    if (name == "string.replaceAll" && !literal && !global) fail("replaceAll requires a global pattern");
    const bool all = split || (!exec && !search && (global || name == "string.replaceAll"));
    UErrorCode status = U_ZERO_ERROR;
    std::shared_ptr<const RegexProgram> program;
    std::unique_ptr<icu::RegexMatcher> matcher;
    if (literal) {
        auto pattern=utf16(textOf(re));
        uint32_t options=UREGEX_LITERAL;
        if (pattern.isEmpty()) {
            options=0;
            pattern=utf16("(?:)");
        }
        matcher=std::make_unique<icu::RegexMatcher>(pattern,s,options,status);
    } else {
        program=prepareRegex(re.ptr->name,flags);
        matcher.reset(program->pattern->matcher(s,status));
    }
    verify(status);
    if (!matcher) throw Limit("regular expression matcher allocation");
    auto &match=*matcher;
    match.setTimeLimit(250,status);
    match.setStackLimit(1<<20,status);
    verify(status);
    bool found;
    if (exec && global) {
        auto from = std::max(0.,integer(get({re,V("lastIndex")})));
        found = from <= n && match.find(int64_t(from),status);
    } else {
        if (global && !split && !search) put({{re,V("lastIndex")},V(0.)});
        found = match.find(status);
    }
    verify(status);
    if (exec && global) put({{re,V("lastIndex")},V(found ? double(match.end(status)) : 0.)});
    if (name == "regex.test") return V(found);
    if (search) return V(found ? double(match.start(status)) : -1.);
    if (split && n == 0) return found ? array({}) : array({self});
    Text result;
    List out;
    int32_t previous = 0;
    while (found) {
        step();
        const auto start = match.start(status), end = match.end(status);
        List groups;
        for (int32_t i = 0; i <= match.groupCount(); ++i)
            groups.push_back(match.start(i,status) < 0 ? V{} : V(utf8(match.group(i,status))));
        verify(status);
        if (split) {
            if (end != previous && !(start == end && end == n)) {
                out.emplace_back(utf8(s.tempSubStringBetween(previous,start)));
                for (size_t i = 1; i < groups.size() && out.size() < count; ++i) out.push_back(groups[i]);
                previous = end;
                if (out.size() >= count) return array(std::move(out));
            }
        } else if (replace) {
            result.append(s,previous,start-previous);
            if (callable(second)) {
                groups.emplace_back(double(start));
                groups.emplace_back(utf8(s));
                result.append(utf16(textOf(invoke(second,{},groups))));
            } else result.append(substitute(utf16(second.str()),s,start,end,groups));
            checkTextSize(result);
            previous = end;
        } else if (!all) {
            auto values = array(std::move(groups));
            values.ptr->store("index",V(double(start)));
            values.ptr->store("input",V(utf8(s)));
            values.ptr->store("groups",{});
            return values;
        } else out.push_back(groups.front());
        if (out.size() >= maxArray) throw Limit("string result limit");
        if (!all) break;
        found = match.find(status);
        verify(status);
    }
    if (split) out.emplace_back(utf8(s.tempSubString(previous)));
    if (replace) {
        result.append(s,previous,n-previous);
        checkTextSize(result);
        return V(utf8(result));
    }
    return out.empty() ? nullValue : array(std::move(out));
}
} // namespace JudasCompiled
