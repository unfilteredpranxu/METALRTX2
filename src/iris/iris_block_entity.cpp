#include "metalrtx/iris_block_entity.hpp"
#include <algorithm>
#include <limits>
#include <sstream>

namespace metalrtx::game {

bool expand_quad_indices(uint32_t quad_count, std::vector<uint32_t>& out_indices) {
    out_indices.clear();
    if (quad_count == 0) return true;
    // Cap at 1M quads (6M indices / 24 MB) to prevent runaway allocations on corrupt inputs.
    if (quad_count > 1000000u) return false;
    out_indices.reserve(static_cast<size_t>(quad_count) * 6u);
    for (uint32_t q = 0; q < quad_count; ++q) {
        uint32_t base = q * 4u;
        out_indices.push_back(base + 0u);
        out_indices.push_back(base + 1u);
        out_indices.push_back(base + 2u);
        out_indices.push_back(base + 0u);
        out_indices.push_back(base + 2u);
        out_indices.push_back(base + 3u);
    }
    return true;
}

bool validate_vertex_layout(const BedrockVertexLayoutCheck& c) {
    if (c.stride == 0 || c.vertex_count == 0) return false;
    if (c.pos_offset + 12u > c.stride) return false; // float3 position
    if (c.has_uv && (c.uv_offset + 8u > c.stride)) return false;
    if (c.has_color && (c.color_offset + 4u > c.stride)) return false;
    if (c.vertex_count > (std::numeric_limits<size_t>::max() / c.stride)) return false;
    size_t required = c.vertex_count * c.stride;
    return required <= c.buffer_size;
}

std::string build_mob_wrapper_msl(const MobWrapperSpec& spec) {
    uint32_t layers = std::min<uint32_t>(spec.banner_layers, 16u);
    std::ostringstream oss;
    oss << "#include <metal_stdlib>\n"
        << "using namespace metal;\n\n"
        << "struct MobVertexIn {\n"
        << "    float3 position [[attribute(0)]];\n"
        << "    float2 uv0      [[attribute(1)]];\n"
        << "    float4 color    [[attribute(2)]];\n"
        << "    float3 normal   [[attribute(3)]];\n"
        << "};\n\n"
        << "struct MobVertexOut {\n"
        << "    float4 position [[position]];\n"
        << "    float2 uv0;\n"
        << "    float4 color;\n"
        << "    float3 normal;\n"
        << "};\n\n"
        << "struct MobUniforms {\n"
        << "    float4x4 mvp;\n"
        << "    float4 matColor;\n"
        << "    float4 overlayColor;\n"
        << "    float4 glintColor;\n"
        << "    float4 uvAnim;\n"
        << (spec.is_banner ? ("    float4 colors[" + std::to_string(std::max<uint32_t>(layers, 1u)) + "];\n") : "")
        << "};\n\n"
        << "vertex MobVertexOut metalrtx_mob_vert(MobVertexIn in [[stage_in]],\n"
        << "                                      constant MobUniforms& u [[buffer(0)]]) {\n"
        << "    MobVertexOut out;\n"
        << "    out.position = u.mvp * float4(in.position, 1.0);\n";
    if (spec.has_uv_anim) {
        oss << "    out.uv0 = in.uv0 * u.uvAnim.zw + u.uvAnim.xy;\n";
    } else {
        oss << "    out.uv0 = in.uv0;\n";
    }
    oss << "    out.color = in.color;\n"
        << "    out.normal = normalize(in.normal);\n"
        << "    return out;\n"
        << "}\n\n"
        << "fragment float4 metalrtx_mob_frag(MobVertexOut in [[stage_in]],\n"
        << "                                  texture2d<float> s_MatTexture [[texture(0)]],\n"
        << "                                  texture2d<float> s_MatTexture1 [[texture(1)]],\n"
        << "                                  sampler smp [[sampler(0)]],\n"
        << "                                  constant MobUniforms& b [[buffer(0)]]) {\n"
        << "    float4 base = s_MatTexture.sample(smp, in.uv0) * in.color * b.matColor;\n";
    if (spec.is_banner && layers > 0) {
        oss << "    float4 acc = float4(0.0);\n"
            << "    for (uint at = 0; at < " << layers << "u; ++at) {\n"
            << "        float4 tint = float4(b.colors[at].rgb, at > 0 ? 0.0 : 1.0);\n"
            << "        acc = mix(acc, tint * base, base.a);\n"
            << "    }\n"
            << "    base = acc;\n";
    }
    if (spec.has_overlay) {
        oss << "    base.rgb = mix(base.rgb, b.overlayColor.rgb, b.overlayColor.a);\n";
    }
    if (spec.has_glint) {
        oss << "    float4 glint = s_MatTexture1.sample(smp, in.uv0 * 2.0 + b.uvAnim.xy) * b.glintColor;\n"
            << "    base.rgb += glint.rgb * glint.a;\n";
    }
    oss << "    return base;\n"
        << "}\n";
    return oss.str();
}

} // namespace metalrtx::game
