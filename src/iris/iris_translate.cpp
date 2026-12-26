#include "metalrtx/iris_translate.hpp"
#include "metalrtx/metal_translator.hpp"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <sstream>

#ifdef METALRTX_HAS_UPSTREAM_SHADERS
#include <glslang/Public/ShaderLang.h>
#include <glslang/Public/ResourceLimits.h>
#include <SPIRV/GlslangToSpv.h>
#include <spirv_msl.hpp>
#endif

namespace metalrtx_iris {

namespace {

inline bool is_ident_char(unsigned char c) {
    return std::isalnum(c) || c == '_';
}

inline size_t skip_ws(const std::string& s, size_t i) {
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    return i;
}

void push_unique(std::vector<std::string>& out, const std::string& name) {
    if (!name.empty() && std::find(out.begin(), out.end(), name) == out.end()) {
        out.push_back(name);
    }
}

// Replaces standalone identifier tokens (respecting word boundaries).
std::string replace_ident(const std::string& src, const char* from, const char* to) {
    const size_t from_len = std::char_traits<char>::length(from);
    size_t pos = src.find(from);
    if (pos == std::string::npos) return src;

    std::string out;
    out.reserve(src.size() + 16);
    size_t prev = 0;
    while (pos != std::string::npos) {
        bool left_ok = (pos == 0) || !is_ident_char(static_cast<unsigned char>(src[pos - 1]));
        size_t after = pos + from_len;
        bool right_ok = (after == src.size()) || !is_ident_char(static_cast<unsigned char>(src[after]));
        if (left_ok && right_ok) {
            out.append(src, prev, pos - prev);
            out.append(to);
            prev = after;
            pos = src.find(from, after);
        } else {
            out.append(src, prev, pos + 1 - prev);
            prev = pos + 1;
            pos = src.find(from, prev);
        }
    }
    out.append(src, prev, src.size() - prev);
    return out;
}

// Replaces "ident[index]" (with optional whitespace inside brackets).
std::string replace_indexed_ident(const std::string& src,
                                  const char* ident,
                                  const char* out_prefix,
                                  bool only_0_1) {
    const size_t id_len = std::char_traits<char>::length(ident);
    size_t pos = src.find(ident);
    if (pos == std::string::npos) return src;

    std::string out;
    out.reserve(src.size() + 16);
    size_t prev = 0;
    while (pos != std::string::npos) {
        bool left_ok = (pos == 0) || !is_ident_char(static_cast<unsigned char>(src[pos - 1]));
        size_t i = skip_ws(src, pos + id_len);
        if (left_ok && i < src.size() && src[i] == '[') {
            i = skip_ws(src, i + 1);
            size_t d0 = i;
            while (i < src.size() && std::isdigit(static_cast<unsigned char>(src[i]))) ++i;
            std::string num = src.substr(d0, i - d0);
            i = skip_ws(src, i);
            if (!num.empty() && i < src.size() && src[i] == ']' &&
                (!only_0_1 || num == "0" || num == "1")) {
                out.append(src, prev, pos - prev);
                out.append(out_prefix);
                out.append(num);
                prev = i + 1;
                pos = src.find(ident, prev);
                continue;
            }
        }
        out.append(src, prev, pos + 1 - prev);
        prev = pos + 1;
        pos = src.find(ident, prev);
    }
    out.append(src, prev, src.size() - prev);
    return out;
}

// Replaces "ftransform()" (with optional whitespace) with "(ml_MVP * ml_vertex)".
std::string replace_ftransform(const std::string& src) {
    const char* key = "ftransform";
    const size_t klen = 10;
    size_t pos = src.find(key);
    if (pos == std::string::npos) return src;
    std::string out;
    out.reserve(src.size() + 16);
    size_t prev = 0;
    while (pos != std::string::npos) {
        bool left_ok = (pos == 0) || !is_ident_char(static_cast<unsigned char>(src[pos - 1]));
        size_t i = skip_ws(src, pos + klen);
        if (left_ok && i < src.size() && src[i] == '(') {
            i = skip_ws(src, i + 1);
            if (i < src.size() && src[i] == ')') {
                out.append(src, prev, pos - prev);
                out.append("(ml_MVP * ml_vertex)");
                prev = i + 1;
                pos = src.find(key, prev);
                continue;
            }
        }
        out.append(src, prev, pos + 1 - prev);
        prev = pos + 1;
        pos = src.find(key, prev);
    }
    out.append(src, prev, src.size() - prev);
    return out;
}

// Replaces standalone legacy sampler calls like "texture2D(" -> "texture(".
std::string replace_call_name(const std::string& src, const char* from, const char* to) {
    const size_t from_len = std::char_traits<char>::length(from);
    size_t pos = src.find(from);
    if (pos == std::string::npos) return src;
    std::string out;
    out.reserve(src.size());
    size_t prev = 0;
    while (pos != std::string::npos) {
        bool left_ok = (pos == 0) || !is_ident_char(static_cast<unsigned char>(src[pos - 1]));
        size_t i = skip_ws(src, pos + from_len);
        if (left_ok && i < src.size() && src[i] == '(') {
            out.append(src, prev, pos - prev);
            out.append(to);
            out.push_back('(');
            prev = i + 1;
            pos = src.find(from, prev);
            continue;
        }
        out.append(src, prev, pos + 1 - prev);
        prev = pos + 1;
        pos = src.find(from, prev);
    }
    out.append(src, prev, src.size() - prev);
    return out;
}

bool is_duplicate_iris_attr_decl(const std::string& trimmed) {
    size_t i = 0;
    auto take_word = [&]() -> std::string {
        i = skip_ws(trimmed, i);
        size_t start = i;
        while (i < trimmed.size() && is_ident_char(static_cast<unsigned char>(trimmed[i]))) ++i;
        return trimmed.substr(start, i - start);
    };
    std::string qual = take_word();
    if (qual != "attribute" && qual != "in") return false;
    std::string type = take_word();
    if (type != "vec2" && type != "vec3" && type != "vec4") return false;
    std::string name = take_word();
    if (name != "mc_Entity" && name != "at_tangent" && name != "at_midBlock") return false;
    i = skip_ws(trimmed, i);
    return i < trimmed.size() && trimmed[i] == ';';
}

bool is_sampler_type(const std::string& t) {
    return t == "sampler2D" || t == "sampler3D" || t == "samplerCube" ||
           t == "sampler2DShadow" || t == "samplerBuffer" ||
           t == "isampler2D" || t == "isampler3D" || t == "isamplerCube" ||
           t == "usampler2D" || t == "usampler3D" || t == "usamplerCube";
}

bool is_value_uniform_type(const std::string& t) {
    return t == "float" || t == "int" || t == "uint" || t == "bool" ||
           t == "vec2" || t == "vec3" || t == "vec4" ||
           t == "ivec2" || t == "ivec3" || t == "ivec4" ||
           t == "uvec2" || t == "uvec3" || t == "uvec4" ||
           t == "bvec2" || t == "bvec3" || t == "bvec4" ||
           t == "mat2" || t == "mat3" || t == "mat4" ||
           t == "mat2x2" || t == "mat2x3" || t == "mat2x4" ||
           t == "mat3x2" || t == "mat3x3" || t == "mat3x4" ||
           t == "mat4x2" || t == "mat4x3" || t == "mat4x4";
}

void scan_uniforms(const std::string& src,
                   std::vector<std::string>& out_uniforms,
                   std::vector<std::string>& out_samplers) {
    size_t pos = 0;
    while ((pos = src.find("uniform", pos)) != std::string::npos) {
        bool left_ok = (pos == 0) || !is_ident_char(static_cast<unsigned char>(src[pos - 1]));
        size_t i = pos + 7;
        if (!left_ok || i >= src.size() || !std::isspace(static_cast<unsigned char>(src[i]))) {
            pos = i;
            continue;
        }
        auto take_word = [&]() -> std::string {
            i = skip_ws(src, i);
            size_t s = i;
            while (i < src.size() && is_ident_char(static_cast<unsigned char>(src[i]))) ++i;
            return src.substr(s, i - s);
        };
        std::string type = take_word();
        if (type == "highp" || type == "mediump" || type == "lowp") {
            type = take_word();
        }
        std::string name = take_word();
        if (is_sampler_type(type)) {
            push_unique(out_samplers, name);
        } else if (is_value_uniform_type(type)) {
            push_unique(out_uniforms, name);
        }
        pos = i;
    }
}

int find_max_frag_data_index(const std::string& src) {
    int max_idx = -1;
    const char* key = "gl_FragData";
    const size_t klen = 11;
    size_t pos = 0;
    while ((pos = src.find(key, pos)) != std::string::npos) {
        bool left_ok = (pos == 0) || !is_ident_char(static_cast<unsigned char>(src[pos - 1]));
        size_t i = skip_ws(src, pos + klen);
        if (left_ok && i < src.size() && src[i] == '[') {
            i = skip_ws(src, i + 1);
            size_t d0 = i;
            while (i < src.size() && std::isdigit(static_cast<unsigned char>(src[i]))) ++i;
            if (i > d0) {
                int val = std::atoi(src.substr(d0, i - d0).c_str());
                max_idx = std::max(max_idx, val);
            }
        }
        pos += klen;
    }
    return max_idx;
}

const char* kUniformBlockHeader =
    "layout(std140, binding = 0) uniform MLIrisUniforms {\n"
    "    mat4 gbufferModelView;\n"
    "    mat4 gbufferModelViewInverse;\n"
    "    mat4 gbufferProjection;\n"
    "    mat4 gbufferProjectionInverse;\n"
    "    mat4 gbufferPreviousModelView;\n"
    "    mat4 gbufferPreviousProjection;\n"
    "    mat4 shadowModelView;\n"
    "    mat4 shadowModelViewInverse;\n"
    "    mat4 shadowProjection;\n"
    "    mat4 shadowProjectionInverse;\n"
    "    vec4 sunPosition;\n"
    "    vec4 moonPosition;\n"
    "    vec4 shadowLightPosition;\n"
    "    vec4 upPosition;\n"
    "    vec4 cameraPosition;\n"
    "    vec4 previousCameraPosition;\n"
    "    vec4 skyColor;\n"
    "    vec4 fogColor;\n"
    "    float viewWidth;\n"
    "    float viewHeight;\n"
    "    float aspectRatio;\n"
    "    float near;\n"
    "    float far;\n"
    "    float fogStart;\n"
    "    float fogEnd;\n"
    "    float rainStrength;\n"
    "    float wetness;\n"
    "    float frameTime;\n"
    "    float frameTimeCounter;\n"
    "    int worldTime;\n"
    "    int frameCounter;\n"
    "    float sunPathRotation;\n"
    "    float shadowDistance;\n"
    "    float _ml_pad0;\n"
    "    vec4 rainCamera;\n"
    "    vec4 rainCell;\n"
    "};\n";

std::string build_vertex_compat_header(const std::string& src) {
    std::ostringstream h;
    if (src.find("gl_Vertex") != std::string::npos || src.find("ftransform") != std::string::npos) {
        h << "layout(location = 0) in vec4 ml_vertex;\n";
    }
    if (src.find("gl_Color") != std::string::npos) {
        h << "layout(location = 1) in vec4 ml_color;\n";
    }
    if (src.find("gl_Normal") != std::string::npos) {
        h << "layout(location = 2) in vec3 ml_normal;\n";
    }
    if (src.find("gl_MultiTexCoord0") != std::string::npos) {
        h << "layout(location = 3) in vec4 ml_uv0;\n";
    }
    if (src.find("gl_MultiTexCoord1") != std::string::npos) {
        h << "layout(location = 4) in vec4 ml_uv1;\n";
    }
    if (src.find("mc_Entity") != std::string::npos) {
        h << "layout(location = 5) in vec4 mc_Entity;\n";
    }
    if (src.find("at_tangent") != std::string::npos) {
        h << "layout(location = 6) in vec4 at_tangent;\n";
    }
    if (src.find("at_midBlock") != std::string::npos) {
        h << "layout(location = 7) in vec4 at_midBlock;\n";
    }
    if (src.find("gl_ModelViewProjectionMatrix") != std::string::npos ||
        src.find("gl_ModelViewMatrix") != std::string::npos ||
        src.find("gl_ProjectionMatrix") != std::string::npos ||
        src.find("gl_NormalMatrix") != std::string::npos ||
        src.find("gl_TextureMatrix") != std::string::npos ||
        src.find("ftransform") != std::string::npos) {
        h << "layout(std140, binding = 3) uniform MLIrisDraw {\n"
          << "    mat4 ml_Model;\n"
          << "    mat4 ml_ModelView;\n"
          << "    mat4 ml_Projection;\n"
          << "    mat4 ml_MVP;\n"
          << "    mat4 ml_NormalMatrix;\n"
          << "    mat4 ml_TexMatrix0;\n"
          << "    mat4 ml_TexMatrix1;\n"
          << "};\n";
    }
    return h.str();
}

} // namespace

std::string normalize_glsl_to_320es(const std::string& source, ShaderStage stage) {
    const bool uses_frag_color = (source.find("gl_FragColor") != std::string::npos);
    const bool uses_ubo_ref    = (source.find("gbufferModelView") != std::string::npos ||
                                  source.find("gbufferProjection") != std::string::npos ||
                                  source.find("shadowModelView") != std::string::npos ||
                                  source.find("sunPosition") != std::string::npos ||
                                  source.find("cameraPosition") != std::string::npos ||
                                  source.find("frameTimeCounter") != std::string::npos ||
                                  source.find("rainCamera") != std::string::npos ||
                                  source.find("rainCell") != std::string::npos);
    const int max_frag_data = (stage == ShaderStage::Fragment) ? find_max_frag_data_index(source) : -1;

    auto emit_preamble = [&](std::ostringstream& out) {
        out << "#version 320 es\n";
        if (stage == ShaderStage::Fragment) {
            out << "precision highp float;\n";
            out << "precision highp int;\n";
            if (uses_frag_color && source.find("ml_frag_color") == std::string::npos) {
                out << "layout(location = 0) out vec4 ml_frag_color;\n";
            }
            for (int i = 0; i <= max_frag_data && i < 16; ++i) {
                out << "layout(location = " << i << ") out vec4 ml_frag_data_" << i << ";\n";
            }
        }
        if (uses_ubo_ref) {
            out << kUniformBlockHeader;
        }
        if (stage == ShaderStage::Vertex) {
            out << build_vertex_compat_header(source);
        }
    };

    std::istringstream iss(source);
    std::string line;
    std::ostringstream out;
    bool emitted_version = false;

    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();

        size_t first_non_ws = skip_ws(line, 0);
        std::string trimmed = line.substr(first_non_ws);

        if (trimmed.compare(0, 8, "#version") == 0) {
            if (!emitted_version) {
                emit_preamble(out);
                emitted_version = true;
            }
            continue;
        }

        if (!emitted_version && !trimmed.empty() && trimmed[0] != '#') {
            emit_preamble(out);
            emitted_version = true;
        }

        if (stage == ShaderStage::Vertex && is_duplicate_iris_attr_decl(trimmed)) {
            continue;
        }

        if (stage == ShaderStage::Vertex) {
            line = replace_ident(line, "attribute", "in");
            line = replace_ident(line, "varying", "out");
            line = replace_ftransform(line);
            line = replace_ident(line, "gl_ModelViewProjectionMatrix", "ml_MVP");
            line = replace_ident(line, "gl_ModelViewMatrix", "ml_ModelView");
            line = replace_ident(line, "gl_ProjectionMatrix", "ml_Projection");
            line = replace_ident(line, "gl_NormalMatrix", "mat3(ml_NormalMatrix)");
            line = replace_indexed_ident(line, "gl_TextureMatrix", "ml_TexMatrix", true);
            line = replace_ident(line, "gl_Vertex", "ml_vertex");
            line = replace_ident(line, "gl_Color", "ml_color");
            line = replace_ident(line, "gl_Normal", "ml_normal");
            line = replace_ident(line, "gl_MultiTexCoord0", "ml_uv0");
            line = replace_ident(line, "gl_MultiTexCoord1", "ml_uv1");
        } else if (stage == ShaderStage::Fragment) {
            line = replace_ident(line, "varying", "in");
            line = replace_ident(line, "gl_FragColor", "ml_frag_color");
            line = replace_indexed_ident(line, "gl_FragData", "ml_frag_data_", false);
        }

        line = replace_call_name(line, "texture2D", "texture");
        line = replace_call_name(line, "texture2DLod", "textureLod");
        line = replace_call_name(line, "textureCube", "texture");
        line = replace_call_name(line, "shadow2D", "texture");

        out << line << '\n';
    }

    return out.str();
}

bool translate_iris_shader(const std::string& raw_source,
                           ShaderStage stage,
                           const std::string& filename,
                           GlslPreprocessor& pp,
                           TranslatedShader& out_shader,
                           std::string& error_out) {
    out_shader = TranslatedShader{};
    out_shader.stage = stage;
    error_out.clear();

    std::string preprocessed;
    if (!pp.process(raw_source, filename, preprocessed, error_out)) {
        return false;
    }

    out_shader.glsl_es_source = normalize_glsl_to_320es(preprocessed, stage);
    scan_uniforms(out_shader.glsl_es_source, out_shader.uniforms, out_shader.samplers);

#ifdef METALRTX_HAS_UPSTREAM_SHADERS
    static bool glslang_ready = []() {
        glslang::InitializeProcess();
        return true;
    }();
    (void)glslang_ready;

    EShLanguage lang = EShLangFragment;
    if (stage == ShaderStage::Vertex) lang = EShLangVertex;
    else if (stage == ShaderStage::Compute) lang = EShLangCompute;

    // Pack loose scalar/vector/matrix uniforms into std140 MLPlainUniforms block
    // so glslang (Vulkan/SPIR-V target) compiles real-world Iris shaders cleanly.
    auto packed = pack_loose_uniforms_to_std140(out_shader.glsl_es_source, 1);
    const std::string& glsl_for_spv = packed.modified ? packed.rewritten_glsl : out_shader.glsl_es_source;

    glslang::TShader shader(lang);
    const char* src_ptr = glsl_for_spv.c_str();
    shader.setStrings(&src_ptr, 1);
    shader.setEnvInput(glslang::EShSourceGlsl, lang, glslang::EShClientVulkan, 100);
    shader.setEnvClient(glslang::EShClientVulkan, glslang::EShTargetVulkan_1_1);
    shader.setEnvTarget(glslang::EShTargetSpv, glslang::EShTargetSpv_1_3);

    EShMessages msgs = static_cast<EShMessages>(EShMsgSpvRules | EShMsgVulkanRules);
    if (!shader.parse(GetDefaultResources(), 320, EEsProfile, false, false, msgs)) {
        error_out = filename + ": glslang parse failed: " + shader.getInfoLog();
        return false;
    }

    glslang::TProgram program;
    program.addShader(&shader);
    if (!program.link(msgs)) {
        error_out = filename + ": glslang link failed: " + program.getInfoLog();
        return false;
    }

    std::vector<uint32_t> spirv;
    glslang::GlslangToSpv(*program.getIntermediate(lang), spirv);

    spirv_cross::CompilerMSL msl_compiler(std::move(spirv));
    spirv_cross::CompilerMSL::Options opts;
    opts.platform = spirv_cross::CompilerMSL::Options::iOS;
    opts.set_msl_version(2, 4);
    msl_compiler.set_msl_options(opts);
    // Keep shader within iOS Metal's 16-sampler hardware limit per stage.
    out_shader.metal_msl_source = metal_share_samplers(msl_compiler.compile(), 16);
    out_shader.used_spirv_cross = true;
#endif

    return true;
}

} // namespace metalrtx_iris
