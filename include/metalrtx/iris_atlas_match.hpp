#pragma once
#include "metalrtx/shader_options.hpp"
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace metalrtx_iris {

struct AtlasGridCell {
    uint32_t col = 0;
    uint32_t row = 0;
    uint64_t signature = 0;
    int32_t block_id = -1;
    uint8_t light_level = 0; // 0..15
    std::string block_name;
};

struct BlockIdTable {
    std::map<std::string, int32_t> name_to_id;

    /// Parses Iris `block.properties` lines (`block.10001 = minecraft:oak_leaves ...`).
    void parse(const ShaderOptionStore& block_props);

    /// Looks up a block's numeric ID (tries exact, normalized `minecraft:` prefix, and alias).
    int32_t find_id(const std::string& block_name) const;
};

/// Returns the Minecraft emissive light level (0..15) for known glowing blocks/textures
/// (e.g. glowstone=15, lava=15, torch=14, soul_lantern=10, magma=3).
uint8_t lookup_block_light_level(const std::string& texture_or_block_name);

/// Partitions an RGBA8 atlas into tile_size x tile_size cells, computes perceptual
/// hashes, and matches them against a known block signature table.
std::vector<AtlasGridCell> match_atlas_cells(const uint8_t* rgba,
                                             uint32_t width,
                                             uint32_t height,
                                             uint32_t tile_size,
                                             const std::map<uint64_t, std::string>& known_sigs,
                                             const BlockIdTable& ids,
                                             int max_hamming = 6);

} // namespace metalrtx_iris
