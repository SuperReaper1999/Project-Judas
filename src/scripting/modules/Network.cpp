#include "../../../third_party/nlohmann/json.hpp"
#include "../../AssetDatabase.h"
#include "../../ResourceManager.h"
#include "../../RuntimeWorld.h"
#include "../BindingContext.h"
#include "../BindingRegistry.h"
#include "../BindingValues.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <set>
#include <sstream>
#include <stdexcept>
#include <tuple>

#include "../../NetworkSession.h"
#include "../../SceneSession.h"

using namespace ScriptBindingValues;
namespace ScriptBindings {
namespace {
// This tree comes exclusively from the plain JSON parser. Never expose its
// mutable nodes, even to a second read in the same callback.
JSValue CopyState(JSContext& context, const JSValue& source) {
    if (!source.ptr) return source;
    if (JS_IsArray(source)) {
        JudasCompiled::List items;
        items.reserve(source.ptr->items.size());
        for (const auto& item : source.ptr->items) items.push_back(CopyState(context, item));
        return context.array(std::move(items));
    }
    auto copy = context.make();
    copy.ptr->properties.reserve(source.ptr->properties.size());
    for (const auto& field : source.ptr->properties)
        copy.ptr->properties.push_back({field.key, CopyState(context, field.value), {}, {}});
    return copy;
}

struct NetworkObservations final : BindingModuleState {
    struct State { std::string text; JSValue value; };
    std::map<std::string, State> cache;

    JSValue Read(JSContext& context, const NetworkSession::Entry& entry) {
        // Keys include the session token. Bound retained values even across
        // repeated interest changes, despawns and reconnects.
        if (cache.size() >= 64 && !cache.count(entry.id)) cache.clear();
        auto& state = cache[entry.id];
        if (state.text != entry.state) {
            // Keep the original JSON key order and number normalization of
            // the binding, paying the conversion only when the state changes.
            auto text = nlohmann::json::parse(entry.state).dump();
            auto value = ParseBindingJson(&context, text.data(), text.size(), "network state");
            if (JS_IsException(value)) return value;
            state = {entry.state, std::move(value)};
        }
        return CopyState(context, state.value);
    }
};

JSValue HandleNetwork(BindingContext &context, const std::string &op, int argc,
                      JSValueConst *argv) {
    auto *s = &context;
    auto *c = context.js;
    auto &world = *s->world;
    auto arg = [&](int i) { return i < argc ? argv[i] : JS_UNDEFINED; };

    if (op.rfind("network", 0) == 0) {
        auto &net = world.Network();
        std::string error;
        auto json = [&](const nlohmann::json &value) {
            auto text = value.dump();
            return ParseBindingJson(c, text.data(), text.size(), "network observation");
        };
        if (op == "networkInfo") {
            // Scalar getters can run inside a roster scan. Read the live value
            // without constructing the unrelated statistics and launch trees.
            if (argc > 1 && JS_IsString(argv[1])) {
                const auto& field = argv[1].text();
                if (field == "peerId") return JSValue(net.PeerId());
                if (field == "generation") return JSValue(double(net.Generation()));
                if (field == "mode") return JSValue(net.Mode());
                if (field == "status") return JSValue(net.Status());
                if (field == "port") return JSValue(double(net.Port()));
                if (field == "error") return JSValue(net.Error());
                return JS_ThrowTypeError(c, "Unknown networkInfo field");
            }
            auto stats = net.Stats();
            const auto &t = stats.transport;
            const auto &launch = net.LaunchOptions();
            return json({{"mode", net.Mode()},
                         {"status", net.Status()},
                         {"error", net.Error()},
                         {"peerId", net.PeerId()},
                         {"generation", net.Generation()},
                         {"port", net.Port()},
                         {"launch",
                          {{"mode", launch.mode},
                           {"address", launch.address},
                           {"port", launch.port},
                           {"dedicated", launch.dedicated}}},
                         {"stats",
                          {{"bytesSent", t.bytesSent},
                           {"bytesReceived", t.bytesReceived},
                           {"framesSent", t.framesSent},
                           {"framesReceived", t.framesReceived},
                           {"backpressure", t.backpressure},
                           {"coalesced", t.dropped},
                           {"rejected", stats.rejected + t.rejected},
                           {"snapshots", stats.snapshots},
                           {"snapshotAge", stats.snapshotAge},
                           {"entities", stats.entities},
                           {"peers", stats.peers}}}});
        }
        if (op == "networkHost" || op == "networkJoin") {
            const bool host = op == "networkHost";
            if (!KnownOptions(
                    c, arg(1),
                    host ? std::initializer_list<const char *>{"address", "port", "name",
                                                               "maxPeers", "snapshotHz", "controls"}
                         : std::initializer_list<const char *>{"address", "port", "name"}))
                return JS_ThrowTypeError(c, "Unknown network option");
            NetworkSession::Options options;
            options.address = host ? "0.0.0.0" : "127.0.0.1";
            for (auto pair : {std::pair<const char *, std::string *>{"address", &options.address},
                              {"name", &options.name}}) {
                auto v = JS_GetPropertyStr(c, arg(1), pair.first);
                if (!JS_IsUndefined(v)) {
                    if (!JS_IsString(v)) {
                        JS_FreeValue(c, v);
                        return JS_ThrowTypeError(c, "network option string required");
                    }
                    *pair.second = String(c, v);
                }
                JS_FreeValue(c, v);
            }
            for (auto pair : {std::pair<const char *, unsigned *>{"port", &options.port},
                              {"maxPeers", &options.maxPeers},
                              {"snapshotHz", &options.snapshotHz}}) {
                auto v = JS_GetPropertyStr(c, arg(1), pair.first);
                if (!JS_IsUndefined(v)) {
                    double n = 0;
                    if (JS_ToFloat64(c, &n, v) || !std::isfinite(n) || n < 0 || n > 65535 ||
                        std::floor(n) != n) {
                        JS_FreeValue(c, v);
                        return JS_ThrowTypeError(c, "integer network option required");
                    }
                    *pair.second = unsigned(n);
                }
                JS_FreeValue(c, v);
            }
            auto list = JS_GetPropertyStr(c, arg(1), "controls");
            if (!JS_IsUndefined(list)) {
                auto length = JS_GetPropertyStr(c, list, "length");
                uint32_t count = 0;
                bool valid = JS_IsArray(list) && JS_ToUint32(c, &count, length) == 0 && count <= 32;
                JS_FreeValue(c, length);
                for (uint32_t i = 0; valid && i < count; ++i) {
                    auto v = JS_GetPropertyUint32(c, list, i);
                    valid = JS_IsString(v);
                    if (valid)
                        options.controls.push_back(String(c, v));
                    JS_FreeValue(c, v);
                }
                if (!valid) {
                    JS_FreeValue(c, list);
                    return JS_ThrowTypeError(c, "network controls array of up to32 names required");
                }
            }
            JS_FreeValue(c, list);
            if (!(host ? net.Host(options, error) : net.Join(options, error)))
                return JS_ThrowTypeError(c, "%s", error.c_str());
            return JS_TRUE;
        }
        if (op == "networkClose") {
            net.Close();
            return JS_UNDEFINED;
        }
        if (op == "networkPeers") {
            nlohmann::json values = nlohmann::json::array();
            for (auto &p : net.Peers())
                values.push_back({{"id", p.id},
                                  {"name", p.name},
                                  {"connected", p.connected},
                                  {"player", p.player ? std::to_string(p.player) : std::string()}});
            return json(values);
        }
        if (op == "networkEntities") {
            if (JS_IsBool(arg(1)) && JS_ToBool(c, arg(1))) {
                JudasCompiled::List ids;
                ids.reserve(net.EntryIndex().size());
                for (const auto& pair : net.EntryIndex()) ids.emplace_back(pair.first);
                return c->array(std::move(ids));
            }
            nlohmann::json values = nlohmann::json::array();
            for (const auto& [id, e] : net.EntryIndex())
                values.push_back({{"id", e.id},
                                  {"entity", std::to_string(e.entity)},
                                  {"owner", e.owner},
                                  {"state", nlohmann::json::parse(e.state)}});
            return json(values);
        }
        if (op == "networkReplicate") {
            uint64_t id = 0;
            try {
                auto text = String(c, arg(1));
                if (text.empty() || text.find_first_not_of("0123456789") != std::string::npos)
                    throw std::runtime_error("id");
                id = std::stoull(text);
            } catch (...) {
                return JS_ThrowTypeError(c, "Entity required");
            }
            if (!KnownOptions(c, arg(2), {"owner", "state"}))
                return JS_ThrowTypeError(c, "replicate accepts owner/state");
            auto owner = JS_GetPropertyStr(c, arg(2), "owner"),
                 state = JS_GetPropertyStr(c, arg(2), "state");
            std::string peer = JS_IsUndefined(owner) ? "host" : String(c, owner), data = "null",
                        key;
            bool valid = JS_IsUndefined(state) || s->Json(state, data, error);
            JS_FreeValue(c, owner);
            JS_FreeValue(c, state);
            if (!valid || !net.Replicate(id, peer, data, key, error))
                return JS_ThrowTypeError(c, "%s", error.c_str());
            return JS_NewString(c, key.c_str());
        }
        if (op == "networkSendInput") {
            std::string text;
            if (!s->Json(arg(1), text, error))
                return JS_ThrowTypeError(c, "%s", error.c_str());
            try {
                auto object = nlohmann::json::parse(text);
                if (!object.is_object() || object.size() > 32)
                    throw std::runtime_error("scalar control object required");
                std::map<std::string, float> values;
                for (auto it = object.begin(); it != object.end(); ++it) {
                    if (!it.value().is_number())
                        throw std::runtime_error("numeric control required");
                    values[it.key()] = it.value().get<float>();
                }
                if (!net.SendInput(values, error))
                    return JS_ThrowTypeError(c, "%s", error.c_str());
                return JS_TRUE;
            } catch (const std::exception &e) {
                return JS_ThrowTypeError(c, "%s", e.what());
            }
        }
        if (op == "networkInput")
            return json(net.Input(String(c, arg(1))));
        if (op == "networkInterest") {
            glm::dvec3 position;
            double radius = 0;
            bool valid = true;
            for (int i = 0; i < 3; ++i) {
                auto v = JS_GetPropertyStr(c, arg(1), i == 0 ? "x" : i == 1 ? "y" : "z");
                valid &= JS_ToFloat64(c, &position[i], v) == 0;
                JS_FreeValue(c, v);
            }
            valid &= JS_ToFloat64(c, &radius, arg(2)) == 0;
            if (!valid || !net.SetInterest(position, radius, error))
                return JS_ThrowTypeError(c, "%s", error.c_str());
            return JS_TRUE;
        }
        double generation = 0;
        JS_ToFloat64(c, &generation, arg(2));
        const auto key = String(c, arg(1));
        const auto field = op == "networkEntry" && argc > 3 ? String(c, arg(3)) : std::string{};
        const auto& entries = net.EntryIndex();
        auto it = generation == double(net.Generation()) ? entries.find(key) : entries.end();
        if (op == "networkValid")
            return JS_NewBool(c, it != entries.end());
        if (it == entries.end())
            return JS_ThrowReferenceError(c, "stale network entity");
        if (op == "networkEntry") {
            const auto& entry = it->second;
            if (field == "entity") return JSValue(std::to_string(entry.entity));
            if (field == "owner") return JSValue(entry.owner);
            if (field == "state")
                return s->states.GetOrCreate<NetworkObservations>("Network").Read(*c, entry);
            // Older compiled libraries ask for the complete record.
            return json({{"entity", std::to_string(entry.entity)}, {"owner", entry.owner},
                         {"state", nlohmann::json::parse(entry.state)}});
        }
        if (op == "networkForget") {
            if (!net.Forget(key, error))
                return JS_ThrowTypeError(c, "%s", error.c_str());
            return JS_TRUE;
        }
        if (op == "networkOwner") {
            if (!net.SetOwner(key, String(c, arg(3)), error))
                return JS_ThrowTypeError(c, "%s", error.c_str());
            return JS_UNDEFINED;
        }
        if (op == "networkState") {
            std::string data;
            if (!s->Json(arg(3), data, error) || !net.SetState(key, data, error))
                return JS_ThrowTypeError(c, "%s", error.c_str());
            return JS_UNDEFINED;
        }
        return JS_ThrowTypeError(c, "Unknown network operation");
    }
    return JS_ThrowTypeError(c, "unhandled Network operation");
}
} // namespace
void RegisterNetworkBindings(BindingRegistry &registry) {
    registry.Add("Network",
                 {"networkInfo", "networkHost", "networkJoin", "networkClose", "networkPeers",
                  "networkEntities", "networkReplicate", "networkSendInput", "networkInput",
                  "networkInterest", "networkValid", "networkEntry", "networkForget",
                  "networkOwner", "networkState"},
                 HandleNetwork);
}
} // namespace ScriptBindings
