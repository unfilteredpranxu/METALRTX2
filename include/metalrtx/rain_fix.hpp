#pragma once
#include <cstdint>
#include <string>

namespace metalrtx_iris {

/// World-space & precision parameters for the fixed Iris rain vertex shader.
/// Eliminates all 5 bugs found in legacy weather rendering:
///   1. floor() cell/camera split (no negative-coord shift or roof leak)
///   2. clamped radial fade (no negative alpha at 21x21 grid corners)
///   3. full modern height span (-64 .. +320 = 384 blocks)
///   4. fract()-based scroll wrap (no floating-point jitter over long sessions)
///   5. consistent vertical UV sign
struct RainConfig {
    float height_top = 320.0f;
    float height_span = 384.0f; // covers [-64, +320]
    float grid_radius = 10.0f;  // 21x21 grid
    float column_half_height = 10.0f;
};

/// Returns the fixed GLSL 320 ES rain vertex shader snippet.
std::string build_fixed_rain_vertex_snippet(const RainConfig& cfg = RainConfig{});

/// Pure C++ mirror of the clamped radial fade calculation for unit testing.
float compute_rain_corner_alpha(float dx, float dz, float grid_radius, float rain_strength);

/// Pure C++ mirror of the world surface height decode for unit testing.
float decode_rain_surface_y(float encoded_r, const RainConfig& cfg = RainConfig{});

} // namespace metalrtx_iris
