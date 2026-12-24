#pragma once
#include <string_view>

// Empty leaves the contact unassigned.
inline bool ValidSurfaceName(std::string_view name) {
    return name.size() <= 48 && name.find_first_not_of(
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == std::string_view::npos;
}
