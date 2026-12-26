#include "metalrtx/atlas_classifier.hpp"
#include <algorithm>
#include <cmath>

namespace metalrtx_iris {

AtlasTileInfo classify_atlas_tile(const uint8_t* rgba, uint32_t width, uint32_t height, uint32_t stride_bytes) {
    AtlasTileInfo info;
    if (!rgba || width == 0 || height == 0) return info;
    uint32_t stride = (stride_bytes > 0) ? stride_bytes : (width * 4u);

    uint64_t sum_r = 0, sum_g = 0, sum_b = 0, sum_a = 0;
    uint64_t opaque_count = 0;
    uint64_t cutout_count = 0;
    uint64_t trans_count = 0;
    uint64_t total = static_cast<uint64_t>(width) * static_cast<uint64_t>(height);

    for (uint32_t y = 0; y < height; ++y) {
        const uint8_t* row = rgba + static_cast<size_t>(y) * stride;
        for (uint32_t x = 0; x < width; ++x) {
            uint8_t r = row[x * 4 + 0];
            uint8_t g = row[x * 4 + 1];
            uint8_t b = row[x * 4 + 2];
            uint8_t a = row[x * 4 + 3];
            sum_r += r;
            sum_g += g;
            sum_b += b;
            sum_a += a;
            if (a < 16) ++cutout_count;
            else if (a < 245) ++trans_count;
            else ++opaque_count;
        }
    }

    info.avg_alpha = static_cast<uint8_t>(sum_a / total);
    float avg_r = static_cast<float>(sum_r) / (static_cast<float>(total) * 255.0f);
    float avg_g = static_cast<float>(sum_g) / (static_cast<float>(total) * 255.0f);
    float avg_b = static_cast<float>(sum_b) / (static_cast<float>(total) * 255.0f);
    float luma = 0.2126f * avg_r + 0.7152f * avg_g + 0.0722f * avg_b;
    float max_c = std::max({ avg_r, avg_g, avg_b });
    float min_c = std::min({ avg_r, avg_g, avg_b });
    float chroma = max_c - min_c;

    if (cutout_count > total / 16) {
        info.flags |= AtlasFlagCutout;
    }
    if (trans_count > total / 8) {
        info.flags |= AtlasFlagTranslucent;
        if (avg_b > avg_r + 0.06f && chroma > 0.08f) {
            info.flags |= AtlasFlagWaterLike;
        }
    }
    if (luma > 0.85f && chroma < 0.12f && opaque_count > total / 2) {
        info.flags |= AtlasFlagSnowy;
    }
    if (luma > 0.82f && chroma > 0.20f) {
        info.flags |= AtlasFlagEmissive;
        info.emissive_level = static_cast<uint8_t>(std::clamp(static_cast<int>(std::round(luma * 15.0f)), 1, 15));
    }
    return info;
}

std::vector<AtlasTileInfo> classify_atlas_grid(const uint8_t* rgba,
                                               uint32_t atlas_w,
                                               uint32_t atlas_h,
                                               uint32_t tile_size) {
    std::vector<AtlasTileInfo> out;
    if (!rgba || tile_size == 0 || atlas_w < tile_size || atlas_h < tile_size) return out;
    uint32_t cols = atlas_w / tile_size;
    uint32_t rows = atlas_h / tile_size;
    uint32_t stride = atlas_w * 4u;
    out.reserve(static_cast<size_t>(cols) * static_cast<size_t>(rows));
    for (uint32_t ty = 0; ty < rows; ++ty) {
        for (uint32_t tx = 0; tx < cols; ++tx) {
            const uint8_t* tile_ptr = rgba + static_cast<size_t>(ty * tile_size) * stride +
                                      static_cast<size_t>(tx * tile_size) * 4u;
            out.push_back(classify_atlas_tile(tile_ptr, tile_size, tile_size, stride));
        }
    }
    return out;
}

bool is_water_tint(float r, float g, float b, bool known_non_water) {
    if (known_non_water) return false;
    float max_c = std::max({ r, g, b });
    float min_c = std::min({ r, g, b });
    return (max_c - min_c) > 0.08f && b >= r;
}

} // namespace metalrtx_iris
