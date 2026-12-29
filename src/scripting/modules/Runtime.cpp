#include "../BindingContext.h"
#include "../BindingRegistry.h"
#include "../DataRule.h"

namespace ScriptBindings {
namespace {
JSValue HandleRuntime(BindingContext &context, const std::string &op, int argc,
                      JSValueConst *argv) {
    if (op == "scriptRule") {
        using namespace DataRule;
        // argv[0] is the dispatcher key. Inspect primitive tags and borrow
        // immutable text directly so no coercion or user getter can run.
        if (argc < 2 || !JS_IsString(argv[1])) return JSValue(message(Error::Type));
        Inputs values{};
        const auto count = std::size_t(argc - 2);
        if (count > values.size()) return JSValue(message(Error::Limit));
        for (std::size_t i = 0; i < count; ++i) {
            const auto &arg = argv[i + 2];
            if (JS_IsBool(arg)) values[i] = arg.truth();
            else if (JS_IsNumber(arg)) values[i] = arg.number;
            else return JSValue(message(Error::Type));
        }
        auto result = Parser::run(argv[1].text(), values, count);
        if (auto error = std::get_if<Error>(&result)) return JSValue(message(*error));
        return std::visit([](auto value) { return JSValue(value); }, std::get<Scalar>(result));
    }
    return context.runtime.RuntimeOperation(op, argc, argv);
}
} // namespace
void RegisterRuntimeBindings(BindingRegistry &registry) {
    registry.Add("Runtime", {"modCatalog", "log", "profileScope", "profileCounter", "scriptRule"}, HandleRuntime,
                 false);
    registry.Add("Runtime",
                 {"engineBuildInfo", "signalSubscribe", "signalUnsubscribe", "signalEmit",
                  "signalSend", "signalStats", "scriptFaults", "scriptState"},
                 HandleRuntime);
}
} // namespace ScriptBindings
