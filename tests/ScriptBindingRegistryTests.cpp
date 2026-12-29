#include "scripting/BindingContext.h"
#include "scripting/BindingRegistry.h"
#include "AssetDatabase.h"
#include "scripting/compiled/ModuleHost.h"
#include <filesystem>
#include <fstream>
#include <cstdlib>

#include <cstdio>
#include <limits>
#include <new>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
int checks = 0;
int failures = 0;
int handlerCalls = 0;

void Check(bool passed, const char *label) {
    ++checks;
    failures += !passed;
    std::printf("%s %s\n", passed ? "PASS" : "FAIL", label);
}

template <class Operation> bool Throws(Operation operation) {
    try {
        operation();
    } catch (const std::exception &) {
        return true;
    }
    return false;
}

JSValue LocalOperation(ScriptBindings::BindingContext &, const std::string &, int, JSValueConst *) {
    ++handlerCalls;
    return JS_UNDEFINED;
}

JSValue ThrowOperation(ScriptBindings::BindingContext &, const std::string &, int, JSValueConst *) {
    throw std::logic_error("deliberate state misuse");
}

JSValue AllocationFailure(ScriptBindings::BindingContext &, const std::string &, int,
                          JSValueConst *) {
    throw std::bad_alloc();
}

JSValue UnknownFailure(ScriptBindings::BindingContext &, const std::string &, int, JSValueConst *) {
    throw 7;
}

JSValue ScriptRejection(ScriptBindings::BindingContext &context, const std::string &, int,
                        JSValueConst *) {
    return JS_ThrowRangeError(context.js, "deliberate script rejection");
}

struct NativeCall {
    const ScriptBindings::BindingRegistry &registry;
    ScriptBindings::BindingContext &context;
    static JSValue Invoke(JSContext *js, JSValueConst, int, JSValueConst *) {
        auto &call = *static_cast<NativeCall *>(JS_GetContextOpaque(js));
        return call.registry.Dispatch(call.context, "throw", 0, nullptr);
    }
};

class RuntimeStub final : public ScriptBindings::RuntimeServices {
  public:
    bool Json(JSValueConst, std::string &, std::string &) const override { return false; }
    JSValue RuntimeOperation(const std::string &, int, JSValueConst *) override {
        return JS_UNDEFINED;
    }
};

struct Session {
    JudasCompiled::ModuleHost::Lease image;
    JSContext storage;
    JSContext *js = &storage;
    RuntimeStub services;
    ScriptBindings::BindingStates states;
    const InputSystem *input = nullptr;
    bool fixed = false, inUI = false, inPresentation = false, hasView = false;
    bool stopping = false, retiring = false, animation = false;
    float delta = 0, alpha = 1;
    glm::vec3 origin{0}, direction{0};
    std::uint64_t owner = 0, slot = 0;
    ScriptBindings::BindingContext context{js,    nullptr,  nullptr,  services,  states,
                                           input, fixed,    delta,    inUI,      inPresentation,
                                           alpha, hasView,  origin,   direction, owner,
                                           slot,  stopping, retiring, animation};
    ~Session() {
        states.Clear();
    }
    bool TakeException() {
        JSValue exception = JS_GetException(js);
        const bool present = !JS_IsNull(exception) && !JS_IsUndefined(exception);
        JS_FreeValue(js, exception);
        return present;
    }
    std::string TakeExceptionText() {
        JSValue exception = JS_GetException(js);
        const char *text = JS_ToCString(js, exception);
        const std::string result = text ? text : "";
        JS_FreeCString(js, text);
        JS_FreeValue(js, exception);
        return result;
    }
};

class RecordingState : public ScriptBindings::BindingModuleState {
  public:
    RecordingState(std::vector<std::string> &output, std::string value, unsigned &count)
        : trace(output), name(std::move(value)), destructions(count) {}
    ~RecordingState() override { ++destructions; }
    void ReleaseClaims(std::uint64_t, std::uint64_t) override {
        trace.push_back(name + ":release");
    }
    std::string Retire(std::uint64_t, std::uint64_t) override {
        trace.push_back(name + ":retire");
        return name;
    }
    void ShiftOrigin() override { trace.push_back(name + ":shift"); }

  private:
    std::vector<std::string> &trace;
    std::string name;
    unsigned &destructions;
};

class ReentrantState : public ScriptBindings::BindingModuleState {
  public:
    explicit ReentrantState(ScriptBindings::BindingStates &value) : states(value) {}
    std::string Retire(std::uint64_t owner, std::uint64_t slot) override {
        ++calls;
        if (owner == 1)
            states.Retire(2, slot);
        clearRejected = Throws([&] { states.Clear(); });
        creationRejected = Throws([&] { states.GetOrCreate<ReentrantState>("new", states); });
        return {};
    }
    unsigned calls = 0;
    bool clearRejected = false, creationRejected = false;

  private:
    ScriptBindings::BindingStates &states;
};
} // namespace

int main() {
    using namespace ScriptBindings;
    BindingRegistry registry;
    registry.Add("Local", {"localRead", "localWrite"}, LocalOperation, false);
    Check(registry.Has("localRead") && registry.Entries().at("localRead").module == "Local",
          "module-local registration exposes its own operations and owner");
    Check(Throws([&] { registry.Add("Other", {"new", "localRead"}, LocalOperation); }) &&
              !registry.Has("new") && registry.Entries().size() == 2,
          "duplicate operation rejects the entire registration without prefix publication");
    Check(Throws([&] { registry.Add("Other", {"same", "same"}, LocalOperation); }) &&
              !registry.Has("same"),
          "duplicate names within one module are rejected");
    Check(Throws([&] { registry.Add("", {"x"}, LocalOperation); }) &&
              Throws([&] { registry.Add("Other", {""}, LocalOperation); }) &&
              Throws([&] { registry.Add("Other", {"x"}, nullptr); }) &&
              Throws([&] { registry.Add("Other", {}, LocalOperation); }),
          "empty module, operation, handler and operation list are rejected");
    {
        Session session;
        auto value = registry.Dispatch(session.context, "localRead", 0, nullptr);
        Check(JS_IsUndefined(value) && handlerCalls == 1 && session.states.Empty(),
              "registered handler runs exactly once without allocating session state");
        JS_FreeValue(session.js, value);
        value = registry.Dispatch(session.context, "missing", 0, nullptr);
        Check(JS_IsException(value) && session.TakeException() && handlerCalls == 1,
              "unknown operation raises an exception without running a handler");
        registry.Add("World", {"needsWorld"}, LocalOperation);
        value = registry.Dispatch(session.context, "needsWorld", 0, nullptr);
        Check(JS_IsException(value) && session.TakeException() && handlerCalls == 1,
              "world-dependent operation refuses a metadata context");
    }
    {
        Session session;
        registry.Add("Errors", {"throw"}, ThrowOperation, false);
        registry.Add("Errors", {"allocationFailure"}, AllocationFailure, false);
        registry.Add("Errors", {"unknownFailure"}, UnknownFailure, false);
        registry.Add("Errors", {"scriptRejection"}, ScriptRejection, false);
        auto value = registry.Dispatch(session.context, "throw", 0, nullptr);
        const auto error = session.TakeExceptionText();
        Check(JS_IsException(value) && error.find("InternalError") != std::string::npos &&
                  error.find("Errors operation throw") != std::string::npos &&
                  error.find("deliberate state misuse") != std::string::npos,
              "native C++ errors become contextual JavaScript exceptions");
        value = registry.Dispatch(session.context, "allocationFailure", 0, nullptr);
        Check(JS_IsException(value) &&
                  session.TakeExceptionText().find("out of memory") != std::string::npos,
              "native allocation failure reports an out-of-memory error");
        value = registry.Dispatch(session.context, "unknownFailure", 0, nullptr);
        Check(JS_IsException(value) &&
                  session.TakeExceptionText().find(
                      "Errors operation unknownFailure: unknown failure") != std::string::npos,
              "non-standard native exception cannot escape the interpreter boundary");
        value = registry.Dispatch(session.context, "scriptRejection", 0, nullptr);
        Check(JS_IsException(value) &&
                  session.TakeExceptionText() == "RangeError: deliberate script rejection",
              "existing JavaScript errors keep their original type and message");

        NativeCall call{registry, session.context};
        // Exercise a real authored catch through the same binding registry,
        // including the InternalError prototype and continued execution.
        namespace fs = std::filesystem;
        auto temp = (fs::temp_directory_path() / "judas-boundary-XXXXXX").string();
        if (!mkdtemp(temp.data())) throw std::runtime_error("cannot create binding fixture");
        const fs::path root(temp), file = root / "Assets/boundary.js";
        fs::create_directory(root / "Assets");
        std::ofstream(file) << "export function run(nativeFailure) { let caught=false;"
                               "const view=globalThis; if ('__judas' in view || Reflect.get(view,'__judas')) return -1;"
                               "try{nativeFailure()}catch(e){caught=e instanceof InternalError}"
                               "return caught && 6*7; }";
        AssetDatabase assets;
        assets.Scan(temp, (root / "Assets").string());
        AssetRecord record;
        std::string diagnostic;
        const bool built = assets.Track(file.string(), record, diagnostic) &&
            JudasCompiled::ModuleHost::Open(assets, session.image, diagnostic);
        fs::remove_all(root);
        if (!built) throw std::runtime_error(diagnostic);
        const auto &module = session.image->Registry().at(0);
        auto &ctx = *session.js;
        ctx.host = &call;
        ctx.native = NativeCall::Invoke;
        Check(ctx.globalValue("__judas").none() && ctx.globalValue("globalThis").ptr == ctx.global.ptr,
              "ordinary script globals cannot reach the private dispatcher");
        auto ns = ctx.make();
        auto body = ctx.invoke(ctx.function(module.link, {}), ns, {});
        ctx.modules.emplace(module.path, ns);
        ctx.invoke(body, {}, {});
        value = ctx.invoke(ctx.get({ns, JSValue("run")}), {}, {ctx.get({ctx.standard, JSValue("__judas")})});
        Check(JS_IsNumber(value) && value.num() == 42,
              "a script catches the native error and continues in the same live context");
        ctx.host = nullptr;
    }
    {
        BindingStates states;
        std::vector<std::string> trace;
        unsigned destructions = 0;
        Check(states.Empty() && !states.Find("A"), "optional native module state starts absent");
        auto &first = states.GetOrCreate<RecordingState>("A", trace, "A", destructions);
        Check(&first == &states.GetOrCreate<RecordingState>("A", trace, "ignored", destructions),
              "repeated access retains the same state instance");
        states.GetOrCreate<RecordingState>("B", trace, "B", destructions);
        Check(Throws([&] { states.GetOrCreate<ReentrantState>("A", states); }),
              "a module cannot reuse a state identity with another native type");
        states.ReleaseClaims(1, 1);
        const auto errors = states.Retire(1, 1);
        states.ShiftOrigin();
        Check(trace == std::vector<std::string>{"A:release", "B:release", "A:retire", "B:retire",
                                                "A:shift", "B:shift"} &&
                  errors == "A\nB",
              "lifecycle hooks preserve stable module order and report every cleanup error");
        states.Clear();
        Check(states.Empty() && destructions == 2,
              "explicit runtime shutdown destroys every native state once");
    }
    {
        BindingStates states;
        auto &state = states.GetOrCreate<ReentrantState>("A", states);
        states.Retire(1, 1);
        Check(state.calls == 2 && state.clearRejected && state.creationRejected,
              "nested slot retirement is safe while state destruction and insertion are refused");
        states.Clear();
        Check(states.Empty(), "lifecycle guard releases after nested retirement");
    }
    const auto &installed = BindingRegistry::Default();
    {
        Session session;
        auto rule = [&](std::string text, std::vector<JSValue> inputs = {}) {
            inputs.insert(inputs.begin(), {JSValue("scriptRule"), JSValue(std::move(text))});
            return installed.Dispatch(session.context, "scriptRule", int(inputs.size()), inputs.data());
        };
        auto rejects = [&](std::string text, const char *reason, std::vector<JSValue> inputs = {}) {
            auto result = rule(text, std::move(inputs));
            Check(JS_IsString(result) && result.text() == reason, reason);
        };
        auto price = rule(" 20 / 2 / 5 + 3 * (4 - 1) - -$0\n", {JSValue(0.5)});
        Check(JS_IsNumber(price) && price.number == 11.5, "left associativity and precedence");
        auto eligible = rule("!false && $0 >= 2 && $1 || false", {JSValue(2.0), JSValue(true)});
        Check(JS_IsBool(eligible) && eligible.truth(), "typed meal rule");
        auto closed = rule("false || true && 1 != 1");
        Check(JS_IsBool(closed) && !closed.truth(), "false is a valid result");
        for (auto text : {"", " ", "()", "1 +", "1 2", "1)", "(1", "1.0", "1e3", "$", "$00",
                          "globalThis", "import('x')", "constructor", "f()", "1;2", "true = false",
                          "1 /*x*/", "1 === 1", "NaN", "Infinity", "true.x", "true[0]"})
            rejects(text, "syntax");
        rejects(std::string("1\0+2", 4), "syntax");
        rejects("$7", "missing-input");
        rejects("$0", "type", {JS_NewObject(session.js)});
        rejects("true + 1", "type");
        rejects("1 == true", "type");
        rejects("false && 1", "type");
        rejects("1 / -0", "division-by-zero");
        rejects("true || (1 / 0 > 1)", "division-by-zero");
        rejects("1", "nonfinite", {JSValue(std::numeric_limits<double>::quiet_NaN())});
        rejects("$0 * 2", "nonfinite", {JSValue(std::numeric_limits<double>::max())});
        rejects("1000000000", "limit");
        rejects(std::string(512, ' ') + "1", "limit");
        rejects(std::string(25, '!') + "true", "limit");
        rejects(std::string(25, '(') + "1" + std::string(25, ')'), "limit");
        rejects("$0", "limit", std::vector<JSValue>(9, JSValue(true)));
        std::string chain = "0";
        for (int i = 0; i < 64; ++i) chain += "+1";
        rejects(chain + "+1", "limit");
        Check(rule(chain).number == 64 && rule(std::string(511, ' ') + "1").number == 1 &&
                  rule(std::string(24, '!') + "true").truth() &&
                  rule("$7", std::vector<JSValue>(8, JSValue(42.0))).number == 42 &&
                  !session.TakeException(),
              "inclusive bounds and clean recovery after errors");
    }
    Check(installed.Has("particleInfo") && installed.Has("navConfigure") &&
              installed.Has("audioSettings") && installed.Has("scriptState"),
          "catalogue installs real native modules through the shared registry");
    std::printf("SUMMARY %d checks %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
