#include "metalrtx/shader_options.hpp"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <sstream>

namespace metalrtx_iris {

namespace {

std::string trim(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) {
        --end;
    }
    return s.substr(start, end - start);
}

std::string to_lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

} // namespace

void ShaderOptionStore::parse(const std::string& text) {
    std::istringstream iss(text);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        std::string t = trim(line);
        if (t.empty() || t[0] == '#' || t[0] == '!') {
            continue;
        }
        size_t eq = t.find('=');
        size_t col = t.find(':');
        size_t sep = std::string::npos;
        if (eq != std::string::npos && col != std::string::npos) {
            sep = std::min(eq, col);
        } else {
            sep = (eq != std::string::npos) ? eq : col;
        }
        if (sep == std::string::npos) {
            values_[t] = "";
            continue;
        }
        std::string key = trim(t.substr(0, sep));
        std::string val = trim(t.substr(sep + 1));
        if (!key.empty()) {
            values_[key] = val;
        }
    }
}

std::string ShaderOptionStore::serialize() const {
    std::ostringstream oss;
    for (const auto& kv : values_) {
        oss << kv.first << '=' << kv.second << '\n';
    }
    return oss.str();
}

void ShaderOptionStore::set(const std::string& key, const std::string& value) {
    values_[key] = value;
}

bool ShaderOptionStore::has(const std::string& key) const {
    return values_.find(key) != values_.end();
}

std::string ShaderOptionStore::get(const std::string& key, const std::string& fallback) const {
    auto it = values_.find(key);
    return (it == values_.end()) ? fallback : it->second;
}

bool ShaderOptionStore::get_bool(const std::string& key, bool fallback) const {
    auto it = values_.find(key);
    if (it == values_.end()) return fallback;
    std::string v = to_lower(it->second);
    if (v == "true" || v == "1" || v == "yes" || v == "on") return true;
    if (v == "false" || v == "0" || v == "no" || v == "off") return false;
    return fallback;
}

float ShaderOptionStore::get_float(const std::string& key, float fallback) const {
    auto it = values_.find(key);
    if (it == values_.end() || it->second.empty()) return fallback;
    char* end = nullptr;
    float val = std::strtof(it->second.c_str(), &end);
    if (end == it->second.c_str()) return fallback;
    return val;
}

void ShaderOptionStore::erase(const std::string& key) {
    values_.erase(key);
}

void ShaderOptionStore::clear() {
    values_.clear();
}

std::vector<std::string> ShaderOptionStore::keys_with_prefix(const std::string& prefix) const {
    std::vector<std::string> out;
    for (const auto& kv : values_) {
        if (kv.first.compare(0, prefix.size(), prefix) == 0) {
            out.push_back(kv.first);
        }
    }
    return out;
}

} // namespace metalrtx_iris
