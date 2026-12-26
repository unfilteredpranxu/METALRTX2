#import <Foundation/Foundation.h>
#include "metalrtx/modules.hpp"
#include "metalrtx/pack_math.hpp"
#include <string>
#include <vector>

namespace metalrtx {

namespace {

struct SettingEntry {
    const char* key;
    float max_value;
    float default_value;
    float current_value;
};

// Base settings table (extend freely to add custom toggles/tuning knobs).
std::vector<SettingEntry>& settings_table() {
    static std::vector<SettingEntry> table = {
        { "shadow_distance", 256.0f, 96.0f, 96.0f },
        { "exposure",        4.0f,   1.0f,  1.0f  },
        { "bloom_strength",  2.0f,   0.35f, 0.35f },
        { "ao_strength",     2.0f,   1.0f,  1.0f  },
    };
    return table;
}

bool gRendererEnabled = false;
NSString* const kPrefix = @"metalrtx_";
NSString* const kEnabledKey = @"metalrtx_renderer_enabled";

} // namespace

/// Reads each setting from NSUserDefaults with NaN/Inf fallback to default
/// and upper clamping via sanitize_setting_float().
void settings_load() {
    NSUserDefaults* defaults = [NSUserDefaults standardUserDefaults];
    for (auto& entry : settings_table()) {
        NSString* fullKey = [kPrefix stringByAppendingString:[NSString stringWithUTF8String:entry.key]];
        if ([defaults objectForKey:fullKey] == nil) {
            entry.current_value = entry.default_value;
        } else {
            float raw = [defaults floatForKey:fullKey];
            entry.current_value = metalrtx_windows::sanitize_setting_float(
                raw, entry.max_value, entry.default_value);
        }
    }
    gRendererEnabled = [defaults boolForKey:kEnabledKey];
}

bool is_renderer_enabled() {
    return gRendererEnabled;
}

void set_renderer_enabled(bool enabled) {
    gRendererEnabled = enabled;
    [[NSUserDefaults standardUserDefaults] setBool:enabled forKey:kEnabledKey];
}

} // namespace metalrtx
