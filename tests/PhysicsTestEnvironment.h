#pragma once

#include <cstdlib>
#include <stdexcept>
#include <string>

namespace judas_physics_test {
// Pin the mode being checked even when the parent process requests another one.
class SavedEnvironment {
    std::string name, value;
    bool present = false;

    static void Set(const char* name, const char* value) {
#ifdef _WIN32
        const int result = _putenv_s(name, value ? value : "");
#else
        const int result = value ? setenv(name, value, 1) : unsetenv(name);
#endif
        if (result) throw std::runtime_error("test environment update failed");
    }

public:
    SavedEnvironment(const char* key, const char* replacement) : name(key) {
        if (const auto* old = std::getenv(key)) {
            present = true;
            value = old;
        }
        Set(key, replacement);
    }
    SavedEnvironment(const SavedEnvironment&) = delete;
    SavedEnvironment& operator=(const SavedEnvironment&) = delete;
    ~SavedEnvironment() {
        try {
            Set(name.c_str(), present ? value.c_str() : nullptr);
        } catch (...) {}
    }
};
} // namespace judas_physics_test
