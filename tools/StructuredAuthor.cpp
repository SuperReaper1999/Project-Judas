#include "StructuredAuthor.h"
#include "Scene.h"
#include "Prefab.h"
#include "SceneSerialization.h"
#include "RuntimeUI.h"
#include "InputSystem.h"
#include "../third_party/nlohmann/json.hpp"
#include <fstream>
#include <stdexcept>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace {
// Structured content is data. Read it independently of the script runtime.
using Json = nlohmann::json;
struct Reader {
    const std::string &text(const Json &v) const {
        if (!v.is_string()) throw std::runtime_error("string required");
        const auto &s = v.get_ref<const std::string &>();
        if (s.find('\0') != std::string::npos) throw std::runtime_error("embedded NUL in structured string");
        return s;
    }
    template<class F>
    void each(const Json &a, F callback) const {
        if (!a.is_array()) throw std::runtime_error("array required");
        if (a.size() > 4096) throw std::runtime_error("4096 item authoring limit");
        for (const auto &item : a) callback(item);
    }
    void string(const Json &o, const char *key, std::string &out) const {
        if (!o.contains(key)) return;
        const auto &v = o.at(key);
        if (!v.is_string()) throw std::runtime_error(std::string(key) + " requires string");
        out = text(v);
    }
    static float finite(const Json &v, const char *key) {
        if (v.is_number()) {
            const double x = v.get<double>();
            if (std::isfinite(x) && std::abs(x) <= 1e10) return float(x);
        }
        throw std::runtime_error(std::string(key) + " requires finite number");
    }
    void number(const Json &o, const char *key, float &out) const {
        if (o.contains(key)) out = finite(o.at(key), key);
    }
    void boolean(const Json &o, const char *key, bool &out) const {
        if (!o.contains(key)) return;
        const auto &v = o.at(key);
        if (!v.is_boolean()) throw std::runtime_error(std::string(key) + " requires boolean");
        out = v.get<bool>();
    }
    template<int N, typename V>
    void vector(const Json &o, const char *key, V &out) const {
        if (!o.contains(key)) return;
        const auto &v = o.at(key);
        if (!v.is_array() || v.size() != N)
            throw std::runtime_error(std::string(key) + " wrong vector length");
        for (int i = 0; i < N; ++i) out[i] = finite(v.at(i), key);
    }
    void known(const Json &o, std::initializer_list<const char *> keys) const {
        if (!o.is_object()) throw std::runtime_error("structured object required");
        for (auto it = o.begin(); it != o.end(); ++it)
            if (std::find(keys.begin(), keys.end(), it.key()) == keys.end())
                throw std::runtime_error("unknown structured field " + it.key());
    }
};

bool WriteUI(const Reader &r, const Json &root, const std::string &output, std::string &error) {
    r.known(root, {"kind", "reference", "visible", "enabled", "modal", "elements"});
    UIDocument doc;
    r.vector<2>(root, "reference", doc.reference);
    r.boolean(root, "visible", doc.visible);
    r.boolean(root, "enabled", doc.enabled);
    r.boolean(root, "modal", doc.modal);
    r.each(root.at("elements"), [&](const Json &v) {
        r.known(v, {"id", "parent", "kind", "flow", "visible", "enabled", "clip", "wrap", "fit", "text",
                    "textKey", "texture", "font", "anchorMin", "anchorMax", "offset", "size", "relativeSize",
                    "align", "textAlign", "margin", "padding", "background", "color", "spacing", "fontSize",
                    "value", "minimum", "maximum", "mirrorRow", "direction", "textLogicalAlign"});
        UIElement e;
        r.string(v, "id", e.id);
        r.string(v, "parent", e.parent);
        r.string(v, "text", e.text);
        r.string(v, "textKey", e.textKey);
        r.string(v, "texture", e.texture);
        r.string(v, "font", e.font);
        std::string type = "panel", flow = "free", direction = "auto";
        r.string(v, "kind", type);
        r.string(v, "flow", flow);
        r.string(v, "direction", direction);
        static const std::vector<std::string> kinds{"canvas", "panel", "text", "image", "button", "slider", "toggle"};
        static const std::vector<std::string> flows{"free", "horizontal", "vertical"};
        auto k = std::find(kinds.begin(), kinds.end(), type);
        auto f = std::find(flows.begin(), flows.end(), flow);
        if (k == kinds.end() || f == flows.end()) throw std::runtime_error("unknown UI kind/flow");
        e.kind = UIKind(k - kinds.begin());
        e.flow = UIFlow(f - flows.begin());
        if (direction == "ltr") e.direction = TextDirection::LTR;
        else if (direction == "rtl") e.direction = TextDirection::RTL;
        else if (direction != "auto") throw std::runtime_error("direction auto/ltr/rtl required");
        float alignment = -1;
        r.number(v, "textLogicalAlign", alignment);
        if (alignment != std::floor(alignment) || alignment < -1 || alignment > 2)
            throw std::runtime_error("textLogicalAlign -1..2 required");
        e.textLogicalAlign = int(alignment);
        r.boolean(v, "visible", e.visible);
        r.boolean(v, "enabled", e.enabled);
        r.boolean(v, "clip", e.clip);
        r.boolean(v, "wrap", e.wrap);
        r.boolean(v, "fit", e.fit);
        r.boolean(v, "mirrorRow", e.mirrorRow);
        r.vector<2>(v, "anchorMin", e.anchorMin);
        r.vector<2>(v, "anchorMax", e.anchorMax);
        r.vector<2>(v, "offset", e.offset);
        r.vector<2>(v, "size", e.size);
        r.vector<2>(v, "relativeSize", e.relativeSize);
        r.vector<2>(v, "align", e.align);
        r.vector<2>(v, "textAlign", e.textAlign);
        r.vector<4>(v, "margin", e.margin);
        r.vector<4>(v, "padding", e.padding);
        r.vector<4>(v, "background", e.background);
        r.vector<4>(v, "color", e.color);
        r.number(v, "spacing", e.spacing);
        r.number(v, "fontSize", e.fontSize);
        r.number(v, "value", e.value);
        r.number(v, "minimum", e.minimum);
        r.number(v, "maximum", e.maximum);
        doc.elements.push_back(std::move(e));
    });
    return SaveUIDocument(output, doc, error);
}

bool WriteInput(const Reader &r, const Json &root, const std::string &output, std::string &error) {
    r.known(root, {"kind", "entries"});
    InputMap map;
    r.each(root.at("entries"), [&](const Json &v) {
        r.known(v, {"name", "axis", "vector", "bindings"});
        InputEntry entry;
        r.string(v, "name", entry.name);
        r.boolean(v, "axis", entry.axis);
        r.boolean(v, "vector", entry.vector);
        r.each(v.at("bindings"), [&](const Json &b) {
            r.known(b, {"control", "scale", "deadzone", "scaleY", "circular"});
            InputBinding binding;
            r.string(b, "control", binding.control);
            r.number(b, "scale", binding.scale);
            r.number(b, "deadzone", binding.deadzone);
            r.number(b, "scaleY", binding.scaleY);
            r.boolean(b, "circular", binding.circular);
            entry.bindings.push_back(std::move(binding));
        });
        map.entries.push_back(std::move(entry));
    });
    if (!map.Validate(error)) return false;
    std::ofstream out(output);
    out << map.Serialize();
    out.close();
    if (!out) throw std::runtime_error("cannot write input map");
    return true;
}

std::uint64_t Identity(const std::string &id) {
    if (id.empty() || id.find_first_not_of("0123456789") != std::string::npos)
        throw std::runtime_error("id/parent require stable decimal identities");
    return std::stoull(id);
}

bool WriteScene(const Reader &r, const Json &root, const std::string &output, std::string &error) {
    r.known(root, {"kind", "name", "objects"});
    Scene scene;
    r.string(root, "name", scene.Settings().name);
    r.each(root.at("objects"), [&](const Json &v) {
        r.known(v, {"id", "name", "parent", "components", "fields"});
        SceneObject e;
        r.string(v, "name", e.name);
        e.id = Identity(r.text(v.at("id")));
        if (v.contains("parent")) e.parent = Identity(r.text(v.at("parent")));
        r.each(v.at("components"), [&](const Json &item) {
            const auto &name = r.text(item);
            if (name == "render") e.render = SceneRenderComponent{};
            else if (name == "body") e.body = SceneBodyComponent{};
            else if (name == "motor") e.characterMotor = CharacterMotorSettings{};
            else if (name == "gravity") e.gravity = SceneGravityComponent{};
            else if (name == "animation") e.animation = SceneAnimationComponent{};
            else if (name == "socket") e.socket = SceneSocketComponent{};
            else if (name == "joint") e.joint = SceneJointComponent{};
            else if (name == "ragdoll") e.ragdoll = RagdollDefinition{};
            else if (name == "ui") e.ui = SceneUIComponent{};
            else if (name == "particle") e.particleEmitter = ParticleEmitterSettings{};
            else if (name == "audio") e.audioEmitter = SceneAudioEmitterComponent{};
            else throw std::runtime_error("unsupported structured component " + name);
        });
        PrefabProperties fields;
        if (v.contains("fields")) {
            const auto &values = v.at("fields");
            if (!values.is_object()) throw std::runtime_error("scene fields require an object");
            for (auto it = values.begin(); it != values.end(); ++it) {
                if (!it.value().is_string())
                    throw std::runtime_error("scene fields require canonical property strings");
                fields[it.key()] = r.text(it.value());
            }
        }
        if (!ApplyObjectProperties(e, fields, error)) throw std::runtime_error(error);
        if (!scene.InsertObject(e)) throw std::runtime_error("duplicate/invalid object identity");
    });
    return ValidateHierarchy(scene, error) && SaveSceneToFile(scene, output, error);
}
} // namespace

bool WriteStructuredContent(const std::string &source, const std::string &output, std::string &error) {
    try {
        std::ifstream input(source, std::ios::binary | std::ios::ate);
        if (!input) throw std::runtime_error("cannot read structured input");
        const auto size = input.tellg();
        if (size < 0 || size > 8 * 1024 * 1024) throw std::runtime_error("8MiB structured input limit");
        std::string text(size_t(size), '\0');
        input.seekg(0);
        if (!input.read(text.data(), size) || text.find('\0') != std::string::npos)
            throw std::runtime_error("invalid authoring JSON");
        const auto root = Json::parse(text, [](int depth, Json::parse_event_t, Json &) {
            if (depth > 64) throw std::runtime_error("structured input nesting limit");
            return true;
        }, false);
        if (!root.is_object() || !root.contains("kind")) throw std::runtime_error("invalid authoring JSON");
        Reader reader;
        const auto &kind = reader.text(root.at("kind"));
        if (kind == "ui") return WriteUI(reader, root, output, error);
        if (kind == "input") return WriteInput(reader, root, output, error);
        if (kind == "scene") return WriteScene(reader, root, output, error);
        throw std::runtime_error("kind must be scene/ui/input");
    } catch (const std::exception &exception) {
        error = exception.what();
        return false;
    }
}
