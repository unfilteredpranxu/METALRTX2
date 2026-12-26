#pragma once
#include <cstdint>
#include <vector>

namespace metalrtx_iris {

/// Per-tile material classification flags for Bedrock terrain atlas cells.
enum AtlasMaterialFlag : uint16_t {
    AtlasFlagNone       = 0,
    AtlasFlagCutout     = 1 << 0, // alpha < 250 observed (foliage, glass panes, grates)
    AtlasFlagTranslucent = 1 << 1, // partial alpha 1..249 (water, ice, stained glass)
    AtlasFlagWaterLike  = 1 << 2, // blue/cyan chroma translucent tile
    AtlasFlagEmissive   = 1 << 3, // bright self-lit average luminance
    AtlasFlagSnowy      = 1 << 4, // high brightness, low saturation
};

struct AtlasTileInfo {
    uint16_t flags = AtlasFlagNone;
    uint8_t emissive_level = 0; // 0..15 light level estimate
    uint8_t avg_alpha = 255;
};

/// Classifies an RGBA8 texture tile into material flags used by Iris block shaders.
AtlasTileInfo classify_atlas_tile(const uint8_t* rgba, uint32_t width, uint32_t height, uint32_t stride_bytes = 0);

/// Classifies an entire grid of tiles inside an RGBA8 texture atlas.
std::vector<AtlasTileInfo> classify_atlas_grid(const uint8_t* rgba,
                                               uint32_t atlas_w,
                                               uint32_t atlas_h,
                                               uint32_t tile_size);

/// Matches the Bedrock translucent-water heuristic while avoiding Nether portal false positives.
bool is_water_tint(float r, float g, float b, bool known_non_water);

} // namespace metalrtx_iris
