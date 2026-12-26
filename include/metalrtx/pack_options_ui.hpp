#pragma once
#include "metalrtx/shader_options.hpp"
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace metalrtx_pack {

enum class OptionControlKind : uint8_t {
    Toggle = 0,
    Steps  = 1,
    Choice = 2,
};

struct PackOptionSchemaItem {
    std::string id;
    std::string label;
    OptionControlKind kind = OptionControlKind::Toggle;
    uint32_t current_index = 0;
    uint32_t default_index = 0;
    std::vector<std::string> choices;
};

/// Strips Minecraft formatting codes (§x) and control chars from option labels.
std::string sanitize_option_label(const std::string& raw);

/// Manages live shader-pack option overrides and profile selection (clean port
/// of java_options_schema_lines + java_options_set_by_id).
class PackOptionsModel {
public:
    void clear();
    void load_from_properties(const metalrtx_iris::ShaderOptionStore& store,
                              const std::vector<std::string>& profile_names = {});

    std::vector<PackOptionSchemaItem> schema_items() const;
    std::vector<std::string> schema_lines() const;

    /// Applies an option change by id (or "java.apply" to consume pending reload).
    bool set_by_id(const std::string& id, float value);
    bool has_pending_apply() const { return pending_apply_; }
    bool consume_apply_request();

    const std::map<std::string, std::string>& overrides() const { return overrides_; }

private:
    std::vector<PackOptionSchemaItem> items_;
    std::map<std::string, std::string> overrides_;
    bool pending_apply_ = false;
    bool dirty_ = false;
};

} // namespace metalrtx_pack
