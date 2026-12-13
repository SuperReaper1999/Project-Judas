#pragma once
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include <unicode/uniset.h>

namespace JudasCompiled {
// Indices always refer to UTF-16 units, including for Unicode patterns.
struct RegexSpan {
    int32_t start=-1,end=-1;
};

struct RegexProgram {
    enum class Op {
        Char, Set, Dot, Begin, End, Boundary, Reference,
        Branch, Join, Open, Close, Assertion,
        Reset, Repeat, Enter, Advance, Run
    };
    struct Node {
        Op op;
        int next=-1,child=-1;
        int value=0,low=0,high=0;
        int firstCapture=0,endCapture=0;
        bool reverse=false,fold=false,negate=false,lazy=false;
    };
    struct CharacterSet {
        icu::UnicodeSet letters;
        // Optional v-mode words, indexed by first character in matching
        // order. A shorter alternative remains available on backtracking.
        std::map<int32_t,std::vector<std::u32string>> words;
        bool empty=false;
    };
    std::vector<Node> nodes;
    std::vector<CharacterSet> sets;
    std::vector<std::pair<std::string,int>> names;
    std::vector<std::vector<int>> references;
    int first=-1,filter=-1,captures=0,loops=0;
    bool unicode=false;
    size_t units=0;
};

std::shared_ptr<const RegexProgram> compilePattern(const std::string &source,const std::string &flags);
int32_t regexFold(int32_t c,bool unicode);
bool regexWord(int32_t c,bool unicode,bool fold);

// Created once per operation. Patterns are immutable and can be shared
// across reentrant calls, but backtracking state and limits cannot.
class RegexMatcher {
    using Node=RegexProgram::Node;
    struct Edit { int slot; RegexSpan before; };
    struct Alternative {
        int pc,position;
        size_t checkpoint;
        int limit=-1;
        bool reverse=false;
    };
    const RegexProgram &program;
    const icu::UnicodeString &text;
    std::vector<RegexSpan> slots;
    std::vector<Edit> trail;
    std::vector<Alternative> choices;
    size_t budget;
    void charge();
    void save(int slot,RegexSpan value);
    void restore(size_t checkpoint);
    void push(Alternative alternative);
    int32_t read(int &position,bool reverse) const;
    bool single(const Node &node,int &position);
    bool consumeSet(const Node &node,int &position);
    bool reference(const Node &node,int &position);
    bool run(int pc,int &position);
public:
    RegexMatcher(const RegexProgram &program,const icu::UnicodeString &input);
    bool find(int start,bool anchored);
    RegexSpan capture(size_t index) const { return slots[index]; }
};
} // namespace JudasCompiled
