#include "metalrtx/bedrock_frame.hpp"
#include "metalrtx/pack_math.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace metalrtx_iris {

namespace {

constexpr float kChunkSize = 16.0f;
constexpr float kHalfChunk = 8.0f;
constexpr float kPi = 3.14159265358979323846f;

float wrap_mod_16(float value) {
    float r = std::fmod(value, kChunkSize);
    if (r < 0.0f) r += kChunkSize;
    return r;
}

float wrap_delta_16(float delta) {
    if (delta > kHalfChunk) delta -= kChunkSize;
    if (delta < -kHalfChunk) delta += kChunkSize;
    return delta;
}

float clamp01(float v) {
    return std::max(0.0f, std::min(1.0f, v));
}

float smoothstep01(float v) {
    float t = clamp01(v);
    return t * t * (3.0f - 2.0f * t);
}

int classify_fog_medium(const BedrockCameraObservation& obs) {
    // 0 = none/air, 1 = water, 2 = lava, 3 = powder snow
    if (obs.fog_start_norm >= 0.01f || obs.fog_end_norm >= 0.25f) return 0;
    float r = obs.fog_rgb[0];
    float g = obs.fog_rgb[1];
    float b = obs.fog_rgb[2];
    float max_gb = std::max(g, b);
    float max_c = std::max(r, max_gb);
    if (max_c < 0.02f) return 0;
    if (r > max_gb * 1.5f) return 2; // orange/red lava
    float min_c = std::min(r, std::min(g, b));
    float luma = 0.2126f * r + 0.7152f * g + 0.0722f * b;
    if ((max_c - min_c) < 0.25f && luma >= 0.55f) return 3; // bright neutral powder snow
    return 1; // water
}

} // namespace

BedrockFrameTracker::BedrockFrameTracker() {
    reset();
}

void BedrockFrameTracker::reset() {
    state_ = BedrockFrameState{};
    metalrtx_windows::mat4_identity(state_.prev_model_view);
    metalrtx_windows::mat4_identity(state_.prev_projection);
    has_chunk_origin_ = false;
    std::fill_n(last_chunk_mod_, 3, 0.0f);
    last_cam_y_ = 0.0f;
    has_prev_cam_y_ = false;
    has_water_surface_ = false;
    water_surface_y_ = 0.0f;
    was_underwater_ = false;
    cached_sky_luma_ = -1.0f;
    has_nether_state_ = false;
    nether_active_ = false;
    nether_debounce_ = 0;
    end_active_ = false;
    end_missing_frames_ = 0;
    has_sun_dir_ = false;
    cached_sun_dir_[0] = 0.0f;
    cached_sun_dir_[1] = 1.0f;
    cached_sun_dir_[2] = 0.0f;
    sun_is_day_ = true;
    sun_sign_known_ = false;
}

const BedrockFrameState& BedrockFrameTracker::update(const BedrockCameraObservation& obs, FrameInputs& out_inputs) {
    // 1. Copy matrices and preserve previous-frame history.
    if (!state_.has_history) {
        std::memcpy(state_.prev_model_view, obs.model_view, sizeof(state_.prev_model_view));
        std::memcpy(state_.prev_projection, obs.projection, sizeof(state_.prev_projection));
        state_.has_history = true;
    }
    std::memcpy(out_inputs.model_view, obs.model_view, sizeof(out_inputs.model_view));
    std::memcpy(out_inputs.projection, obs.projection, sizeof(out_inputs.projection));
    std::memcpy(state_.prev_model_view, obs.model_view, sizeof(state_.prev_model_view));
    std::memcpy(state_.prev_projection, obs.projection, sizeof(state_.prev_projection));

    // Derive near plane ratio safely when perspective projection is valid.
    float proj10 = obs.projection[10];
    float proj14 = obs.projection[14];
    out_inputs.near_plane = (proj10 != 0.0f && std::fabs(proj14) > 1e-6f)
        ? std::max(0.01f, std::fabs(proj14 / proj10))
        : 0.025f;

    // 2. Chunk-wrapped continuous camera tracking (matches 16-block fmod wrap in pack_frame_build).
    float raw_x = -obs.inv_translation_hint[0];
    float raw_y = -obs.inv_translation_hint[1];
    float raw_z = -obs.inv_translation_hint[2];
    if (std::fabs(raw_x) > 1e-4f || std::fabs(raw_y) > 1e-4f || std::fabs(raw_z) > 1e-4f || !obs.has_rotation_identity) {
        float mod_pos[3] = { wrap_mod_16(raw_x), wrap_mod_16(raw_y), wrap_mod_16(raw_z) };
        if (has_chunk_origin_) {
            for (int i = 0; i < 3; ++i) {
                float d = wrap_delta_16(mod_pos[i] - last_chunk_mod_[i]);
                last_chunk_mod_[i] = mod_pos[i];
                state_.wrapped_chunk_pos[i] = mod_pos[i];
                state_.unwrapped_camera_pos[i] += d;
            }
        } else {
            has_chunk_origin_ = true;
            for (int i = 0; i < 3; ++i) {
                last_chunk_mod_[i] = mod_pos[i];
                state_.wrapped_chunk_pos[i] = mod_pos[i];
                state_.unwrapped_camera_pos[i] = mod_pos[i];
            }
        }
    }

    float dt = std::clamp(obs.dt_seconds, 0.0f, 0.25f);
    out_inputs.frame_time = dt;
    out_inputs.camera_pos[0] = state_.unwrapped_camera_pos[0];
    out_inputs.camera_pos[1] = state_.unwrapped_camera_pos[1];
    out_inputs.camera_pos[2] = state_.unwrapped_camera_pos[2];

    // 3. Dimension detection (Nether fog heuristic w/ 7-frame debounce; End sky w/ 30-frame hysteresis).
    bool fog_looks_nether = false;
    if (obs.fog_far_blocks > 0.0f) {
        float f_start = obs.fog_start_norm * obs.fog_far_blocks;
        float f_end = obs.fog_end_norm * obs.fog_far_blocks;
        if (f_start >= 2.0f && f_end >= 24.0f) {
            bool end_match = (std::fabs(f_end - 96.0f) < 12.0f) ||
                             (obs.fog_far_blocks < 108.0f && obs.fog_end_norm > 0.98f);
            bool start_match = std::fabs(f_start - 10.0f) < 3.0f;
            fog_looks_nether = end_match && start_match;
        }
    }

    if (!has_nether_state_) {
        has_nether_state_ = true;
        nether_active_ = fog_looks_nether;
        nether_debounce_ = 0;
    } else if (fog_looks_nether == nether_active_) {
        nether_debounce_ = 0;
    } else if (++nether_debounce_ >= 7) {
        nether_active_ = fog_looks_nether;
        nether_debounce_ = 0;
    }

    if (obs.end_sky_drawn) {
        end_active_ = true;
        end_missing_frames_ = 0;
    } else if (end_active_) {
        if (++end_missing_frames_ >= 30) {
            end_active_ = false;
        }
    }

    if (end_active_) {
        state_.dimension = BedrockDimension::End;
    } else if (nether_active_) {
        state_.dimension = BedrockDimension::Nether;
    } else {
        state_.dimension = BedrockDimension::Overworld;
    }

    // 4. Underwater detection + surface elevation estimate.
    int medium = classify_fog_medium(obs);
    bool is_underwater = (medium == 1);
    float cam_y = state_.unwrapped_camera_pos[1];
    if (has_prev_cam_y_) {
        if (std::fabs(cam_y - last_cam_y_) > 8.0f) {
            has_water_surface_ = false;
        }
        if (is_underwater != was_underwater_) {
            water_surface_y_ = 0.5f * (cam_y + last_cam_y_);
            has_water_surface_ = true;
            state_.submerged_time = 0.0f;
        } else {
            state_.submerged_time += dt;
        }
    } else {
        state_.submerged_time += dt;
    }
    if (is_underwater && has_water_surface_ && water_surface_y_ < cam_y + 0.02f) {
        water_surface_y_ = cam_y + 0.02f;
    }
    last_cam_y_ = cam_y;
    has_prev_cam_y_ = true;
    was_underwater_ = is_underwater;
    state_.underwater = is_underwater;
    state_.water_surface_offset = has_water_surface_ ? (water_surface_y_ - cam_y) : 0.0f;

    // 5. Sky luminance smoothstep (cached when underwater or during transition).
    float raw_luma = 0.2126f * obs.fog_rgb[0] + 0.7152f * obs.fog_rgb[1] + 0.0722f * obs.fog_rgb[2];
    float smooth_luma = smoothstep01((raw_luma - 0.08f) / 0.37f);
    if (!is_underwater && state_.submerged_time > 4.0f) {
        cached_sky_luma_ = smooth_luma;
    } else if (cached_sky_luma_ < 0.0f) {
        cached_sky_luma_ = is_underwater ? 1.0f : smooth_luma;
    }
    state_.sky_luminance = (cached_sky_luma_ >= 0.0f) ? cached_sky_luma_ : smooth_luma;

    // 6. Sun direction estimate (override hour, observed sky vector, or luminance fallback).
    if (obs.has_world_time) {
        float angle = ((obs.world_hours - 6.0f) / 12.0f) * kPi;
        state_.sun_dir[0] = std::cos(angle);
        state_.sun_dir[1] = std::sin(angle);
        state_.sun_dir[2] = 0.0f;
    } else if (obs.has_sun_vector) {
        float len = std::sqrt(obs.sun_vector[0] * obs.sun_vector[0] +
                              obs.sun_vector[1] * obs.sun_vector[1] +
                              obs.sun_vector[2] * obs.sun_vector[2]);
        if (len > 0.001f) {
            cached_sun_dir_[0] = obs.sun_vector[0] / len;
            cached_sun_dir_[1] = obs.sun_vector[1] / len;
            cached_sun_dir_[2] = obs.sun_vector[2] / len;
            has_sun_dir_ = true;
            if (obs.sun_sign_hint != 0) {
                sun_is_day_ = (obs.sun_sign_hint > 0);
                sun_sign_known_ = true;
            } else if (!sun_sign_known_) {
                sun_is_day_ = (state_.sky_luminance >= 0.2f);
            }
        }
        float sign = sun_is_day_ ? 1.0f : -1.0f;
        state_.sun_dir[0] = cached_sun_dir_[0] * sign;
        state_.sun_dir[1] = cached_sun_dir_[1] * sign;
        state_.sun_dir[2] = cached_sun_dir_[2] * sign;
    } else if (has_sun_dir_) {
        float sign = sun_is_day_ ? 1.0f : -1.0f;
        state_.sun_dir[0] = cached_sun_dir_[0] * sign;
        state_.sun_dir[1] = cached_sun_dir_[1] * sign;
        state_.sun_dir[2] = cached_sun_dir_[2] * sign;
    } else {
        float elev = std::clamp(state_.sky_luminance * 1.3f - 0.45f, -1.0f, 1.0f);
        state_.sun_dir[0] = elev;
        state_.sun_dir[1] = std::sqrt(std::max(0.0f, 1.0f - elev * elev));
        state_.sun_dir[2] = 0.0f;
    }

    out_inputs.fog_color[0] = obs.fog_rgb[0];
    out_inputs.fog_color[1] = obs.fog_rgb[1];
    out_inputs.fog_color[2] = obs.fog_rgb[2];
    out_inputs.fog_start = obs.fog_start_norm * obs.fog_far_blocks;
    out_inputs.fog_end = obs.fog_end_norm * obs.fog_far_blocks;
    out_inputs.far_plane = std::max(out_inputs.near_plane + 1.0f, obs.fog_far_blocks);
    return state_;
}

uint32_t classify_bedrock_symbol(const std::string& symbol) {
    if (symbol.empty()) return BedrockFlagNone;

    if (symbol == "s_WeatherTexture") return BedrockFlagWeather;
    if (symbol == "s_SkyTexture" || symbol == "s_SunMoonTexture") return BedrockFlagSky;
    if (symbol == "CloudColor") return BedrockFlagCloud;
    if (symbol == "s_GlintTexture" || symbol == "GlintColor") return BedrockFlagGlint;
    if (symbol == "s_GlyphTexture" || symbol == "GlyphHeight" || symbol == "HudOpacity") {
        return BedrockFlagUiOrGlyph;
    }
    if (symbol == "SingleBlock") return BedrockFlagSingleBlock;
    if (symbol == "BannerColors" || symbol == "BannerUVOffsetsAndScales" || symbol == "banner") {
        return BedrockFlagBanner | BedrockFlagEntity;
    }
    if (symbol == "Bones" || symbol == "a_indices" || symbol == "skinned") {
        return BedrockFlagSkinned | BedrockFlagEntity;
    }
    if (symbol == "mob" ||
        symbol == "ChangeColor" ||
        symbol == "OverlayColor" ||
        symbol == "OutlineColor" ||
        symbol == "TileLightColor" ||
        symbol == "UVAnimation" ||
        symbol == "MatColor" ||
        symbol == "AlphaMaskedTint") {
        return BedrockFlagEntity;
    }
    if (symbol == "s_MatTexture" || symbol == "s_ParallaxTexture") {
        return BedrockFlagTerrainLike;
    }
    return BedrockFlagNone;
}

bool is_bedrock_primary_sampler(const std::string& sampler_name) {
    return sampler_name == "s_WeatherTexture" ||
           sampler_name == "s_SkyTexture" ||
           sampler_name == "s_SunMoonTexture" ||
           sampler_name == "s_ParticleTexture" ||
           sampler_name == "s_BeaconTexture" ||
           sampler_name == "s_CracksTexture" ||
           sampler_name == "s_GlyphTexture" ||
           sampler_name == "s_FlameAtlas" ||
           sampler_name == "s_MatTexture" ||
           sampler_name == "s_ParallaxTexture" ||
           sampler_name == "s_GlintTexture";
}

bool is_perspective_projection(const float proj[16]) {
    if (!proj) return false;
    return std::fabs(std::fabs(proj[11]) - 1.0f) < 0.001f &&
           std::fabs(proj[15]) < 0.001f &&
           std::fabs(proj[0]) > 0.001f &&
           std::fabs(proj[5]) > 0.001f;
}

bool is_same_matrix(const float a[16], const float b[16], float eps) {
    if (!a || !b) return false;
    for (int i = 0; i < 16; ++i) {
        if (std::fabs(a[i] - b[i]) > eps) return false;
    }
    return true;
}

} // namespace metalrtx_iris
