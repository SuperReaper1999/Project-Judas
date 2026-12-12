#pragma once
#include <array>
#include <cstdint>
#include <string_view>

namespace JudasFixed {
enum class UIPhase { Start, Restore, Update, Event, Destroy };
enum class DocumentFlag { Visible, Enabled, Modal };
struct UIFields {
    std::array<uint32_t, 8> documents{};
};
struct UIContext {
    std::string_view document, element, type;
    double dt = 0;
    virtual uint32_t find(std::string_view) = 0;
    virtual bool flag(uint32_t, DocumentFlag) = 0;
    virtual void set(uint32_t, DocumentFlag, bool) = 0;
    virtual void focus(uint32_t, std::string_view) = 0;
    virtual void label(uint32_t, std::string_view, std::string_view) = 0;
    virtual bool pressed(std::string_view) = 0;
    virtual void capture(bool) = 0;
    virtual void reload() = 0;
    virtual void quit() = 0;
  protected:
    ~UIContext() = default;
};
}
