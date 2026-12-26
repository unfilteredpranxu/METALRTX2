#include "metalrtx/iris_translate.hpp"
#include <algorithm>
#include <regex>
#include <sstream>

#ifdef METALRTX_HAS_UPSTREAM_SHADERS
#include <glslang/Public/ShaderLang.h>
#include <glslang/Public/ResourceLimits.h>
#include <SPIRV/GlslangToSpv.h>
#include <spirv_msl.hpp>
#endif

namespace metalrtx_iris {

namespace {

std::vector<std::string> extract_matches(const std::string& src, const std::regex& re) {
    std::vector<std::string> out;
    auto begin = std::sregex_iterator(src.begin(), src.end(), re);
    auto end = std::sregex_iterator();
    for (auto it = begin; it != end; ++it) {
        if (it->size() > 1) {
            std::string name = (*it)[1].str();
            if (std::find(out.begin(), out.end(), name) == out.end()) {
                out.push_back(std::move(name));
            }
        }
    }
    return out;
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
    const bool uses_frag_data  = (source.find("gl_FragData") != std::string::npos);
    const bool uses_ubo_ref    = (source.find("gbufferModelView") != std::string::npos ||
                                  source.find("gbufferProjection") != std::string::npos ||
                                  source.find("shadowModelView") != std::string::npos ||
                                  source.find("sunPosition") != std::string::npos ||
                                  source.find("cameraPosition") != std::string::npos ||
                                  source.find("frameTimeCounter") != std::string::npos);

    // Collect highest gl_FragData[N] index when used
    int max_frag_data = -1;
    if (uses_frag_data) {
        std::regex fd_re(R"(gl_FragData\s*\[\s*([0-9]+)\s*\])");
        for (auto it = std::sregex_iterator(source.begin(), source.end(), fd_re);
             it != std::sregex_iterator(); ++it) {
            max_frag_data = std::max(max_frag_data, std::atoi((*it)[1].str().c_str()));
        }
    }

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

        std::string trimmed = line;
        trimmed.erase(trimmed.begin(), std::find_if(trimmed.begin(), trimmed.end(),
                      [](unsigned char ch) { return !std::isspace(ch); }));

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

        // Skip duplicate Iris attribute declarations that our compat header emits with locations.
        if (stage == ShaderStage::Vertex &&
            (std::regex_search(trimmed, std::regex(R"(^(?:attribute|in)\s+vec[234]\s+(?:mc_Entity|at_tangent|at_midBlock)\s*;)")) )) {
            continue;
        }

        if (stage == ShaderStage::Vertex) {
            line = std::regex_replace(line, std::regex(R"(\battribute\s+)"), "in ");
            line = std::regex_replace(line, std::regex(R"(\bvarying\s+)"), "out ");
            line = std::regex_replace(line, std::regex(R"(\bftransform\s*\(\s*\))"), "(ml_MVP * ml_vertex)");
            line = std::regex_replace(line, std::regex(R"(\bgl_ModelViewProjectionMatrix\b)"), "ml_MVP");
            line = std::regex_replace(line, std::regex(R"(\bgl_ModelViewMatrix\b)"), "ml_ModelView");
            line = std::regex_replace(line, std::regex(R"(\bgl_ProjectionMatrix\b)"), "ml_Projection");
            line = std::regex_replace(line, std::regex(R"(\bgl_NormalMatrix\b)"), "mat3(ml_NormalMatrix)");
            line = std::regex_replace(line, std::regex(R"(\bgl_TextureMatrix\s*\[\s*0\s*\])"), "ml_TexMatrix0");
            line = std::regex_replace(line, std::regex(R"(\bgl_TextureMatrix\s*\[\s*1\s*\])"), "ml_TexMatrix1");
            line = std::regex_replace(line, std::regex(R"(\bgl_Vertex\b)"), "ml_vertex");
            line = std::regex_replace(line, std::regex(R"(\bgl_Color\b)"), "ml_color");
            line = std::regex_replace(line, std::regex(R"(\bgl_Normal\b)"), "ml_normal");
            line = std::regex_replace(line, std::regex(R"(\bgl_MultiTexCoord0\b)"), "ml_uv0");
            line = std::regex_replace(line, std::regex(R"(\bgl_MultiTexCoord1\b)"), "ml_uv1");
        } else if (stage == ShaderStage::Fragment) {
            line = std::regex_replace(line, std::regex(R"(\bvarying\s+)"), "in ");
            line = std::regex_replace(line, std::regex(R"(\bgl_FragColor\b)"), "ml_frag_color");
            line = std::regex_replace(line, std::regex(R"(\bgl_FragData\s*\[\s*([0-9]+)\s*\])"), "ml_frag_data_$1");
        }

        line = std::regex_replace(line, std::regex(R"(\btexture2D\s*\()"), "texture(");
        line = std::regex_replace(line, std::regex(R"(\btexture2DLod\s*\()"), "textureLod(");
        line = std::regex_replace(line, std::regex(R"(\btextureCube\s*\()"), "texture(");
        line = std::regex_replace(line, std::regex(R"(\bshadow2D\s*\()"), "texture(");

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

    out_shader.samplers = extract_matches(
        out_shader.glsl_es_source,
        std::regex(R"(\buniform\s+(?:highp|mediump|lowp)?\s*[ui]?sampler(?:2D|3D|Cube|2DShadow|Buffer)\s+([A-Za-z_][A-Za-z0-9_]*))"));
    out_shader.uniforms = extract_matches(
        out_shader.glsl_es_source,
        std::regex(R"(\buniform\s+(?:highp|mediump|lowp)?\s*(?:float|int|uint|bool|[iub]?vec[234]|mat[234](?:x[234])?)\s+([A-Za-z_][A-Za-z0-9_]*))"));

#ifdef METALRTX_HAS_UPSTREAM_SHADERS
    static bool glslang_ready = []() {
        glslang::InitializeProcess();
        return true;
    }();
    (void)glslang_ready;

    EShLanguage lang = EShLangFragment;
    if (stage == ShaderStage::Vertex) lang = EShLangVertex;
    else if (stage == ShaderStage::Compute) lang = EShLangCompute;

    glslang::TShader shader(lang);
    const char* src_ptr = out_shader.glsl_es_source.c_str();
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
    out_shader.metal_msl_source = msl_compiler.compile();
    out_shader.used_spirv_cross = true;
#endif

    return true;
}

} // namespace metalrtx_iris
