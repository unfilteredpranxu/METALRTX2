#include "metalrtx/iris_program_exec.hpp"

namespace metalrtx_gl {

BindingCheckResult validate_program_bindings(const ProgramBindingRequirements& req) {
    if (!req.has_program) {
        return { false, "a draw without a program" };
    }
    uint32_t missing_attr = req.required_vertex_attrs_mask & ~req.bound_vertex_attrs_mask;
    if (missing_attr != 0) {
        for (uint32_t i = 0; i < 32u; ++i) {
            if (missing_attr & (1u << i)) {
                return { false, "no vertex buffer for attribute " + std::to_string(i) };
            }
        }
    }
    uint32_t missing_ubo = req.required_ubo_mask & ~req.bound_ubo_mask;
    if (missing_ubo != 0) {
        for (uint32_t i = 0; i < 32u; ++i) {
            if (missing_ubo & (1u << i)) {
                return { false, "no buffer at uniform block " + std::to_string(i) };
            }
        }
    }
    uint32_t missing_ssbo = req.required_ssbo_mask & ~req.bound_ssbo_mask;
    if (missing_ssbo != 0) {
        for (uint32_t i = 0; i < 32u; ++i) {
            if (missing_ssbo & (1u << i)) {
                return { false, "no buffer at storage block " + std::to_string(i) };
            }
        }
    }
    uint32_t missing_img = req.required_image_mask & ~req.bound_image_mask;
    if (missing_img != 0) {
        for (uint32_t i = 0; i < 32u; ++i) {
            if (missing_img & (1u << i)) {
                return { false, "no texture at image unit " + std::to_string(i) };
            }
        }
    }
    return { true, "" };
}

metalrtx_iris::ColortexFormat iris_gl_format_to_colortex(uint32_t gl_internal_format, bool* ok) {
    using F = metalrtx_iris::ColortexFormat;
    if (ok) *ok = true;
    switch (gl_internal_format) {
        case 0x8058u: return F::RGBA8;       // GL_RGBA8
        case 0x8051u: return F::RGB8;        // GL_RGB8
        case 0x8229u: return F::RGB8;        // GL_R8
        case 0x822Bu: return F::RGB8;        // GL_RG8
        case 0x8F94u: return F::RGB8;        // GL_R8_SNORM
        case 0x8F95u: return F::RGB8;        // GL_RG8_SNORM
        case 0x8F96u: return F::RGB8;        // GL_RGB8_SNORM
        case 0x8F97u: return F::RGBA8;       // GL_RGBA8_SNORM
        case 0x8059u: return F::RGBA8;       // GL_RGB10_A2
        case 0x8C3Du: return F::R11G11B10F;  // GL_RGB9_E5
        case 0x881Au: return F::RGBA16F;     // GL_RGBA16F
        case 0x8F9Bu: return F::RGBA16F;     // GL_RGBA16_SNORM
        case 0x805Bu: return F::RGBA16F;     // GL_RGBA16
        case 0x8814u: return F::RGBA32F;     // GL_RGBA32F
        case 0x8D70u: return F::RGBA32F;     // GL_RGBA32UI
        case 0x8D82u: return F::RGBA32F;     // GL_RGBA32I
        case 0x881Bu: return F::RGB16F;      // GL_RGB16F
        case 0x8C3Au: return F::R11G11B10F;  // GL_R11F_G11F_B10F
        case 0x822Fu: return F::RG16F;       // GL_RG16F
        case 0x8230u: return F::RG32F;       // GL_RG32F
        case 0x823Cu: return F::RG32F;       // GL_RG32UI
        case 0x823Bu: return F::RG32F;       // GL_RG32I
        case 0x822Du: return F::R16F;        // GL_R16F
        case 0x822Eu: return F::R32F;        // GL_R32F
        case 0x8236u: return F::R32F;        // GL_R32UI
        case 0x8235u: return F::R32F;        // GL_R32I
        case 0x81A5u: return F::R16F;        // GL_DEPTH_COMPONENT16
        case 0x81A6u: return F::R32F;        // GL_DEPTH_COMPONENT24
        case 0x8CACu: return F::R32F;        // GL_DEPTH_COMPONENT32F
        default:
            if (ok) *ok = false;
            return F::RGBA8;
    }
}

} // namespace metalrtx_gl
