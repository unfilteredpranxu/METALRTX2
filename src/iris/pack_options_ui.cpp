#include "metalrtx/pack_options_ui.hpp"
#include <algorithm>
#include <cmath>
#include <sstream>

namespace metalrtx_pack {

std::string sanitize_option_label(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) {
        unsigned char b = static_cast<unsigned char>(raw[i]);
        // Strip single-byte legacy § (0xA7) + code byte
        if (b == 0xA7u && i + 1 < raw.size()) {
            ++i;
            continue;
        }
        // Strip UTF-8 § (0xC2 0xA7) + code byte
        if (b == 0xC2u && i + 2 < raw.size() && static_cast<unsigned char>(raw[i + 1]) == 0xA7u) {
            i += 2;
            continue;
        }
        if (b == '\\' || b == '/') {
            out.push_back('/');
        } else if (b < 0x20u) {
            out.push_back(' ');
        } else {
            out.push_back(static_cast<char>(b));
        }
    }
    return out;
}

void PackOptionsModel::clear() {
    items_.clear();
    overrides_.clear();
    pending_apply_ = false;
    dirty_ = false;
}

void PackOptionsModel::load_from_properties(const metalrtx_iris::ShaderOptionStore& store,
                                            const std::vector<std::string>& profile_names) {
    clear();

    if (!profile_names.empty()) {
        PackOptionSchemaItem prof;
        prof.id = "#profile";
        prof.label = "Profile";
        prof.choices = profile_names;
        prof.choices.push_back("Custom");
        prof.kind = (prof.choices.size() <= 5) ? OptionControlKind::Steps : OptionControlKind::Choice;
        prof.current_index = 0;
        prof.default_index = 0;
        items_.push_back(std::move(prof));
    }

    for (const auto& kv : store.entries()) {
        const std::string& key = kv.first;
        const std::string& val = kv.second;
        if (key.empty() || key.rfind("profile.", 0) == 0 || key == "screen" || key.rfind("screen.", 0) == 0) {
            continue;
        }
        PackOptionSchemaItem item;
        item.id = key;
        item.label = sanitize_option_label(key);
        if (val == "true" || val == "false" || val == "1" || val == "0") {
            item.kind = OptionControlKind::Toggle;
            item.choices = { "Off", "On" };
            item.default_index = (val == "true" || val == "1") ? 1u : 0u;
            item.current_index = item.default_index;
            items_.push_back(std::move(item));
        } else {
            // Expose non-boolean properties as editable display entries
            item.kind = OptionControlKind::Choice;
            item.choices = { val };
            item.default_index = 0;
            item.current_index = 0;
            items_.push_back(std::move(item));
        }
    }
}

std::vector<PackOptionSchemaItem> PackOptionsModel::schema_items() const {
    return items_;
}

std::vector<std::string> PackOptionsModel::schema_lines() const {
    std::vector<std::string> lines;
    lines.reserve(items_.size());
    for (const auto& item : items_) {
        const char* kind_str = "toggle";
        if (item.kind == OptionControlKind::Steps) kind_str = "steps";
        else if (item.kind == OptionControlKind::Choice) kind_str = "choice";

        std::ostringstream oss;
        oss << item.id << '|' << item.label << '|' << kind_str << '|'
            << item.current_index << '|' << item.default_index << '|';
        for (size_t i = 0; i < item.choices.size(); ++i) {
            if (i > 0) oss << ',';
            oss << item.choices[i];
        }
        lines.push_back(oss.str());
    }
    return lines;
}

bool PackOptionsModel::set_by_id(const std::string& id, float value) {
    if (id == "java.apply") {
        if (dirty_) pending_apply_ = true;
        return true;
    }
    if (id.empty() || std::isnan(value) || std::isinf(value)) return false;

    for (auto& item : items_) {
        if (item.id != id) continue;
        if (item.choices.empty()) return false;
        long idx = std::lround(static_cast<double>(value));
        idx = std::max<long>(0, std::min<long>(idx, static_cast<long>(item.choices.size() - 1)));
        uint32_t clamped = static_cast<uint32_t>(idx);
        if (clamped != item.current_index) {
            item.current_index = clamped;
            if (item.kind == OptionControlKind::Toggle) {
                overrides_[item.id] = (clamped != 0) ? "true" : "false";
            } else {
                overrides_[item.id] = item.choices[clamped];
            }
            dirty_ = true;
        }
        return true;
    }
    return false;
}

bool PackOptionsModel::consume_apply_request() {
    if (!pending_apply_) return false;
    pending_apply_ = false;
    dirty_ = false;
    return true;
}

} // namespace metalrtx_pack
