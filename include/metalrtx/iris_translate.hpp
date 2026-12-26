#pragma once
#include "metalrtx/glsl_preprocessor.hpp"
#include "metalrtx/iris_pipeline.hpp"
#include "metalrtx/metal_translator.hpp"
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace metalrtx_iris {

enum class ShaderStage {
    Vertex,
    Fragment,
    Compute,
};

enum class SamplerSemantic : uint8_t {
    Unknown = 0,
    Colortex,    // index = 0..15 (gcolor=0, gdepth=1, gnormal=2, composite=3, gaux1..4=4..7)
    Depthtex,    // index = 0..2
    Shadowtex,   // index = 0..1
    Shadowcolor, // index = 0..1
    Noisetex,
    Lightmap,
    Normals,
    Specular,
};

struct SamplerBinding {
    std::string name;
    uint32_t binding = 0;                // Exact Metal [[texture(N)]] slot emitted by SPIRV-Cross
    SamplerSemantic semantic = SamplerSemantic::Unknown;
    int32_t index = 0;
    bool is_shadow_sampler = false;      // sampler2DShadow -> hardware compare sampler
    uint32_t sampler_slot = 0xFFFFFFFFu; // Exact Metal [[sampler(M)]] slot (0xFFFFFFFFu if none)
};

struct VaryingInterface {
    std::string type;
    std::string name;
    uint32_t location = 0;
};

struct TranslatedShader {
    ShaderStage stage = ShaderStage::Fragment;
    std::string glsl_es_source;      // Preprocessed & normalized Vulkan-ready GLSL 320 es
    std::string metal_msl_source;    // Populated when upstream glslang + SPIRV-Cross are linked
    std::string fullscreen_vert_msl; // Matching vertex shader for composite/deferred/final stages
    std::vector<std::string> uniforms;
    std::vector<std::string> samplers;
    std::vector<SamplerBinding> sampler_bindings;
    std::vector<VaryingInterface> varyings;
    std::vector<PlainUniformField> plain_uniform_fields;
    uint32_t plain_uniform_size = 0;
    bool has_plain_uniforms = false;
    bool used_spirv_cross = false;
};

/// Configures a GlslPreprocessor with standard Iris macros and a pack-aware #include resolver
/// supporting "/lib/...", relative "../", and world0/ fallback paths.
void configure_iris_preprocessor(GlslPreprocessor& pp, const IrisFiles& files);

/// Configures a GlslPreprocessor with standard Iris macros, pack #include resolver,
/// and active UI shader-pack option overrides (e.g. BLOOM=false, SHADOW_RES=1024).
void configure_iris_preprocessor(GlslPreprocessor& pp,
                                 const IrisFiles& files,
                                 const std::map<std::string, std::string>& option_overrides);

/// Maps a sampler name (e.g. colortex0, gcolor, gaux1, depthtex0, noisetex) to its semantic slot.
SamplerBinding classify_iris_sampler(const std::string& name, uint32_t binding);

/// Synthesizes a Metal fullscreen triangle vertex shader matching the fragment shader's varyings.
std::string build_fullscreen_vertex_msl(const std::vector<VaryingInterface>& frag_inputs);

/// Rewrites legacy OpenGL GLSL (120/130/150/330) into Vulkan-ready GLSL 320 ES
/// (deduplicates MLIrisUniforms, assigns explicit layout(location/binding), strips
/// desktop #extension lines, rewrites legacy built-ins).
std::string normalize_glsl_to_320es(const std::string& source,
                                    ShaderStage stage,
                                    std::vector<SamplerBinding>* out_bindings = nullptr,
                                    std::vector<VaryingInterface>* out_varyings = nullptr,
                                    const std::map<std::string, uint32_t>* fixed_varying_locations = nullptr);

/// Full pipeline: preprocess -> normalize GLSL 320 ES -> pack std140 ->
/// glslang SPIR-V -> SPIRV-Cross Metal MSL -> iOS 16-sampler sharing.
bool translate_iris_shader(const std::string& raw_source,
                           ShaderStage stage,
                           const std::string& filename,
                           GlslPreprocessor& pp,
                           TranslatedShader& out_shader,
                           std::string& error_out,
                           const std::map<std::string, uint32_t>* fixed_varying_locations = nullptr);

} // namespace metalrtx_iris
