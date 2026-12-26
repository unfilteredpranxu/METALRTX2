#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace metalrtx_iris {

struct BedrockTextureSet {
    std::string color;
    std::string normal;
    std::string heightmap;
    std::string mer; // metalness_emissive_roughness (RGB)
};

struct LabPbrPixel {
    uint8_t n[4]{ 128, 128, 255, 255 }; // _n: RG=tangent normal, B=AO, A=height
    uint8_t s[4]{ 0, 0, 0, 0 };         // _s: R=smoothness, G=F0/metal, B=porosity/SSS, A=emissive
};

struct PbrAtlasImage {
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint8_t> normal_rgba;   // _n atlas (RGBA8)
    std::vector<uint8_t> specular_rgba; // _s atlas (RGBA8)
};

/// Maps Bedrock block texture names (e.g. "leaves2", "lit_pumpkin", "tallgrass")
/// to Java Edition names used by Iris block.properties / match_atlas.
std::string bedrock_to_java_texture_name(const std::string& bedrock_name);

/// Parses a Bedrock .texture_set.json file without exceptions or regex.
bool parse_bedrock_texture_set_json(const std::string& json_text, BedrockTextureSet& out_set);

/// Converts Bedrock MER (R=metalness, G=emissive, B=roughness) + optional height/AO
/// into a LabPBR 1.3 _n/_s pixel pair.
LabPbrPixel encode_labpbr_pixel(uint8_t nx, uint8_t ny, uint8_t ao, uint8_t height,
                                uint8_t metalness, uint8_t emissive, uint8_t roughness);

/// Generates a LabPBR _n/_s tile from RGBA8 MER and optional heightmap buffer.
/// Allocation is bounded (max 2048x2048 per tile) so bad inputs never OOM-crash.
bool bake_labpbr_tile(uint32_t width,
                      uint32_t height,
                      const uint8_t* mer_rgba,
                      const uint8_t* height_gray,
                      const uint8_t* normal_rgba,
                      PbrAtlasImage& out_tile);

/// Computes a 64-bit average-luma perceptual signature of an RGBA8 tile (used
/// by atlas tile matching to identify block textures inside Bedrock's atlas).
uint64_t compute_tile_signature(const uint8_t* rgba, uint32_t width, uint32_t height, uint32_t stride_bytes = 0);

/// Returns Hamming distance between two 64-bit perceptual tile signatures.
uint32_t tile_signature_distance(uint64_t a, uint64_t b);

/// Loads RGBA8 pixels from an encoded PNG/TGA/JPEG memory buffer when compiled
/// with METALRTX_HAS_UPSTREAM_SHADERS=1 (stb_image). Returns false cleanly otherwise.
bool decode_image_rgba8(const uint8_t* bytes,
                        size_t size,
                        uint32_t& out_w,
                        uint32_t& out_h,
                        std::vector<uint8_t>& out_rgba);

} // namespace metalrtx_iris
