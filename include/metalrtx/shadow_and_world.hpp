#pragma once
#include "metalrtx/iris_gles.hpp"
#include "metalrtx/iris_pipeline.hpp"
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace metalrtx_iris {

struct ShadowCameraParams {
    float sun_dir[3]{ 0.35f, 0.85f, 0.38f };
    float camera_pos[3]{ 0.0f, 64.0f, 0.0f };
    float shadow_distance = 128.0f;
    float shadow_interval_size = 2.0f;
    float shadow_map_resolution = 2048.0f;
    float near_plane = -128.0f;
    float far_plane = 256.0f;
};

struct ShadowMatrices {
    float shadow_model_view[16]{};
    float shadow_projection[16]{};
    float shadow_model_view_inv[16]{};
    float shadow_projection_inv[16]{};
};

/// Computes texel-snapped orthographic shadow camera matrices matching Iris's
/// shadow pass math (eliminates shadow edge shimmering as the camera moves).
ShadowMatrices compute_shadow_matrices(const ShadowCameraParams& params);

/// Returns a deterministic 256x256 (or custom size) tileable RGBA8 noise image
/// used by Iris packs for volumetric clouds, dithering, water ripples & film grain.
std::vector<uint8_t> generate_tileable_noise_rgba8(uint32_t size = 256, uint32_t seed = 0x9E3779B9u);

/// Computes Iris's standard derived sky color from sun elevation & rain strength.
void estimate_sky_color(float sun_y, float rain_strength, float out_rgb[3]);

/// Computes Iris's standard derived fog color from sky color, dimension & underwater flag.
void estimate_fog_color(const float sky_rgb[3], int dimension, bool underwater, float out_rgb[3]);

/// Tracks active color target ping-pong masks and clear requirements across a full
/// Iris deferred -> composite -> final render pass sequence.
struct ResolvedPassAttachments {
    std::string stage_name;
    StagePhase phase = StagePhase::Composite;
    std::vector<int> write_targets;
    std::vector<int> read_alt_mask; // 1 = read flipped buffer B, 0 = read buffer A
    bool flip_after = false;
    bool writes_depth = false;
};

std::vector<ResolvedPassAttachments> resolve_pass_ping_pong(const IrisPipelinePlan& plan);

/// Evaluates whether a Minecraft Bedrock block-state property string matches an
/// Iris block.properties rule (e.g. "waterlogged=true", "lit=true", "layers=8").
bool matches_block_state_rule(const std::string& prop_key,
                              const std::string& expected_val,
                              const std::string& actual_val);

/// Returns all canonical block-state property keys tracked for Iris block.properties
/// matching (waterlogged, berries, layers, moisture, vault_state, etc.).
const std::vector<std::string>& canonical_block_state_keys();

/// Returns true if key is one of the canonical Minecraft block-state keys.
bool is_known_block_state_key(const std::string& key);

/// Evaluates a colon- or space-separated rule list (e.g. "waterlogged=true powered=false")
/// against a map of actual block-state properties.
bool matches_block_state_rule_list(const std::string& rules,
                                   const std::vector<std::pair<std::string, std::string>>& actual_props);

} // namespace metalrtx_iris
