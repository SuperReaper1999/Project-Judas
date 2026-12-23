#pragma once
#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

// Values only. A result never owns an editor context, asset or plugin callback.
struct EditorAction {
    std::string id, label, description, category, aliases, disabled;
    bool Matches(const std::string &query) const {
        auto normalize = [](std::string text) {
            for (auto &c : text)
                c = c == '-' || c == '.' ? ' ' : char(std::tolower(static_cast<unsigned char>(c)));
            return text;
        };
        const auto haystack = normalize(label + " " + aliases + " " + category + " " + description + " " + id);
        const auto words = normalize(query);
        for (auto i = words.find_first_not_of(' '); i != std::string::npos;) {
            auto end = words.find(' ', i);
            if (haystack.find(words.substr(i, end - i)) == std::string::npos)
                return false;
            i = words.find_first_not_of(' ', end);
        }
        return true;
    }
};
