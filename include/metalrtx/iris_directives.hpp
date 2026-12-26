#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace metalrtx_iris {

enum class ColortexFormat : uint8_t {
    RGBA8,
    RGBA16F,
    RGBA32F,
    R11G11B10F,
    RGB16F,
    RG16F,
    RG32F,
    R16F,
    R32F,
    RGB8,
};

struct StageDirectives {
    std::vector<int> draw_buffers; // e.g. {0, 1, 2, 3} from DRAWBUFFERS / RENDERTARGETS
    bool has_draw_buffers = false;
};

struct PackDirectives {
    int shadow_map_resolution = 2048;
    int noise_texture_resolution = 256;
    float shadow_distance = 128.0f;
    float sun_path_rotation = -40.0f;
    float eye_brightness_halflife = 10.0f;
    float center_depth_halflife = 1.0f;
    float wetness_halflife = 600.0f;
    float dryness_halflife = 200.0f;
    float ambient_occlusion_level = 1.0f;
    bool shadow_hardware_filtering = true;
    bool generate_shadow_mipmap = false;
    bool shadowtex0_mipmap = false;
    bool shadowtex1_mipmap = false;
    std::array<ColortexFormat, 16> colortex_formats;
    std::array<bool, 16> colortex_clear;
    std::array<bool, 16> colortex_mipmap;

    PackDirectives();
};

/// Parses an Iris/OptiFine pixel format token (e.g. "RGBA16F", "R11G11B10F").
ColortexFormat parse_colortex_format(const std::string& token, bool* recognized = nullptr);

/// Extracts /* DRAWBUFFERS:... */ and /* RENDERTARGETS:... */ from a fragment shader.
StageDirectives parse_stage_directives(const std::string& source);

/// Accumulates const int/float/bool pack directives from any shader source into `out`.
void parse_pack_const_directives(const std::string& source, PackDirectives& out);

} // namespace metalrtx_iris
