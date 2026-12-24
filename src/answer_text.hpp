// Small checks the kinds about a learning path share (src/questions.cpp, src/path_xp.cpp): the number of a point, a
// line of text the model wrote.

#pragma once

#include <algorithm>
#include <string>

#include <nlohmann/json.hpp>

namespace ai_desktop::answer {

using json = nlohmann::json;

inline bool valid_point(const std::string& value) {
    return !value.empty() && value.size() <= 6 &&
           std::all_of(value.begin(), value.end(), [](char c) { return c >= '0' && c <= '9'; });
}

inline bool contains(const json& list, const std::string& value) {
    return std::any_of(list.begin(), list.end(), [&](const json& item) { return item == value; });
}

inline std::string trimmed(const std::string& text) {
    const std::size_t begin = text.find_first_not_of(" \t");
    if (begin == std::string::npos) {
        return "";
    }
    return text.substr(begin, text.find_last_not_of(" \t") - begin + 1);
}

// The characters of a valid UTF-8 text.
inline std::size_t characters(const std::string& text) {
    return static_cast<std::size_t>(std::count_if(
        text.begin(), text.end(), [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; }));
}

// The number of a point as the model wrote it: a string, or a whole number. "" for anything else.
inline std::string point_of(const json& value) {
    if (value.is_number_integer()) {
        return std::to_string(value.get<long long>());
    }
    return value.is_string() ? trimmed(value.get<std::string>()) : "";
}

}  // namespace ai_desktop::answer
