#pragma once
#include "nlohmann/json.hpp"

#include <string>
#include <string_view>

namespace corrupt
{

// JSON from a file other people and other versions write (the library is shared, a recipe is
// sent around), so anything can be in it. The parser's own exceptions stop here, and so does
// a file nested so deep that writing it out again would overflow the stack.
constexpr int kDeepestJson = 64; // a recipe is about 8 deep

// Whether the text opens more than `most` lists and objects inside each other. Brackets in
// strings don't count. Done before parsing, not with the parser's callback: with one, the parser
// goes through the whole list again after each entry, and a photo's thousands of runs took seconds.
inline bool nested_deeper(std::string_view text, int most)
{
    int depth = 0;
    bool in_string = false;
    for (size_t i = 0; i < text.size(); i++)
    {
        char c = text[i];
        if (in_string)
        {
            if (c == '\\')
                i++;
            else if (c == '"')
                in_string = false;
        }
        else if (c == '"')
            in_string = true;
        else if (c == '[' || c == '{')
        {
            if (++depth > most)
                return true;
        }
        else if (c == ']' || c == '}')
            depth--;
    }
    return false;
}

// Discarded (is_discarded()) when it isn't JSON we take; `why` says what was wrong.
inline nlohmann::json parse_json(std::string_view text, std::string *why = nullptr)
{
    if (nested_deeper(text, kDeepestJson))
    {
        if (why)
            *why = "nested too deep";
        return nlohmann::json(nlohmann::json::value_t::discarded);
    }
    try
    {
        return nlohmann::json::parse(text);
    }
    catch (const nlohmann::json::exception &e) // not JSON, or a number no double holds (1e999)
    {
        if (why)
            *why = e.what();
    }
    return nlohmann::json(nlohmann::json::value_t::discarded);
}

// A key's value when it has the type asked for, else `none`: json::value() throws on another type.
inline std::string json_text(const nlohmann::json &o, const char *key, std::string none = {})
{
    auto it = o.find(key);
    return it != o.end() && it->is_string() ? it->get<std::string>() : none;
}
inline double json_number(const nlohmann::json &o, const char *key, double none = 0)
{
    auto it = o.find(key);
    return it != o.end() && it->is_number() ? it->get<double>() : none;
}
inline bool json_bool(const nlohmann::json &o, const char *key, bool none = false)
{
    auto it = o.find(key);
    return it != o.end() && it->is_boolean() ? it->get<bool>() : none;
}

} // namespace corrupt
