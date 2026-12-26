#pragma once
#include "metalrtx/iris_gles.hpp"
#include <array>
#include <cstdint>
#include <string>

namespace metalrtx_iris {

enum class BedrockDimension : uint8_t {
    Overworld = 0,
    Nether    = 1,
    End       = 2,
};

enum BedrockDrawFlags : uint32_t {
    BedrockFlagNone      = 0,
    BedrockFlagEntity    = 1u << 0,
    BedrockFlagSkinned   = 1u << 1,
    BedrockFlagBanner    = 1u << 2,
    BedrockFlagWeather   = 1u << 3,
    BedrockFlagSky       = 1u << 4,
    BedrockFlagCloud     = 1u << 5,
    BedrockFlagGlint     = 1u << 6,
    BedrockFlagUiOrGlyph = 1u << 7,
    BedrockFlagSingleBlock = 1u << 8,
    BedrockFlagTerrainLike = 1u << 9,
};

struct BedrockCameraObservation {
    float model_view[16]{};
    float projection[16]{};
    float inv_translation_hint[3]{ 0.0f, 0.0f, 0.0f };
    bool has_rotation_identity = false;
    float fog_start_norm = 0.7f; // 0..1 fraction of fog_far_blocks
    float fog_end_norm = 1.0f;   // 0..1 fraction of fog_far_blocks
    float fog_far_blocks = 192.0f;
    float fog_rgb[3]{ 0.75f, 0.85f, 1.0f };
    bool end_sky_drawn = false;
    bool has_sun_vector = false;
    float sun_vector[3]{ 0.0f, 1.0f, 0.0f };
    int32_t sun_sign_hint = 0;   // >0 day, <0 night, 0 unknown
    float dt_seconds = 1.0f / 60.0f;
    bool has_world_time = false;
    float world_hours = 12.0f;   // 0..24 when overridden
};

struct BedrockFrameState {
    BedrockDimension dimension = BedrockDimension::Overworld;
    bool underwater = false;
    float water_surface_offset = 0.0f;
    float submerged_time = 0.0f;
    float sky_luminance = 1.0f;
    float wrapped_chunk_pos[3]{ 0.0f, 0.0f, 0.0f };
    float unwrapped_camera_pos[3]{ 0.0f, 64.0f, 0.0f };
    float sun_dir[3]{ 0.0f, 1.0f, 0.0f };
    float prev_model_view[16]{};
    float prev_projection[16]{};
    bool has_history = false;
};

/// Tracks Bedrock per-frame camera state with 16-block chunk wrapping,
/// dimension detection (Nether fog debounce, End sky hysteresis), underwater
/// classification, sky luminance smoothing, and previous-frame matrix history.
class BedrockFrameTracker {
public:
    BedrockFrameTracker();

    void reset();
    const BedrockFrameState& update(const BedrockCameraObservation& obs, FrameInputs& out_inputs);
    const BedrockFrameState& state() const { return state_; }

private:
    BedrockFrameState state_{};
    bool has_chunk_origin_ = false;
    float last_chunk_mod_[3]{ 0.0f, 0.0f, 0.0f };
    float last_cam_y_ = 0.0f;
    bool has_prev_cam_y_ = false;
    bool has_water_surface_ = false;
    float water_surface_y_ = 0.0f;
    bool was_underwater_ = false;
    float cached_sky_luma_ = -1.0f;

    bool has_nether_state_ = false;
    bool nether_active_ = false;
    int nether_debounce_ = 0;

    bool end_active_ = false;
    int end_missing_frames_ = 0;

    bool has_sun_dir_ = false;
    float cached_sun_dir_[3]{ 0.0f, 1.0f, 0.0f };
    bool sun_is_day_ = true;
    bool sun_sign_known_ = false;
};

/// Classifies a Bedrock Metal uniform, buffer, attribute, or sampler identifier
/// against the exact RenderDragon / MaterialBin names observed in game pipelines.
uint32_t classify_bedrock_symbol(const std::string& symbol);

/// Returns true if a sampler name is a primary color/material texture slot in Bedrock.
bool is_bedrock_primary_sampler(const std::string& sampler_name);

/// Filters out orthographic / UI / HUD projection matrices so only true 3D
/// perspective camera matrices update live frame state (from camera_lens).
bool is_perspective_projection(const float proj[16]);

/// Compares two column-major 4x4 matrices element-wise within tolerance.
bool is_same_matrix(const float a[16], const float b[16], float eps = 1e-4f);

} // namespace metalrtx_iris
