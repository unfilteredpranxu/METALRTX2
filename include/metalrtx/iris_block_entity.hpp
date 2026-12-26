#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace metalrtx::game {

struct BedrockVertexLayoutCheck {
    size_t buffer_size = 0;
    size_t stride = 0;
    size_t vertex_count = 0;
    size_t pos_offset = 0;
    bool has_uv = false;
    size_t uv_offset = 0;
    bool has_color = false;
    size_t color_offset = 0;
};

struct MobWrapperSpec {
    bool is_banner = false;
    bool has_glint = false;
    bool has_overlay = false;
    bool has_uv_anim = false;
    uint32_t banner_layers = 0; // clamped 0..16
};

/// Expands quad count into triangle index list (0,1,2, 0,2,3) safely with overflow checks.
bool expand_quad_indices(uint32_t quad_count, std::vector<uint32_t>& out_indices);

/// Validates a Bedrock chunk/entity vertex buffer layout before reading GPU bytes.
bool validate_vertex_layout(const BedrockVertexLayoutCheck& check);

/// Synthesizes a compile-safe Metal Shading Language wrapper for Bedrock mob,
/// entity, banner, and glint draws matching the recovered mob_program contract.
std::string build_mob_wrapper_msl(const MobWrapperSpec& spec);

} // namespace metalrtx::game
