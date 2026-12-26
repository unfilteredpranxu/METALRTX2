#include "metalrtx/rain_fix.hpp"
#include <algorithm>
#include <cmath>
#include <sstream>

namespace metalrtx_iris {

float compute_rain_corner_alpha(float dx, float dz, float grid_radius, float rain_strength) {
    float r = (grid_radius > 0.0f) ? grid_radius : 10.0f;
    float dist = std::sqrt(dx * dx + dz * dz);
    float fade = std::clamp(dist / r, 0.0f, 1.0f);
    return ((1.0f - fade * fade) * 0.5f + 0.5f) * rain_strength;
}

float decode_rain_surface_y(float encoded_r, const RainConfig& cfg) {
    float r = std::clamp(encoded_r, 0.0f, 1.0f);
    return cfg.height_top - r * cfg.height_span;
}

std::string build_fixed_rain_vertex_snippet(const RainConfig& cfg) {
    std::ostringstream oss;
    oss << "    const vec2 ml_quad[6] = vec2[6](\n"
        << "        vec2(0.0, 0.0), vec2(1.0, 0.0), vec2(0.0, 1.0),\n"
        << "        vec2(0.0, 1.0), vec2(1.0, 0.0), vec2(1.0, 1.0));\n"
        << "    const vec2 corner = ml_quad[gl_VertexIndex % 6];\n"
        << "    const ivec2 cell = ivec2((gl_VertexIndex / 6) % 21, (gl_VertexIndex / 6) / 21);\n"
        << "    const vec2 offset = vec2(cell) - " << cfg.grid_radius << ";\n"
        << "    const float spread = length(offset);\n"
        << "    const vec2 side = spread > 0.0 ? vec2(-offset.y, offset.x) / spread * 0.5 : vec2(0.0);\n"
        << "    const float surface = " << cfg.height_top << " - texelFetch(ml_RainHeight, cell, 0).r * " << cfg.height_span << ";\n"
        << "    const float cam_y = ml_RainCell.y + ml_RainCamera.y;\n"
        << "    const float low = max(cam_y - " << cfg.column_half_height << ", surface);\n"
        << "    const float high = max(cam_y + " << cfg.column_half_height << ", surface);\n"
        << "    const vec2 centre = offset + 0.5 - ml_RainCamera.xz;\n"
        << "    const float fade = clamp(length(centre) / " << cfg.grid_radius << ", 0.0, 1.0);\n"
        << "    const float ml_rain_alpha = (high > low) ? (((1.0 - fade * fade) * 0.5 + 0.5) * ml_RainCell.w) : 0.0;\n"
        << "    const vec2 across = centre + side * (corner.x * 2.0 - 1.0);\n"
        << "    const float y_pos = mix(low, high, corner.y) - cam_y;\n"
        << "    const vec3 ml_rain_place = vec3(across.x, y_pos, across.y);\n"
        << "    const uvec2 world = uvec2(ivec2(ml_RainCell.xz) + cell - ivec2(10, 10));\n"
        << "    const uint scatter_x = world.x * world.x * 3121u + world.x * 45238971u;\n"
        << "    const uint scatter_z = world.y * world.y * 418711u + world.y * 13761u;\n"
        << "    const float phase = float((scatter_x + scatter_z) & 255u) / 256.0;\n"
        << "    const float speed = 3.0 + float(((scatter_x ^ scatter_z) >> 16) & 255u) / 255.0;\n"
        << "    const float scroll = fract(-(ml_RainCamera.w / 32.0) * speed - phase);\n"
        << "    const vec2 ml_rain_uv = vec2(corner.x, (mix(high, low, corner.y)) * 0.25 + scroll);\n";
    return oss.str();
}

} // namespace metalrtx_iris
