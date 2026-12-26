#pragma once
#include <map>
#include <string>
#include <vector>

namespace metalrtx_iris {

/// Clean cross-platform Iris shader-pack `.properties` / option-values store.
/// Supports `#` / `!` comments, `key=value`, `key:value`, whitespace trimming,
/// and deterministic serialization matching iris_save_option_values_utf8 intent.
class ShaderOptionStore {
public:
    void parse(const std::string& text);
    std::string serialize() const;

    void set(const std::string& key, const std::string& value);
    bool has(const std::string& key) const;
    std::string get(const std::string& key, const std::string& fallback = "") const;
    bool get_bool(const std::string& key, bool fallback = false) const;
    float get_float(const std::string& key, float fallback = 0.0f) const;
    void erase(const std::string& key);
    void clear();

    const std::map<std::string, std::string>& entries() const { return values_; }
    std::vector<std::string> keys_with_prefix(const std::string& prefix) const;

private:
    std::map<std::string, std::string> values_;
};

} // namespace metalrtx_iris
