#include "NativeDebugger.h"
#include "Errors.h"
#include <cstdio>

namespace JudasCompiled {
namespace {
struct Snapshot {
    unsigned nodes = 0;
    size_t sourceBytes = 0;

    // Inspect storage, never Context::get(), ownKeys(), toString() or a live
    // export getter. All text is copied before the editor can change a file.
    ScriptDebugVariable Read(std::string name, const Value &value, unsigned depth) {
        ScriptDebugVariable out{std::move(name), {}, {}};
        ++nodes;
        if (value.type == Tag::Uninitialized) out.value = "<uninitialized>";
        else if (value.type == Tag::Symbol) out.value = "<symbol>";
        else if (value.type == Tag::String) out.value = "\"" + value.text.substr(0, 1024) + "\"";
        else if (value.type == Tag::Integer) out.value = value.text.substr(0, 1024) + "n";
        else if (!value.ptr) out.value = value.str();
        else if (value.kind(Kind::Proxy)) out.value = "<proxy: not evaluated>";
        else if (callable(value)) out.value = "<function>";
        else {
            const auto &object = *value.ptr;
            const bool array = value.kind(Kind::Array);
            out.value = array ? "Array" : "Object";
            if (depth == 3) return out;
            auto full = [&] { return nodes >= 512 || out.children.size() >= 32; };
            if (array || value.kind(Kind::Arguments)) {
                for (size_t i = 0; i < object.items.size() && !full(); ++i) {
                    if (object.items[i].type == Tag::Hole) continue;
                    out.children.push_back(Read(std::to_string(i), object.items[i], depth + 1));
                }
                if (!full()) {
                    out.children.push_back({"length", std::to_string(object.items.size()), {}});
                    ++nodes;
                }
            }
            for (const auto &p : object.properties) {
                if (full()) break;
                if (p.restricted || symbolKey(p.key)) continue;
                auto key = p.key.substr(0, 1024);
                if (p.accessor || !p.getter.none() || !p.setter.none()) {
                    out.children.push_back({key, "<accessor: not evaluated>", {}});
                    ++nodes;
                } else out.children.push_back(Read(std::move(key), p.value, depth + 1));
            }
        }
        return out;
    }

    ScriptDebugFrame Frame(const DebugActivation &point) {
        ScriptDebugFrame frame;
        frame.file = point.file;
        frame.function = point.function;
        frame.line = point.line;
        frame.column = point.column;
        if (sourceBytes + point.source.size() <= 8 * 1024 * 1024) {
            frame.sourceKnown = true;
            frame.source = point.source;
            sourceBytes += point.source.size();
        }
        for (auto *it = point.names; it && it->name && nodes < 512 && frame.variables.size() < 256; ++it) {
            const auto &value = it->depth ? slot(*point.parent, it->depth - 1, it->index)
                                          : point.locals[it->index];
            std::string label = it->depth ? "outer " : "local ";
            frame.variables.push_back(Read(label + it->name, value, 0));
        }
        return frame;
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
        Snapshot snapshot;
        for (auto *p = &point; p && stop.frames.size() < 32; p = p->caller)
            stop.frames.push_back(snapshot.Frame(*p));
        if (fault) {
            if (fault->category) stop.exception = std::string(fault->category) + ": ";
            if (errorObject(fault->value)) stop.exception += fault->value.str().substr(0, 1024);
            else stop.exception += snapshot.Read("exception", fault->value, 3).value;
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
