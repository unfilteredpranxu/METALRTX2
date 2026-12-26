#include "metalrtx/iris_atlas_match.hpp"
#include "metalrtx/pbr_atlas.hpp"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <sstream>

namespace metalrtx_iris {

namespace {

std::string to_lower_copy(const std::string& s) {
    std::string out = s;
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
}

std::string strip_ns(const std::string& name) {
    size_t colon = name.find(':');
    return (colon != std::string::npos) ? name.substr(colon + 1) : name;
}

} // namespace

void BlockIdTable::parse(const ShaderOptionStore& block_props) {
    name_to_id.clear();
    for (const auto& kv : block_props.entries()) {
        const std::string& key = kv.first;
        if (key.compare(0, 6, "block.") != 0) continue;
        int32_t id = static_cast<int32_t>(std::strtol(key.substr(6).c_str(), nullptr, 10));
        if (id <= 0) continue;

        std::istringstream iss(kv.second);
        std::string tok;
        while (iss >> tok) {
            // Strip optional [state=val] suffix before indexing base block name.
            size_t br = tok.find('[');
            if (br != std::string::npos) tok = tok.substr(0, br);
            std::string lower = to_lower_copy(tok);
            std::string bare = strip_ns(lower);
            if (!lower.empty()) name_to_id[lower] = id;
            if (!bare.empty()) name_to_id[bare] = id;
        }
    }
}

int32_t BlockIdTable::find_id(const std::string& block_name) const {
    if (block_name.empty()) return -1;
    std::string lower = to_lower_copy(block_name);
    auto it = name_to_id.find(lower);
    if (it != name_to_id.end()) return it->second;

    std::string bare = strip_ns(lower);
    it = name_to_id.find(bare);
    if (it != name_to_id.end()) return it->second;

    std::string aliased = bedrock_to_java_texture_name(bare);
    it = name_to_id.find(aliased);
    if (it != name_to_id.end()) return it->second;

    it = name_to_id.find("minecraft:" + aliased);
    if (it != name_to_id.end()) return it->second;
    return -1;
}

uint8_t lookup_block_light_level(const std::string& texture_or_block_name) {
    std::string s = strip_ns(to_lower_copy(texture_or_block_name));
    if (s.empty()) return 0;

    if (s.find("glowstone") != std::string::npos ||
        s.find("sea_lantern") != std::string::npos ||
        s.find("shroomlight") != std::string::npos ||
        s.find("jack_o_lantern") != std::string::npos ||
        s.find("lit_pumpkin") != std::string::npos ||
        s.find("beacon") != std::string::npos ||
        s.find("lava") != std::string::npos ||
        s.find("lantern") != std::string::npos ||
        s.find("froglight") != std::string::npos ||
        s.find("fire") != std::string::npos) {
        if (s.find("soul_") != std::string::npos) return 10;
        return 15;
    }
    if (s.find("torch") != std::string::npos ||
        s.find("end_rod") != std::string::npos ||
        s.find("glow_berries") != std::string::npos) {
        return (s.find("soul_") != std::string::npos) ? 10 : 14;
    }
    if (s.find("redstone_lamp") != std::string::npos) return 15;
    if (s.find("glow_lichen") != std::string::npos ||
        s.find("redstone_torch") != std::string::npos) return 7;
    if (s.find("crying_obsidian") != std::string::npos) return 10;
    if (s.find("magma") != std::string::npos) return 3;
    if (s.find("amethyst_cluster") != std::string::npos) return 5;
    if (s.find("sculk_catalyst") != std::string::npos ||
        s.find("ender_chest") != std::string::npos) return 6;
    return 0;
}

std::vector<AtlasGridCell> match_atlas_cells(const uint8_t* rgba,
                                             uint32_t width,
                                             uint32_t height,
                                             uint32_t tile_size,
                                             const std::map<uint64_t, std::string>& known_sigs,
                                             const BlockIdTable& ids,
                                             int max_hamming) {
    std::vector<AtlasGridCell> out;
    if (!rgba || width == 0 || height == 0 || tile_size == 0) return out;
    if (tile_size > 256 || width > 8192 || height > 8192) return out;

    const uint32_t cols = width / tile_size;
    const uint32_t rows = height / tile_size;
    std::vector<uint8_t> tile(static_cast<size_t>(tile_size) * tile_size * 4u);

    for (uint32_t r = 0; r < rows; ++r) {
        for (uint32_t c = 0; c < cols; ++c) {
            uint64_t alpha_sum = 0;
            for (uint32_t ty = 0; ty < tile_size; ++ty) {
                const size_t src_off = (static_cast<size_t>(r * tile_size + ty) * width + c * tile_size) * 4u;
                const size_t dst_off = static_cast<size_t>(ty) * tile_size * 4u;
                std::copy_n(rgba + src_off, tile_size * 4u, tile.data() + dst_off);
                for (uint32_t tx = 0; tx < tile_size; ++tx) {
                    alpha_sum += rgba[src_off + tx * 4u + 3u];
                }
            }
            if (alpha_sum == 0) continue; // skip empty padding slots

            uint64_t sig = compute_tile_signature(tile.data(), tile_size, tile_size);
            int best_dist = max_hamming + 1;
            std::string best_name;
            for (const auto& kv : known_sigs) {
                int d = tile_signature_distance(sig, kv.first);
                if (d < best_dist) {
                    best_dist = d;
                    best_name = kv.second;
                    if (d == 0) break;
                }
            }
            if (!best_name.empty()) {
                AtlasGridCell cell;
                cell.col = c;
                cell.row = r;
                cell.signature = sig;
                cell.block_name = best_name;
                cell.block_id = ids.find_id(best_name);
                cell.light_level = lookup_block_light_level(best_name);
                out.push_back(std::move(cell));
            }
        }
    }
    return out;
}

} // namespace metalrtx_iris
