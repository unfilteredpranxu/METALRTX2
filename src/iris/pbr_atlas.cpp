#include "metalrtx/pbr_atlas.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>

#ifdef METALRTX_HAS_UPSTREAM_SHADERS
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif
#include <stb_image.h>
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
#endif

namespace metalrtx_iris {

namespace {

constexpr uint32_t kMaxTileDim = 2048u;

bool extract_json_string_field(const std::string& json, const char* key, std::string& out_val) {
    std::string pat = std::string("\"") + key + "\"";
    size_t pos = json.find(pat);
    if (pos == std::string::npos) return false;
    pos += pat.size();
    while (pos < json.size() && std::isspace(static_cast<unsigned char>(json[pos]))) ++pos;
    if (pos >= json.size() || json[pos] != ':') return false;
    ++pos;
    while (pos < json.size() && std::isspace(static_cast<unsigned char>(json[pos]))) ++pos;
    if (pos >= json.size() || json[pos] != '"') return false;
    ++pos;
    std::string val;
    while (pos < json.size() && json[pos] != '"') {
        if (json[pos] == '\\' && pos + 1 < json.size()) {
            ++pos;
        }
        val.push_back(json[pos++]);
    }
    if (pos >= json.size()) return false;
    out_val = std::move(val);
    return true;
}

uint8_t clamp_u8(int v) {
    return static_cast<uint8_t>(std::max(0, std::min(255, v)));
}

} // namespace

std::string bedrock_to_java_texture_name(const std::string& bedrock_name) {
    struct Alias { const char* bedrock; const char* java; };
    static constexpr Alias kAliases[] = {
        { "brick_block", "bricks" },
        { "deadbush", "dead_bush" },
        { "deprecated_anvil", "anvil" },
        { "dirt_with_roots", "rooted_dirt" },
        { "end_bricks", "end_stone_bricks" },
        { "flowing_lava", "lava_flow" },
        { "flowing_water", "water_flow" },
        { "golden_rail", "powered_rail" },
        { "hardened_clay", "terracotta" },
        { "leaves", "oak_leaves" },
        { "leaves2", "acacia_leaves" },
        { "lit_blast_furnace", "blast_furnace_front_on" },
        { "lit_deepslate_redstone_ore", "deepslate_redstone_ore" },
        { "lit_furnace", "furnace_front_on" },
        { "lit_pumpkin", "jack_o_lantern" },
        { "lit_redstone_lamp", "redstone_lamp_on" },
        { "lit_redstone_ore", "redstone_ore" },
        { "lit_smoker", "smoker_front_on" },
        { "log", "oak_log" },
        { "log2", "acacia_log" },
        { "magma", "magma_block" },
        { "melon", "melon_block" },
        { "mob_spawner", "spawner" },
        { "nether_brick", "nether_bricks" },
        { "noteblock", "note_block" },
        { "planks", "oak_planks" },
        { "portal", "nether_portal" },
        { "powered_comparator", "comparator_on" },
        { "powered_repeater", "repeater_on" },
        { "quartz_ore", "nether_quartz_ore" },
        { "red_flower", "poppy" },
        { "red_nether_brick", "red_nether_bricks" },
        { "reeds", "sugar_cane" },
        { "silver_glazed_terracotta", "light_gray_glazed_terracotta" },
        { "slime", "slime_block" },
        { "small_dripleaf_block", "small_dripleaf" },
        { "stonebrick", "stone_bricks" },
        { "stonecutter_block", "stonecutter" },
        { "tallgrass", "short_grass" },
        { "trapdoor", "oak_trapdoor" },
        { "unlit_redstone_torch", "redstone_torch_off" },
        { "unpowered_comparator", "comparator" },
        { "unpowered_repeater", "repeater" },
        { "waterlily", "lily_pad" },
        { "wooden_door", "oak_door" },
        { "yellow_flower", "dandelion" },
        { "azalea_leaves_flowered", "flowering_azalea_leaves" },
        { "beetroot", "beetroots" },
        { "grass", "short_grass" },
        { "snow_layer", "snow" },
        { "double_plant", "tall_grass" },
    };
    for (const auto& a : kAliases) {
        if (bedrock_name == a.bedrock) return a.java;
    }
    return bedrock_name;
}

bool parse_bedrock_texture_set_json(const std::string& json_text, BedrockTextureSet& out_set) {
    out_set = BedrockTextureSet{};
    if (json_text.empty() || json_text.size() > 64u * 1024u) return false;
    bool any = false;
    any |= extract_json_string_field(json_text, "color", out_set.color);
    any |= extract_json_string_field(json_text, "normal", out_set.normal);
    any |= extract_json_string_field(json_text, "heightmap", out_set.heightmap);
    any |= extract_json_string_field(json_text, "metalness_emissive_roughness", out_set.mer);
    return any;
}

LabPbrPixel encode_labpbr_pixel(uint8_t nx, uint8_t ny, uint8_t ao, uint8_t height,
                                uint8_t metalness, uint8_t emissive, uint8_t roughness) {
    LabPbrPixel p{};
    p.n[0] = nx;
    p.n[1] = ny;
    p.n[2] = ao;
    p.n[3] = height;
    // LabPBR 1.3 _s encoding:
    //   R = perceptual smoothness (255 - roughness)
    //   G = metal (>= 230 -> conductor, else linear dielectric F0 capped to 229)
    //   B = porosity/SSS (0 default)
    //   A = emissive (0..254; LabPBR reserves 255 for disabled)
    p.s[0] = static_cast<uint8_t>(255u - roughness);
    p.s[1] = (metalness >= 128u) ? 230u : static_cast<uint8_t>((static_cast<uint32_t>(metalness) * 229u) / 255u);
    p.s[2] = 0u;
    p.s[3] = (emissive == 255u) ? 254u : emissive;
    return p;
}

bool bake_labpbr_tile(uint32_t width,
                      uint32_t height,
                      const uint8_t* mer_rgba,
                      const uint8_t* height_gray,
                      const uint8_t* normal_rgba,
                      PbrAtlasImage& out_tile) {
    out_tile = PbrAtlasImage{};
    if (width == 0 || height == 0 || width > kMaxTileDim || height > kMaxTileDim) {
        return false;
    }
    const size_t pixels = static_cast<size_t>(width) * static_cast<size_t>(height);
    const size_t bytes = pixels * 4u;
    out_tile.width = width;
    out_tile.height = height;
    out_tile.normal_rgba.assign(bytes, 0);
    out_tile.specular_rgba.assign(bytes, 0);

    for (uint32_t y = 0; y < height; ++y) {
        for (uint32_t x = 0; x < width; ++x) {
            size_t idx = static_cast<size_t>(y) * width + x;
            uint8_t nx = 128u, ny = 128u, ao = 255u, h = 255u;

            if (normal_rgba) {
                nx = normal_rgba[idx * 4 + 0];
                ny = normal_rgba[idx * 4 + 1];
                ao = normal_rgba[idx * 4 + 2];
                h  = height_gray ? height_gray[idx] : normal_rgba[idx * 4 + 3];
            } else if (height_gray) {
                uint32_t xm = (x > 0) ? (x - 1) : 0;
                uint32_t xp = (x + 1 < width) ? (x + 1) : (width - 1);
                uint32_t ym = (y > 0) ? (y - 1) : 0;
                uint32_t yp = (y + 1 < height) ? (y + 1) : (height - 1);
                int dx = static_cast<int>(height_gray[y * width + xp]) -
                         static_cast<int>(height_gray[y * width + xm]);
                int dy = static_cast<int>(height_gray[yp * width + x]) -
                         static_cast<int>(height_gray[ym * width + x]);
                nx = clamp_u8(128 - dx / 2);
                ny = clamp_u8(128 - dy / 2);
                h = height_gray[idx];
            }

            uint8_t metal = 0u, emis = 0u, rough = 220u;
            if (mer_rgba) {
                metal = mer_rgba[idx * 4 + 0];
                emis  = mer_rgba[idx * 4 + 1];
                rough = mer_rgba[idx * 4 + 2];
            }

            LabPbrPixel enc = encode_labpbr_pixel(nx, ny, ao, h, metal, emis, rough);
            std::memcpy(&out_tile.normal_rgba[idx * 4], enc.n, 4);
            std::memcpy(&out_tile.specular_rgba[idx * 4], enc.s, 4);
        }
    }
    return true;
}

uint64_t compute_tile_signature(const uint8_t* rgba, uint32_t width, uint32_t height, uint32_t stride_bytes) {
    if (!rgba || width == 0 || height == 0) return 0;
    uint32_t stride = (stride_bytes > 0) ? stride_bytes : (width * 4u);
    float cells[64]{};
    float sum = 0.0f;

    for (int cy = 0; cy < 8; ++cy) {
        uint32_t y0 = (static_cast<uint32_t>(cy) * height) / 8u;
        uint32_t y1 = std::max(y0 + 1u, (static_cast<uint32_t>(cy + 1) * height) / 8u);
        y1 = std::min(y1, height);
        for (int cx = 0; cx < 8; ++cx) {
            uint32_t x0 = (static_cast<uint32_t>(cx) * width) / 8u;
            uint32_t x1 = std::max(x0 + 1u, (static_cast<uint32_t>(cx + 1) * width) / 8u);
            x1 = std::min(x1, width);
            double acc = 0.0;
            uint32_t n = 0;
            for (uint32_t y = y0; y < y1; ++y) {
                const uint8_t* row = rgba + static_cast<size_t>(y) * stride;
                for (uint32_t x = x0; x < x1; ++x) {
                    float r = row[x * 4 + 0];
                    float g = row[x * 4 + 1];
                    float b = row[x * 4 + 2];
                    acc += 0.2126f * r + 0.7152f * g + 0.0722f * b;
                    ++n;
                }
            }
            float avg = (n > 0) ? static_cast<float>(acc / n) : 0.0f;
            cells[cy * 8 + cx] = avg;
            sum += avg;
        }
    }

    float mean = sum / 64.0f;
    uint64_t hash = 0;
    for (int i = 0; i < 64; ++i) {
        if (cells[i] >= mean) {
            hash |= (uint64_t{1} << i);
        }
    }
    return hash;
}

uint32_t tile_signature_distance(uint64_t a, uint64_t b) {
    uint64_t x = a ^ b;
    uint32_t count = 0;
    while (x) {
        x &= (x - 1u);
        ++count;
    }
    return count;
}

bool decode_image_rgba8(const uint8_t* bytes,
                        size_t size,
                        uint32_t& out_w,
                        uint32_t& out_h,
                        std::vector<uint8_t>& out_rgba) {
    out_w = 0;
    out_h = 0;
    out_rgba.clear();
#ifdef METALRTX_HAS_UPSTREAM_SHADERS
    if (!bytes || size == 0 || size > 32u * 1024u * 1024u) return false;
    int w = 0, h = 0, comp = 0;
    unsigned char* decoded = stbi_load_from_memory(bytes, static_cast<int>(size), &w, &h, &comp, 4);
    if (!decoded || w <= 0 || h <= 0 || static_cast<uint32_t>(w) > 4096u || static_cast<uint32_t>(h) > 4096u) {
        if (decoded) stbi_image_free(decoded);
        return false;
    }
    out_w = static_cast<uint32_t>(w);
    out_h = static_cast<uint32_t>(h);
    size_t nbytes = static_cast<size_t>(out_w) * static_cast<size_t>(out_h) * 4u;
    out_rgba.assign(decoded, decoded + nbytes);
    stbi_image_free(decoded);
    return true;
#else
    (void)bytes; (void)size;
    return false;
#endif
}

} // namespace metalrtx_iris
