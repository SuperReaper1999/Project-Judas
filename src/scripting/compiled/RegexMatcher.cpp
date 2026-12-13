#include "RegexPattern.h"
#include "Values.h"
#include <algorithm>

namespace JudasCompiled {
namespace {
using MatchOp=RegexProgram::Op;
constexpr size_t maxWorkspace=1<<20;
bool newline(int c) { return c=='\n'||c=='\r'||c==0x2028||c==0x2029; }
} // namespace

bool regexWord(int32_t c,bool unicode,bool fold) {
    if (unicode&&fold) c=regexFold(c,true);
    return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_';
}

RegexMatcher::RegexMatcher(const RegexProgram &p,const icu::UnicodeString &s)
    :program(p),text(s),slots(1+p.captures+p.loops),budget((1u<<22)+size_t(s.length())*8) {}

void RegexMatcher::charge() {
    if (!budget) throw Limit("regular expression operation limit");
    --budget;
}
void RegexMatcher::save(int slot,RegexSpan value) {
    auto &old=slots[slot];
    if (old.start==value.start&&old.end==value.end) return;
    if ((trail.size()+1)*sizeof(Edit)+choices.size()*sizeof(Alternative)>maxWorkspace)
        throw Limit("regular expression backtracking limit");
    trail.push_back({slot,old});
    old=value;
}
void RegexMatcher::restore(size_t checkpoint) {
    while (trail.size()>checkpoint) {
        const auto &edit=trail.back();
        slots[edit.slot]=edit.before;
        trail.pop_back();
    }
}
void RegexMatcher::push(Alternative choice) {
    if ((choices.size()+1)*sizeof(Alternative)+trail.size()*sizeof(Edit)>maxWorkspace)
        throw Limit("regular expression backtracking limit");
    choices.push_back(choice);
}

// No surrogate expansion. Reversing a lookbehind changes only the
// direction we consume the source and visit terms in a sequence.
int32_t RegexMatcher::read(int &position,bool reverse) const {
    if (reverse) {
        if (position<=0) return -1;
        auto c=text[--position];
        if (program.unicode&&U16_IS_TRAIL(c)&&position&&U16_IS_LEAD(text[position-1]))
            return U16_GET_SUPPLEMENTARY(text[--position],c);
        return c;
    }
    if (position>=text.length()) return -1;
    auto c=text[position++];
    if (program.unicode&&U16_IS_LEAD(c)&&position<text.length()&&U16_IS_TRAIL(text[position]))
        return U16_GET_SUPPLEMENTARY(c,text[position++]);
    return c;
}

bool RegexMatcher::single(const Node &node,int &position) {
    int after=position;
    auto c=read(after,node.reverse);
    if (c<0) return false;
    if (node.op==MatchOp::Char) {
        if ((node.fold?regexFold(c,program.unicode):c)!=node.value) return false;
    } else if (node.op==MatchOp::Dot) {
        if (!node.value&&newline(c)) return false;
    } else if (!program.sets[node.value].letters.contains(c)) return false;
    position=after;
    return true;
}

bool RegexMatcher::consumeSet(const Node &node,int &position) {
    const auto &set=program.sets[node.value];
    if (set.words.empty()&&!set.empty) return single(node,position);
    int best=set.empty?position:-1;
    auto accept=[&](int end) {
        if (best>=0) push({node.next,best,trail.size()});
        best=end;
    };
    int after=position;
    auto first=read(after,node.reverse);
    if (first>=0) {
        if (set.letters.contains(first)) accept(after);
        if (node.fold) first=regexFold(first,true);
        const auto it=set.words.find(first);
        if (it!=set.words.end()) for (const auto &word:it->second) {
            int cursor=after;
            size_t i=1;
            for (;i<word.size();++i) {
                charge();
                auto c=read(cursor,node.reverse);
                if (node.fold) c=regexFold(c,true);
                if (c!=int32_t(word[i])) break;
            }
            if (i==word.size()) accept(cursor);
        }
    }
    if (best<0) return false;
    position=best;
    return true;
}

bool RegexMatcher::reference(const Node &node,int &position) {
    for (int index:program.references[node.value]) {
        charge();
        const auto cap=slots[index];
        if (cap.end<0) continue;
        int cursor=node.reverse?cap.end:cap.start;
        const int end=node.reverse?cap.start:cap.end;
        while (cursor!=end) {
            charge();
            const auto a=read(cursor,node.reverse),b=read(position,node.reverse);
            if (a<0||b<0||(node.fold?regexFold(a,program.unicode)!=regexFold(b,program.unicode):a!=b))
                return false;
        }
        return true;
    }
    // An unmatched, forward or still-open capture denotes the empty text.
    return true;
}

// Each pending alternative remembers a cursor and a checkpoint in the
// capture journal. Only assertions recurse and their nesting is bounded by
// the parser. Input length, branches and repetition never grow the C++ stack.
bool RegexMatcher::run(int pc,int &position) {
    const auto base=choices.size(),entry=trail.size();
    while (pc>=0) {
        charge();
        const Node &node=program.nodes[pc];
        pc=node.next;
        bool ok=true;
        switch (node.op) {
        case MatchOp::Char: case MatchOp::Dot: ok=single(node,position); break;
        case MatchOp::Set: ok=consumeSet(node,position); break;
        case MatchOp::Begin: ok=!position||(node.value&&newline(text[position-1])); break;
        case MatchOp::End: ok=position==text.length()||(node.value&&newline(text[position])); break;
        case MatchOp::Boundary: {
            int a=position,b=position;
            bool left=regexWord(read(a,true),program.unicode,node.fold);
            bool right=regexWord(read(b,false),program.unicode,node.fold);
            ok=(left!=right)!=node.negate;
            break;
        }
        case MatchOp::Branch:
            push({pc,position,trail.size()});
            pc=node.child;
            break;
        case MatchOp::Join: break;
        case MatchOp::Open: save(node.value,{position,-1}); break;
        case MatchOp::Close: {
            const int bound=slots[node.value].start;
            save(node.value,{std::min(bound,position),std::max(bound,position)});
            break;
        }
        case MatchOp::Reference: ok=reference(node,position); break;
        case MatchOp::Assertion: {
            const size_t mark=trail.size();
            int cursor=position;
            const bool success=run(node.child,cursor);
            if (node.negate) restore(mark);
            ok=success!=node.negate;
            break;
        }
        case MatchOp::Reset: save(node.value,{0,position}); break;
        case MatchOp::Repeat: {
            const int count=slots[node.value].start;
            if (count<node.low) pc=node.child;
            else if (count<node.high) {
                push({node.lazy?node.child:pc,position,trail.size()});
                if (!node.lazy) pc=node.child;
            }
            break;
        }
        case MatchOp::Enter:
            for (int i=node.firstCapture;i<node.endCapture;++i) { charge(); save(i,{}); }
            save(node.value,{slots[node.value].start,position});
            break;
        case MatchOp::Advance: {
            auto state=slots[node.value];
            // An optional empty iteration must backtrack, even when an
            // alternative could still consume a character.
            if (state.end==position&&state.start>=node.low) ok=false;
            else save(node.value,{state.start+1,position});
            break;
        }
        case MatchOp::Run: {
            // A greedy run of a simple character needs only one pending
            // alternative, even for a long line of matching input.
            const auto &atom=program.nodes[node.child];
            int minimum=position,prior=position,count=0;
            while (count<node.high) {
                charge();
                int before=position;
                if (!single(atom,position)) break;
                prior=before;
                if (++count==node.low) minimum=position;
            }
            if (count<node.low) ok=false;
            else if (count>node.low) push({pc,prior,trail.size(),minimum,node.reverse});
            break;
        }
        }
        if (ok) continue;
        if (choices.size()==base) {
            restore(entry);
            return false;
        }
        auto next=choices.back();
        choices.pop_back();
        restore(next.checkpoint);
        pc=next.pc;
        position=next.position;
        if (next.limit>=0&&position!=next.limit) {
            read(next.position,!next.reverse);
            push(next);
        }
    }
    // A successful lookaround is atomic. Keep its captures but never
    // resume a rejected internal alternative from the outer sequence.
    choices.resize(base);
    return true;
}

bool RegexMatcher::find(int start,bool anchored) {
    restore(0);
    if (program.unicode&&start>0&&start<text.length()&&U16_IS_TRAIL(text[start])&&U16_IS_LEAD(text[start-1]))
        --start;
    for (;;) {
        charge();
        int end=start;
        bool eligible=true;
        if (program.filter>=0) {
            const auto &test=program.nodes[program.filter];
            int candidate=start;
            eligible=test.op==MatchOp::End?(start==text.length()||(test.value&&newline(text[start]))):
                                      single(test,candidate);
        }
        if (eligible&&run(program.first,end)) {
            slots[0]={start,end};
            return true;
        }
        if (anchored||read(start,false)<0) return false;
    }
}
} // namespace JudasCompiled
