#pragma once
#include <array>
#include <cstdint>
#include <string_view>
#include <string>
#include <optional>
#include <stdexcept>

namespace JudasFixed {
enum class UIPhase { Start, Restore, Update, Event, Destroy, Frame };
enum class DocumentFlag { Visible, Enabled, Modal };
// Detached strings, never references into the service's bounded request log.
struct SaveResult {
    std::string operation, slot, state, error, waitingFor;
};
struct ScriptError : std::runtime_error { using std::runtime_error::runtime_error; };
// Take a value copy at the call site. No slot or instance pointers escape.
struct ScriptSnapshot {
    std::array<std::string_view, 16> names;
    std::array<double, 16> values;
    double get(std::string_view name) const {
        for (size_t i = 0; i < names.size(); ++i)
            if (!name.empty() && names[i] == name) return values[i];
        throw std::runtime_error("native-only: missing script state field " + std::string(name));
    }
};
struct UIFields {
    std::array<bool, 8> flags{};
    std::array<uint32_t, 8> documents{};
};
struct EntityQueries;
struct State;
struct UIContext {
    uint64_t owner = 0;
    const EntityQueries *entities = nullptr;
    const State *properties = nullptr;
    virtual void clearView() = 0;
    virtual void renderVisible(bool) = 0;
    std::string_view document, element, type;
    double dt = 0;
    virtual std::optional<ScriptSnapshot> scriptState(uint64_t, uint64_t) const = 0;
    virtual uint32_t find(std::string_view) = 0;
    virtual bool flag(uint32_t, DocumentFlag) = 0;
    virtual void set(uint32_t, DocumentFlag, bool) = 0;
    virtual bool elementFlag(uint32_t, std::string_view, DocumentFlag) = 0;
    virtual void setElement(uint32_t, std::string_view, DocumentFlag, bool) = 0;
    virtual bool entityValid(uint64_t) const = 0;
    virtual void focus(uint32_t, std::string_view) = 0;
    virtual void label(uint32_t, std::string_view, std::string_view) = 0;
    virtual bool pressed(std::string_view) = 0;
    virtual void capture(bool) = 0;
    virtual int64_t counter(std::string_view key, int64_t fallback) const = 0;
    virtual bool busy() const = 0;
    virtual double request(std::string_view operation, std::string_view slot,
                           std::string_view name, std::string_view metadata, bool migrate) = 0;
    virtual std::optional<SaveResult> status(double token) = 0;
    virtual void scene(std::string_view path) = 0;
    virtual void reload() = 0;
    virtual void quit() = 0;
  protected:
    ~UIContext() = default;
};
}
