#pragma once
// Dependency-free JSON output and the small reader used by quality baselines.

#include <cmath>
#include <cstdio>
#include <fstream>
#include <ostream>
#include <string>
#include <vector>

namespace tools {

inline std::string jsonString(const std::string& value) {
    std::string out = "\"";
    for (unsigned char c : value) {
        if (c == '\"' || c == '\\') out += '\\';
        if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else if (c < 0x20) continue;
        else out += static_cast<char>(c);
    }
    return out + "\"";
}

inline std::string jsonNumber(double value) {
    if (!std::isfinite(value)) return "null";
    char text[64];
    std::snprintf(text, sizeof(text), "%.6f", value);
    return text;
}

class JsonTarget {
public:
    bool open(const std::string& path) {
        if (path.empty()) return true;
        file_.open(path, std::ios::trunc);
        return static_cast<bool>(file_);
    }
    std::ostream& stream(std::ostream& standard) { return file_.is_open() ? file_ : standard; }
private:
    std::ofstream file_;
};

// Finds object literals directly inside a named top-level array. Nested objects
// and escaped quotes are handled so a malformed baseline cannot be read partially.
inline bool jsonArrayObjects(const std::string& text, const std::string& key,
                             std::vector<std::string>& objects) {
    objects.clear();
    const std::string marker = jsonString(key);
    size_t p = text.find(marker);
    if (p == std::string::npos || (p = text.find('[', p + marker.size())) == std::string::npos) return false;
    int depth = 0;
    bool quoted = false, escaped = false, foundEnd = false;
    size_t begin = 0;
    for (; p < text.size(); ++p) {
        const char c = text[p];
        if (quoted) {
            if (escaped) escaped = false;
            else if (c == '\\') escaped = true;
            else if (c == '\"') quoted = false;
            continue;
        }
        if (c == '\"') quoted = true;
        else if (c == '{') {
            if (depth++ == 0) begin = p + 1;
        } else if (c == '}') {
            if (depth == 0) return false;
            if (--depth == 0) objects.push_back(text.substr(begin, p - begin));
        } else if (c == '[' && depth != 0) return false;
        else if (c == ']' && depth == 0) { foundEnd = true; break; }
    }
    return foundEnd && !quoted && depth == 0;
}

inline bool jsonField(const std::string& object, const std::string& key, std::string& value) {
    const std::string marker = jsonString(key);
    size_t p = object.find(marker);
    if (p == std::string::npos || (p = object.find(':', p + marker.size())) == std::string::npos) return false;
    ++p;
    while (p < object.size() && (object[p] == ' ' || object[p] == '\n' || object[p] == '\r' || object[p] == '\t')) ++p;
    if (p == object.size()) return false;
    if (object[p] == '\"') {
        const size_t end = object.find('\"', ++p);
        if (end == std::string::npos) return false;
        value = object.substr(p, end - p);
        return true;
    }
    size_t end = p;
    while (end < object.size() && object[end] != ',' && object[end] != '\n' && object[end] != '\r' &&
           object[end] != ' ' && object[end] != '}') ++end;
    value = object.substr(p, end - p);
    return !value.empty();
}

inline bool jsonNumberField(const std::string& object, const std::string& key, double& value) {
    std::string field;
    if (!jsonField(object, key, field)) return false;
    try {
        size_t used = 0;
        value = std::stod(field, &used);
        return used == field.size() && std::isfinite(value);
    } catch (...) {
        return false;
    }
}

}  // namespace tools
