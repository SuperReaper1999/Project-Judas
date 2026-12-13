#pragma once
// ABI between generated source-host modules and the desktop debugger. No
// editor types, user lookups or generated probes in a fixed game export.
#include "Values.h"

namespace JudasCompiled {
struct DebugName {
    const char *name;
    unsigned depth, index;
};
struct DebugActivation;
struct DebugSession {
    using Hook = void (*)(DebugSession &, DebugActivation &, const Fault *);
    Hook hook = nullptr;
    DebugActivation *top = nullptr;
    bool breakOnException = false;
};

// The caller's locals must remain readable during nested callbacks, including
// calls from an accessor or a native service. The lexical parent of a stack
// frame is borrowed for its activation. A captured loop scope can be replaced
// by the increment expression, so pin the most recent one until the next site.
struct DebugActivation {
    DebugSession *session;
    DebugActivation *caller = nullptr;
    const char *file, *function;
    std::string_view source;
    unsigned depth = 1;
    int line, column;
    const DebugName *names = nullptr;
    const Value *locals = nullptr, *parent = nullptr;
    std::shared_ptr<Object> scope;
    int lastStopLine = 0;
    bool explicitBreak = false;

    DebugActivation(Context &c, const char *file, const char *function, std::string_view source,
                    int line, int column)
        : session(c.debugger), file(file), function(function), source(source), line(line), column(column) {
        if (session) {
            caller = session->top;
            if (caller) depth = caller->depth + 1;
            session->top = this;
        }
    }
    ~DebugActivation() {
        if (session) session->top = caller;
    }
    DebugActivation(const DebugActivation &) = delete;
    void bind(const Value &frame) {
        scope = frame.ptr;
        locals = scope->items.data();
        parent = &scope->parent;
    }
    template<size_t N> void bind(const LocalFrame<N> &frame) {
        locals = frame.items.data();
        parent = &frame.parent;
    }
    template<class Frame>
    void point(const Frame &frame, const DebugName *bindings, int row, int col, bool force = false) {
        if (!session) return;
        bind(frame);
        names = bindings;
        line = row;
        column = col;
        if (force || lastStopLine != line) {
            lastStopLine = line;
            explicitBreak = force;
            session->hook(*session, *this, nullptr);
        }
    }
    void raised(Fault &fault) {
        if (session && session->breakOnException && !fault.reported) {
            fault.reported = true;
            session->hook(*session, *this, &fault);
        }
    }
};
} // namespace JudasCompiled
