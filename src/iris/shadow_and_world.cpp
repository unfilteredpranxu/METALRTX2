#include "metalrtx/shadow_and_world.hpp"
#include "metalrtx/pack_math.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace metalrtx_iris {

namespace {

void normalize3(float v[3]) {
    float len = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (len > 1e-6f) {
        v[0] /= len;
        v[1] /= len;
        v[2] /= len;
    } else {
        v[0] = 0.0f;
        v[1] = 1.0f;
        v[2] = 0.0f;
    }
}

void cross3(const float a[3], const float b[3], float out[3]) {
    out[0] = a[1] * b[2] - a[2] * b[1];
    out[1] = a[2] * b[0] - a[0] * b[2];
    out[2] = a[0] * b[1] - a[1] * b[0];
}

float dot3(const float a[3], const float b[3]) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

void make_ortho(float left, float right, float bottom, float top, float z_near, float z_far, float m[16]) {
    std::memset(m, 0, sizeof(float) * 16);
    float rl = (right - left);
    float tb = (top - bottom);
    float fn = (z_far - z_near);
    if (std::fabs(rl) < 1e-6f) rl = 1.0f;
    if (std::fabs(tb) < 1e-6f) tb = 1.0f;
    if (std::fabs(fn) < 1e-6f) fn = 1.0f;
    m[0]  = 2.0f / rl;
    m[5]  = 2.0f / tb;
    m[10] = -1.0f / fn; // Metal NDC Z is [0, 1]
    m[12] = -(right + left) / rl;
    m[13] = -(top + bottom) / tb;
    m[14] = -z_near / fn;
    m[15] = 1.0f;
}

} // namespace

ShadowMatrices compute_shadow_matrices(const ShadowCameraParams& params) {
    ShadowMatrices res{};
    float d = (params.shadow_distance > 1.0f) ? params.shadow_distance : 128.0f;
    float map_res = (params.shadow_map_resolution >= 64.0f) ? params.shadow_map_resolution : 2048.0f;

    float fwd[3] = { params.sun_dir[0], params.sun_dir[1], params.sun_dir[2] };
    // Always orient shadow light downward from above horizon (flip to moon at night)
    if (fwd[1] < 0.0f) {
        fwd[0] = -fwd[0];
        fwd[1] = -fwd[1];
        fwd[2] = -fwd[2];
    }
    normalize3(fwd);

    float ref_up[3] = { 0.0f, 1.0f, 0.0f };
    if (std::fabs(dot3(fwd, ref_up)) > 0.99f) {
        ref_up[0] = 0.0f; ref_up[1] = 0.0f; ref_up[2] = 1.0f;
    }

    float right[3]{};
    cross3(ref_up, fwd, right);
    normalize3(right);
    float up[3]{};
    cross3(fwd, right, up);
    normalize3(up);

    // Column-major view matrix looking from sun toward origin
    float* mv = res.shadow_model_view;
    mv[0] = right[0]; mv[4] = right[1]; mv[8]  = right[2]; mv[12] = 0.0f;
    mv[1] = up[0];    mv[5] = up[1];    mv[9]  = up[2];    mv[13] = 0.0f;
    mv[2] = fwd[0];   mv[6] = fwd[1];   mv[10] = fwd[2];   mv[14] = 0.0f;
    mv[3] = 0.0f;     mv[7] = 0.0f;     mv[11] = 0.0f;     mv[15] = 1.0f;

    // Texel-snap camera offset in shadow light space to eliminate shimmering
    float half_extent = d;
    float interval = (params.shadow_interval_size > 0.0f) ? params.shadow_interval_size : 2.0f;
    float texel_world = std::max(interval / 16.0f, (2.0f * half_extent) / map_res);

    float sx = dot3(params.camera_pos, right);
    float sy = dot3(params.camera_pos, up);
    float snap_x = sx - std::floor(sx / texel_world) * texel_world;
    float snap_y = sy - std::floor(sy / texel_world) * texel_world;
    mv[12] = snap_x;
    mv[13] = snap_y;
    mv[14] = -half_extent * 0.5f;

    make_ortho(-half_extent, half_extent, -half_extent, half_extent,
               params.near_plane, params.far_plane, res.shadow_projection);

    metalrtx_windows::mat4_invert(res.shadow_model_view, res.shadow_model_view_inv);
    metalrtx_windows::mat4_invert(res.shadow_projection, res.shadow_projection_inv);
    return res;
}

std::vector<uint8_t> generate_tileable_noise_rgba8(uint32_t size, uint32_t seed) {
    if (size == 0 || size > 512) size = 256;
    std::vector<uint8_t> px(static_cast<size_t>(size) * static_cast<size_t>(size) * 4u);
    uint32_t state = seed ? seed : 0x9E3779B9u;
    auto next_byte = [&state]() -> uint8_t {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return static_cast<uint8_t>((state >> 24) & 0xFFu);
    };
    for (size_t i = 0; i < px.size(); ++i) {
        px[i] = next_byte();
    }
    return px;
}

void estimate_sky_color(float sun_y, float rain_strength, float out_rgb[3]) {
    float day = std::clamp(sun_y * 1.6f + 0.2f, 0.0f, 1.0f);
    float rain = std::clamp(rain_strength, 0.0f, 1.0f);
    // Clear day zenith ~ (0.47, 0.65, 1.0), night ~ (0.04, 0.06, 0.12)
    float r = 0.04f + day * 0.43f;
    float g = 0.06f + day * 0.59f;
    float b = 0.12f + day * 0.88f;
    // Rain desaturates toward cool gray
    float luma = 0.2126f * r + 0.7152f * g + 0.0722f * b;
    out_rgb[0] = r + (luma * 0.85f - r) * rain * 0.65f;
    out_rgb[1] = g + (luma * 0.88f - g) * rain * 0.65f;
    out_rgb[2] = b + (luma * 0.95f - b) * rain * 0.65f;
}

void estimate_fog_color(const float sky_rgb[3], int dimension, bool underwater, float out_rgb[3]) {
    if (underwater) {
        out_rgb[0] = 0.06f;
        out_rgb[1] = 0.22f;
        out_rgb[2] = 0.42f;
        return;
    }
    if (dimension == 1) { // Nether
        out_rgb[0] = 0.24f;
        out_rgb[1] = 0.06f;
        out_rgb[2] = 0.04f;
        return;
    }
    if (dimension == 2) { // End
        out_rgb[0] = 0.09f;
        out_rgb[1] = 0.07f;
        out_rgb[2] = 0.11f;
        return;
    }
    // Overworld blends sky toward brighter horizon haze
    out_rgb[0] = std::clamp(sky_rgb[0] * 0.85f + 0.15f, 0.0f, 1.0f);
    out_rgb[1] = std::clamp(sky_rgb[1] * 0.88f + 0.12f, 0.0f, 1.0f);
    out_rgb[2] = std::clamp(sky_rgb[2] * 0.92f + 0.08f, 0.0f, 1.0f);
}

std::vector<ResolvedPassAttachments> resolve_pass_ping_pong(const IrisPipelinePlan& plan) {
    std::vector<ResolvedPassAttachments> out;
    int flipped[16]{};

    for (const auto& stage : plan.stages) {
        if (!stage.enabled) continue;
        if (stage.phase != StagePhase::Deferred &&
            stage.phase != StagePhase::Composite &&
            stage.phase != StagePhase::Final) {
            continue;
        }
        ResolvedPassAttachments rp;
        rp.stage_name = stage.name;
        rp.phase = stage.phase;
        rp.write_targets = stage.draw_buffers.empty() ? std::vector<int>{ 0 } : stage.draw_buffers;
        rp.read_alt_mask.assign(flipped, flipped + 16);
        rp.writes_depth = false;
        rp.flip_after = (stage.phase != StagePhase::Final);
        if (rp.flip_after) {
            for (int t : rp.write_targets) {
                if (t >= 0 && t < 16) flipped[t] ^= 1;
            }
        }
        out.push_back(std::move(rp));
    }
    return out;
}

bool matches_block_state_rule(const std::string& prop_key,
                              const std::string& expected_val,
                              const std::string& actual_val) {
    if (prop_key.empty()) return false;
    if (expected_val == "*") return true;
    return expected_val == actual_val;
}

const std::vector<std::string>& canonical_block_state_keys() {
    static const std::vector<std::string> kKeys = {
        "active",
        "berries",
        "candles",
        "charges",
        "compare",
        "creaking_heart_state",
        "extended",
        "half",
        "hanging",
        "layers",
        "moisture",
        "ominous",
        "pickles",
        "power",
        "powered",
        "sculk_sensor_phase",
        "shrieking",
        "snowy",
        "thickness",
        "trial_spawner_state",
        "triggered",
        "uprooted",
        "vault_state",
        "waiting_for_players",
        "waterlogged",
    };
    return kKeys;
}

bool is_known_block_state_key(const std::string& key) {
    const auto& keys = canonical_block_state_keys();
    return std::binary_search(keys.begin(), keys.end(), key);
}

bool matches_block_state_rule_list(const std::string& rules,
                                   const std::vector<std::pair<std::string, std::string>>& actual_props) {
    size_t i = 0;
    bool saw_rule = false;
    while (i < rules.size()) {
        while (i < rules.size() && (rules[i] == ' ' || rules[i] == '\t' || rules[i] == ':' || rules[i] == ',')) {
            ++i;
        }
        if (i >= rules.size()) break;
        size_t end = i;
        while (end < rules.size() && rules[end] != ' ' && rules[end] != '\t' &&
               rules[end] != ':' && rules[end] != ',') {
            ++end;
        }
        std::string token = rules.substr(i, end - i);
        i = end;
        size_t eq = token.find('=');
        if (eq == std::string::npos || eq == 0) continue;
        std::string k = token.substr(0, eq);
        std::string expected = token.substr(eq + 1);
        saw_rule = true;
        bool matched = false;
        for (const auto& kv : actual_props) {
            if (kv.first == k && matches_block_state_rule(k, expected, kv.second)) {
                matched = true;
                break;
            }
        }
        if (!matched) return false;
    }
    return saw_rule;
}

} // namespace metalrtx_iris
