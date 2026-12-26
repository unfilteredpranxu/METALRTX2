#pragma once
#include "metalrtx/iris_directives.hpp"
#include <array>
#include <cstdint>
#include <string>

namespace metalrtx_gl {

struct ProgramBindingRequirements {
    bool has_program = false;
    uint32_t required_vertex_attrs_mask = 0;
    uint32_t bound_vertex_attrs_mask = 0;
    uint32_t required_ubo_mask = 0;
    uint32_t bound_ubo_mask = 0;
    uint32_t required_ssbo_mask = 0;
    uint32_t bound_ssbo_mask = 0;
    uint32_t required_image_mask = 0;
    uint32_t bound_image_mask = 0;
};

struct BindingCheckResult {
    bool ok = true;
    std::string message;
};

/// Validates program, vertex attributes, UBOs, SSBOs, and image units prior to
/// issuing a Metal draw/dispatch (prevents encoder validation crashes).
BindingCheckResult validate_program_bindings(const ProgramBindingRequirements& req);

/// Maps OpenGL internal texture format enums (e.g. GL_RGBA16F = 0x881A) into
/// MetalRTX ColortexFormat.
metalrtx_iris::ColortexFormat iris_gl_format_to_colortex(uint32_t gl_internal_format, bool* ok = nullptr);

} // namespace metalrtx_gl
