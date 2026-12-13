#include "NativeDebugger.h"
#include "Errors.h"
#include <cstdio>

namespace JudasCompiled {
namespace {
struct Snapshot {
    using Variables = std::vector<ScriptDebugVariable>;
    static constexpr size_t maxNodes = 512;
    size_t nodes = 0;

    // The world stays suspended throughout capture. Store a sibling list and
    // index rather than a pointer to an element that can move as we append.
    // Each parent list is complete before we expand any of its children.
    struct Expansion {
        Variables *siblings;
        size_t index;
        const Value *value;
        unsigned depth;
    };
    std::vector<Expansion> pending;

    // Inspect storage, never Context::get(), ownKeys(), toString() or a live
    // export getter. All text is copied before the editor can change a file.
    static std::string Preview(const Value &value) {
        if (value.type == Tag::Uninitialized) return "<uninitialized>";
        if (value.type == Tag::Symbol) return "<symbol>";
        if (value.type == Tag::String) return "\"" + value.text().substr(0, 1024) + "\"";
        if (value.type == Tag::Integer) return value.text().substr(0, 1024) + "n";
        if (!value.ptr) return value.str();
        if (value.kind(Kind::Proxy)) return "<proxy: not evaluated>";
        if (callable(value)) return "<function>";
        return value.kind(Kind::Array) ? "Array" : "Object";
    }

    void Add(Variables &out, std::string name, const Value &value, unsigned depth) {
        if (depth < 3 && value.ptr && !value.kind(Kind::Proxy) && !callable(value))
            pending.push_back({&out, out.size(), &value, depth});
        out.push_back({std::move(name), Preview(value), {}});
        ++nodes;
    }

    void Expand(Expansion task) {
        auto &children = (*task.siblings)[task.index].children;
        const auto &value = *task.value;
        const auto &object = *value.ptr;
        auto full = [&] { return nodes >= maxNodes || children.size() >= 32; };
        if (value.kind(Kind::Array) || value.kind(Kind::Arguments)) {
            for (size_t i = 0; i < object.items.size() && !full(); ++i) {
                if (object.items[i].type == Tag::Hole) continue;
                Add(children, std::to_string(i), object.items[i], task.depth + 1);
            }
            if (!full()) {
                children.push_back({"length", std::to_string(object.items.size()), {}});
                ++nodes;
            }
        }
        for (const auto &p : object.properties) {
            if (full()) break;
            if (p.restricted || symbolKey(p.key)) continue;
            auto key = p.key.substr(0, 1024);
            if (p.accessor || !p.getter.none() || !p.setter.none()) {
                children.push_back({std::move(key), "<accessor: not evaluated>", {}});
                ++nodes;
            } else Add(children, std::move(key), p.value, task.depth + 1);
        }
    }

    void Capture(ScriptDebugStop &stop, const DebugActivation &point) {
        size_t sourceBytes = 0;
        std::vector<const DebugName *> next;
        for (auto *p = &point; p && stop.frames.size() < 32; p = p->caller) {
            auto &frame = stop.frames.emplace_back();
            frame.file = p->file;
            frame.function = p->function;
            frame.line = p->line;
            frame.column = p->column;
            if (sourceBytes + p->source.size() <= 8 * 1024 * 1024) {
                frame.sourceKnown = true;
                frame.source = p->source;
                sourceBytes += p->source.size();
            }
            next.push_back(p->names);
        }

        // Take one binding per frame per round, then expand objects breadth
        // first. A large receiver must not hide arguments or the caller.
        for (unsigned round = 0; round < 256 && nodes < maxNodes; ++round) {
            const auto before = nodes;
            auto *p = &point;
            for (size_t i = 0; i < next.size() && nodes < maxNodes; ++i, p = p->caller) {
                auto *&it = next[i];
                if (!it || !it->name) continue;
                const auto &value = it->depth ? slot(*p->parent, it->depth - 1, it->index)
                                              : p->locals[it->index];
                std::string label = it->depth ? "outer " : "local ";
                Add(stop.frames[i].variables, label + it->name, value, 0);
                ++it;
            }
            if (nodes == before) break;
        }
        for (size_t i = 0; i < pending.size() && nodes < maxNodes; ++i)
            Expand(pending[i]);
    }
};
} // namespace

void NativeDebugHook(DebugSession &session, DebugActivation &point, const Fault *fault) {
    auto &debug = static_cast<NativeDebugger &>(session);
    if (debug.inside || debug.step == ScriptDebugAction::Cancel) return;
    bool hit = fault || point.explicitBreak || debug.pauseNext || debug.step == ScriptDebugAction::Into ||
               (debug.step == ScriptDebugAction::Over && point.depth <= debug.stepDepth) ||
               (debug.step == ScriptDebugAction::Out && point.depth < debug.stepDepth);
    for (const auto &p : debug.points)
        if (p.enabled && p.line == point.line && p.file == point.file) hit = true;
    if (!hit) return;
    debug.pauseNext = false;
    debug.inside = true;
    auto action = ScriptDebugAction::Cancel;
    try {
        ScriptDebugStop stop;
        stop.entity = *debug.owner;
        stop.slot = *debug.slot;
        Snapshot{}.Capture(stop, point);
        if (fault) {
            if (fault->category) stop.exception = std::string(fault->category) + ": ";
            if (errorObject(fault->value)) stop.exception += fault->value.str().substr(0, 1024);
            else stop.exception += Snapshot::Preview(fault->value);
        }
        action = debug.handler(stop);
    } catch (...) {
        std::fprintf(stderr, "Script debugger handler failed; cancelling callback\n");
    }
    debug.inside = false;
    debug.step = action;
    debug.stepDepth = point.depth;
    if (action == ScriptDebugAction::Cancel)
        throw Limit("script cancelled by debugger");
}
} // namespace JudasCompiled
