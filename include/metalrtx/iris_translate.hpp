#pragma once
#include "metalrtx/glsl_preprocessor.hpp"
#include <string>
#include <vector>

namespace metalrtx_iris {

enum class ShaderStage {
    Vertex,
    Fragment,
    Compute,
};

struct TranslatedShader {
    ShaderStage stage = ShaderStage::Fragment;
    std::string glsl_es_source;      // Preprocessed & normalized GLSL 320 es
    std::string metal_msl_source;    // Populated when upstream glslang + SPIRV-Cross are linked
    std::vector<std::string> uniforms;
    std::vector<std::string> samplers;
    bool used_spirv_cross = false;
};

/// Rewrites legacy OpenGL GLSL (120/130/150/330) into clean GLSL 320 ES, extracts
/// uniform & sampler bindings, and when built with METALRTX_HAS_UPSTREAM_SHADERS=1
/// compiles GLSL -> SPIR-V (glslang) -> Metal MSL (SPIRV-Cross CompilerMSL).
bool translate_iris_shader(const std::string& raw_source,
                           ShaderStage stage,
                           const std::string& filename,
                           GlslPreprocessor& pp,
                           TranslatedShader& out_shader,
                           std::string& error_out);

/// Standalone GLSL legacy-to-320-ES normalizer (used before glslang & in unit tests).
std::string normalize_glsl_to_320es(const std::string& source, ShaderStage stage);

} // namespace metalrtx_iris
