#pragma once

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>

// Locale-independent ASCII text helpers shared by every Core module.
namespace UmaAssistant::Text
{

[[nodiscard]] inline std::string ToLower(std::string_view value)
{
    std::string result(value);
    std::transform(result.begin(), result.end(), result.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return result;
}

[[nodiscard]] inline std::string Trim(std::string_view value)
{
    auto const begin = value.find_first_not_of(" \t\r\n");
    if (begin == std::string_view::npos) return {};
    return std::string(value.substr(begin, value.find_last_not_of(" \t\r\n") - begin + 1));
}

// Lowercase identifier with '_', '-' and whitespace removed, so that
// "Start_Training", "start-training" and "starttraining" compare equal.
[[nodiscard]] inline std::string CompactKey(std::string_view value)
{
    std::string result;
    result.reserve(value.size());
    for (unsigned char c : value)
    {
        if (c == '_' || c == '-' || std::isspace(c)) continue;
        result.push_back(static_cast<char>(std::tolower(c)));
    }
    return result;
}

[[nodiscard]] inline bool EqualsIgnoreCase(std::string_view left, std::string_view right)
{
    return left.size() == right.size()
        && std::equal(left.begin(), left.end(), right.begin(), [](unsigned char a, unsigned char b) {
               return std::tolower(a) == std::tolower(b);
           });
}

} // namespace UmaAssistant::Text
