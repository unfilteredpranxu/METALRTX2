#include "metalrtx/iris_translate.hpp"
#include "metalrtx/glsl_rewriter.hpp"
#include "metalrtx/metal_translator.hpp"
#include "metalrtx/spirv_rewriter.hpp"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <sstream>
#include <unordered_set>

#ifdef METALRTX_HAS_UPSTREAM_SHADERS
#include <glslang/Public/ShaderLang.h>
#include <glslang/Public/ResourceLimits.h>
#include <SPIRV/GlslangToSpv.h>
#include <spirv_msl.hpp>
#ifdef METALRTX_HAS_SPIRV_OPT
#include <spirv-tools/optimizer.hpp>
#endif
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

const std::unordered_set<std::string>& iris_ubo_field_names() {
    static const std::unordered_set<std::string> kFields = {
        "gbufferModelView", "gbufferModelViewInverse",
        "gbufferProjection", "gbufferProjectionInverse",
        "gbufferPreviousModelView", "gbufferPreviousProjection",
        "shadowModelView", "shadowModelViewInverse",
        "shadowProjection", "shadowProjectionInverse",
        "sunPosition", "moonPosition", "shadowLightPosition", "upPosition",
        "cameraPosition", "previousCameraPosition",
        "skyColor", "fogColor",
        "viewWidth", "viewHeight", "aspectRatio",
        "near", "far", "fogStart", "fogEnd",
        "rainStrength", "wetness", "frameTime", "frameTimeCounter",
        "worldTime", "frameCounter", "sunPathRotation", "shadowDistance",
        "rainCamera", "rainCell",
        "cameraPositionFract", "previousCameraPositionFract",
        "cameraPositionInt", "previousCameraPositionInt",
        "playerLookVector", "playerBodyVector",
        "sunAngle", "shadowAngle", "eyeAltitude", "alphaTestRef",
        "isEyeInWater", "fogMode", "worldDay", "moonPhase",
        "bedrockLevel", "heightLimit", "logicalHeightLimit", "seaLevel",
        "cloudHeight", "cloudTime", "hasSkylight", "hasCeiling",
    };
    return kFields;
}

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

bool is_unsupported_desktop_extension(const std::string& trimmed) {
    if (trimmed.compare(0, 10, "#extension") != 0) return false;
    return trimmed.find("GL_ARB_") != std::string::npos ||
           trimmed.find("GL_EXT_gpu_shader4") != std::string::npos ||
           trimmed.find("GL_EXT_texture_array") != std::string::npos ||
           trimmed.find("GL_NV_") != std::string::npos ||
           trimmed.find("GL_ATI_") != std::string::npos;
}

// Parses "uniform [prec] <type> <name1>[, <name2> ...];" (handles comma lists & simple initializers).
bool parse_uniform_decl_list(const std::string& trimmed,
                             std::string& out_type,
                             std::vector<std::string>& out_names) {
    out_names.clear();
    if (trimmed.compare(0, 6, "layout") == 0) return false;
    size_t i = 0;
    auto take_word = [&]() -> std::string {
        i = skip_ws(trimmed, i);
        size_t s = i;
        while (i < trimmed.size() && is_ident_char(static_cast<unsigned char>(trimmed[i]))) ++i;
        return trimmed.substr(s, i - s);
    };
    if (take_word() != "uniform") return false;
    std::string type = take_word();
    if (type == "highp" || type == "mediump" || type == "lowp") {
        type = take_word();
    }
    if (!is_sampler_type(type) && !is_value_uniform_type(type)) return false;

    for (;;) {
        std::string name = take_word();
        if (name.empty()) return false;
        i = skip_ws(trimmed, i);
        // Reject arrays here so array declarations remain untouched for the caller.
        if (i < trimmed.size() && trimmed[i] == '[') return false;
        // Skip optional scalar initializer (e.g. "= 0.0") since Vulkan GLSL forbids loose defaults.
        if (i < trimmed.size() && trimmed[i] == '=') {
            while (i < trimmed.size() && trimmed[i] != ',' && trimmed[i] != ';') ++i;
        }
        out_names.push_back(std::move(name));
        i = skip_ws(trimmed, i);
        if (i < trimmed.size() && trimmed[i] == ',') {
            ++i;
            continue;
        }
        if (i < trimmed.size() && trimmed[i] == ';') {
            out_type = std::move(type);
            return !out_names.empty();
        }
        return false;
    }
}

// Parses bare "[qualifiers] in|out|varying [qualifiers] [prec] <type> <name1>[, <name2> ...];"
bool parse_varying_decl_list(const std::string& trimmed,
                             std::string& out_dir,
                             std::string& out_interp,
                             std::string& out_type,
                             std::vector<std::string>& out_names) {
    out_names.clear();
    out_interp.clear();
    if (trimmed.compare(0, 6, "layout") == 0) return false;
    size_t i = 0;
    auto take_word = [&]() -> std::string {
        i = skip_ws(trimmed, i);
        size_t s = i;
        while (i < trimmed.size() && is_ident_char(static_cast<unsigned char>(trimmed[i]))) ++i;
        return trimmed.substr(s, i - s);
    };
    auto is_interp_or_prec = [](const std::string& w) {
        return w == "flat" || w == "smooth" || w == "noperspective" || w == "centroid" ||
               w == "invariant" || w == "highp" || w == "mediump" || w == "lowp";
    };
    std::string tok = take_word();
    while (is_interp_or_prec(tok)) {
        if (tok == "flat") out_interp = "flat ";
        tok = take_word();
    }
    if (tok != "in" && tok != "out" && tok != "varying") return false;
    std::string dir = std::move(tok);
    tok = take_word();
    while (is_interp_or_prec(tok)) {
        if (tok == "flat") out_interp = "flat ";
        tok = take_word();
    }
    if (!is_value_uniform_type(tok)) return false;

    for (;;) {
        std::string name = take_word();
        if (name.empty()) return false;
        i = skip_ws(trimmed, i);
        if (i < trimmed.size() && trimmed[i] == '[') return false;
        out_names.push_back(std::move(name));
        i = skip_ws(trimmed, i);
        if (i < trimmed.size() && trimmed[i] == ',') {
            ++i;
            continue;
        }
        if (i < trimmed.size() && trimmed[i] == ';') {
            out_dir = std::move(dir);
            out_type = std::move(tok);
            return !out_names.empty();
        }
        return false;
    }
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
    "    vec4 cameraPositionFract;\n"
    "    vec4 previousCameraPositionFract;\n"
    "    ivec4 cameraPositionInt;\n"
    "    ivec4 previousCameraPositionInt;\n"
    "    vec4 playerLookVector;\n"
    "    vec4 playerBodyVector;\n"
    "    float sunAngle;\n"
    "    float shadowAngle;\n"
    "    float eyeAltitude;\n"
    "    float alphaTestRef;\n"
    "    int isEyeInWater;\n"
    "    int fogMode;\n"
    "    int worldDay;\n"
    "    int moonPhase;\n"
    "    int bedrockLevel;\n"
    "    int heightLimit;\n"
    "    int logicalHeightLimit;\n"
    "    int seaLevel;\n"
    "    float cloudHeight;\n"
    "    float cloudTime;\n"
    "    int hasSkylight;\n"
    "    int hasCeiling;\n"
    "};\n";

std::string build_vertex_compat_header(const std::string& src) {
    std::ostringstream h;
    if (src.find("gl_Vertex") != std::string::npos || src.find("ftransform") != std::string::npos) {
        h << "layout(location = 0) in vec4 ml_vertex;\n";
    }
    if (src.find("gl_Color") != std::string::npos ||
        src.find("gl_FrontColor") != std::string::npos ||
        src.find("gl_BackColor") != std::string::npos) {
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
    if (src.find("gl_TexCoord") != std::string::npos) {
        h << "vec4 ml_TexCoord0 = vec4(0.0);\n"
          << "vec4 ml_TexCoord1 = vec4(0.0);\n";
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
    if (src.find("gl_Fog") != std::string::npos) {
        h << "struct MLFogParams { int mode; float density; float start; float end; float scale; vec4 color; };\n"
          << "const MLFogParams ml_Fog = MLFogParams(9729, 0.0, 0.0, 256.0, 1.0, vec4(0.75, 0.85, 1.0, 1.0));\n";
    }
    if (src.find("gl_DepthRange") != std::string::npos) {
        h << "struct MLDepthRangeParams { float near; float far; float diff; };\n"
          << "const MLDepthRangeParams ml_DepthRange = MLDepthRangeParams(0.0, 1.0, 1.0);\n";
    }
    return h.str();
}

} // namespace

void configure_iris_preprocessor(GlslPreprocessor& pp, const IrisFiles& files) {
    static const std::map<std::string, std::string> kEmpty;
    configure_iris_preprocessor(pp, files, kEmpty);
}

void configure_iris_preprocessor(GlslPreprocessor& pp,
                                 const IrisFiles& files,
                                 const std::map<std::string, std::string>& option_overrides) {
    pp.define("IS_IRIS", "1");
    pp.define("MC_VERSION", "12104");
    pp.define("MC_GL_VERSION", "320");
    pp.define("MC_GLSL_VERSION", "320");
    pp.define("MC_OS_IOS", "1");
    pp.define("MC_RENDER_QUALITY", "1.0");
    pp.define("MC_SHADOW_QUALITY", "1.0");
    pp.define("MC_HAND_DEPTH", "0.125");
    pp.define("MC_LIGHTMAP_SIZE", "16");

    for (const auto& kv : option_overrides) {
        if (kv.first.empty() || kv.first[0] == '#') continue;
        if (kv.second == "false") {
            pp.undef(kv.first);
        } else if (kv.second == "true") {
            pp.define(kv.first, "1");
        } else {
            pp.define(kv.first, kv.second);
        }
    }

    pp.set_include_resolver([&files](const std::string& path, std::string& out_src) -> bool {
        return files.read_file(path, out_src);
    });
}

SamplerBinding classify_iris_sampler(const std::string& name, uint32_t binding) {
    SamplerBinding sb;
    sb.name = name;
    sb.binding = binding;
    sb.semantic = SamplerSemantic::Unknown;
    sb.index = 0;

    if (name == "gcolor" || name == "tex" || name == "texture" || name == "gtexture") {
        sb.semantic = SamplerSemantic::Colortex;
        sb.index = 0;
    } else if (name == "gdepth") {
        sb.semantic = SamplerSemantic::Colortex;
        sb.index = 1;
    } else if (name == "gnormal") {
        sb.semantic = SamplerSemantic::Colortex;
        sb.index = 2;
    } else if (name == "composite") {
        sb.semantic = SamplerSemantic::Colortex;
        sb.index = 3;
    } else if (name.compare(0, 4, "gaux") == 0 && name.size() == 5 &&
               std::isdigit(static_cast<unsigned char>(name[4]))) {
        sb.semantic = SamplerSemantic::Colortex;
        sb.index = 3 + (name[4] - '0'); // gaux1..4 -> colortex4..7
    } else if (name.compare(0, 8, "colortex") == 0 && name.size() > 8) {
        int idx = std::atoi(name.substr(8).c_str());
        if (idx >= 0 && idx < 16) {
            sb.semantic = SamplerSemantic::Colortex;
            sb.index = idx;
        }
    } else if (name.compare(0, 8, "depthtex") == 0 && name.size() > 8) {
        int idx = std::atoi(name.substr(8).c_str());
        if (idx >= 0 && idx < 3) {
            sb.semantic = SamplerSemantic::Depthtex;
            sb.index = idx;
        }
    } else if (name == "shadow" || name == "shadowtex0") {
        sb.semantic = SamplerSemantic::Shadowtex;
        sb.index = 0;
    } else if (name == "shadowtex1") {
        sb.semantic = SamplerSemantic::Shadowtex;
        sb.index = 1;
    } else if (name == "shadowcolor" || name == "shadowcolor0") {
        sb.semantic = SamplerSemantic::Shadowcolor;
        sb.index = 0;
    } else if (name == "shadowcolor1") {
        sb.semantic = SamplerSemantic::Shadowcolor;
        sb.index = 1;
    } else if (name == "noisetex") {
        sb.semantic = SamplerSemantic::Noisetex;
    } else if (name == "lightmap") {
        sb.semantic = SamplerSemantic::Lightmap;
    } else if (name == "normals") {
        sb.semantic = SamplerSemantic::Normals;
    } else if (name == "specular") {
        sb.semantic = SamplerSemantic::Specular;
    }
    return sb;
}

std::string build_fullscreen_vertex_msl(const std::vector<VaryingInterface>& frag_inputs) {
    std::ostringstream oss;
    oss << "#include <metal_stdlib>\n"
        << "using namespace metal;\n\n"
        << "struct MLFsOut {\n"
        << "    float4 position [[position]];\n";
    for (const auto& v : frag_inputs) {
        std::string msl_type = "float4";
        if (v.type == "float") msl_type = "float";
        else if (v.type == "vec2") msl_type = "float2";
        else if (v.type == "vec3") msl_type = "float3";
        else if (v.type == "vec4") msl_type = "float4";
        else if (v.type == "int") msl_type = "int";
        else if (v.type == "ivec2") msl_type = "int2";
        else if (v.type == "ivec3") msl_type = "int3";
        else if (v.type == "ivec4") msl_type = "int4";
        oss << "    " << msl_type << " loc" << v.location << " [[user(locn" << v.location << ")]];\n";
    }
    oss << "};\n\n"
        << "vertex MLFsOut metalrtx_fs_vert(uint vid [[vertex_id]]) {\n"
        << "    const float2 uv = float2((vid << 1) & 2u, vid & 2u);\n"
        << "    MLFsOut out;\n"
        << "    out.position = float4(uv * 2.0 - 1.0, 0.0, 1.0);\n";
    for (const auto& v : frag_inputs) {
        std::string lower = v.name;
        std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) {
            return static_cast<char>(std::tolower(c));
        });
        if (v.type == "vec2") {
            oss << "    out.loc" << v.location << " = uv;\n";
        } else if (v.type == "vec4") {
            if (lower.find("coord") != std::string::npos || lower.find("uv") != std::string::npos) {
                oss << "    out.loc" << v.location << " = float4(uv, 0.0, 1.0);\n";
            } else {
                oss << "    out.loc" << v.location << " = float4(1.0);\n";
            }
        } else if (v.type == "vec3") {
            oss << "    out.loc" << v.location << " = float3(uv, 0.0);\n";
        } else if (v.type == "float") {
            oss << "    out.loc" << v.location << " = 1.0;\n";
        } else if (v.type == "int") {
            oss << "    out.loc" << v.location << " = 0;\n";
        } else {
            oss << "    out.loc" << v.location << " = " << (v.type[0] == 'i' ? "int4(0)" : "float4(0.0)") << ";\n";
        }
    }
    oss << "    return out;\n}\n";
    return oss.str();
}

std::string normalize_glsl_to_320es(const std::string& source,
                                    ShaderStage stage,
                                    std::vector<SamplerBinding>* out_bindings,
                                    std::vector<VaryingInterface>* out_varyings,
                                    const std::map<std::string, uint32_t>* fixed_varying_locations) {
    if (out_bindings) out_bindings->clear();
    if (out_varyings) out_varyings->clear();

    const bool uses_frag_color = (source.find("gl_FragColor") != std::string::npos);
    bool uses_ubo_ref = false;
    for (const auto& field : iris_ubo_field_names()) {
        if (source.find(field) != std::string::npos) {
            uses_ubo_ref = true;
            break;
        }
    }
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
            if (source.find("gl_Fog") != std::string::npos) {
                out << "struct MLFogParams { int mode; float density; float start; float end; float scale; vec4 color; };\n"
                    << "const MLFogParams ml_Fog = MLFogParams(9729, 0.0, 0.0, 256.0, 1.0, vec4(0.75, 0.85, 1.0, 1.0));\n";
            }
            if (source.find("gl_DepthRange") != std::string::npos) {
                out << "struct MLDepthRangeParams { float near; float far; float diff; };\n"
                    << "const MLDepthRangeParams ml_DepthRange = MLDepthRangeParams(0.0, 1.0, 1.0);\n";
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
    uint32_t next_sampler_binding = 0;
    uint32_t next_varying_loc = 0;
    if (fixed_varying_locations) {
        for (const auto& kv : *fixed_varying_locations) {
            next_varying_loc = std::max(next_varying_loc, kv.second + 1u);
        }
    }
    const auto& ubo_fields = iris_ubo_field_names();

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

        if (is_unsupported_desktop_extension(trimmed)) {
            continue;
        }
        // Ignore raw "flat"/"smooth" only when needed; preserve layout-qualified lines untouched.

        if (!emitted_version && !trimmed.empty() && trimmed[0] != '#') {
            emit_preamble(out);
            emitted_version = true;
        }

        if (stage == ShaderStage::Vertex && is_duplicate_iris_attr_decl(trimmed)) {
            continue;
        }

        // Deduplicate loose uniforms already provided by MLIrisUniforms UBO, split
        // comma-separated declarations, and inject explicit layout(binding = N) on samplers.
        {
            std::string utype;
            std::vector<std::string> unames;
            if (parse_uniform_decl_list(trimmed, utype, unames)) {
                bool handled_any = false;
                bool kept_all = true;
                std::ostringstream emitted;
                for (const auto& uname : unames) {
                    if (uses_ubo_ref && ubo_fields.find(uname) != ubo_fields.end()) {
                        handled_any = true;
                        continue; // already inside MLIrisUniforms
                    }
                    if (is_sampler_type(utype)) {
                        uint32_t bind = next_sampler_binding++;
                        if (out_bindings) {
                            SamplerBinding sb = classify_iris_sampler(uname, bind);
                            sb.is_shadow_sampler = (utype == "sampler2DShadow");
                            out_bindings->push_back(std::move(sb));
                        }
                        emitted << "layout(binding = " << bind << ") uniform highp " << utype << " " << uname << ";\n";
                        handled_any = true;
                    } else if (unames.size() > 1 || trimmed.find('=') != std::string::npos) {
                        emitted << "uniform " << utype << " " << uname << ";\n";
                        handled_any = true;
                    } else {
                        kept_all = false;
                    }
                }
                if (handled_any && kept_all) {
                    out << emitted.str();
                    continue;
                }
            }
        }

        // Assign explicit layout(location = N) on bare varying / in / out declarations
        // (supports comma-separated lists and preserves flat interpolation).
        {
            std::string vdir, vinterp, vtype;
            std::vector<std::string> vnames;
            if (parse_varying_decl_list(trimmed, vdir, vinterp, vtype, vnames)) {
                std::string mapped_dir = vdir;
                if (vdir == "varying") {
                    mapped_dir = (stage == ShaderStage::Vertex) ? "out" : "in";
                }
                bool track_var = (stage == ShaderStage::Fragment && mapped_dir == "in") ||
                                 (stage == ShaderStage::Vertex && mapped_dir == "out");
                if (track_var && stage != ShaderStage::Compute) {
                    for (const auto& vname : vnames) {
                        uint32_t loc = 0;
                        if (fixed_varying_locations) {
                            auto fit = fixed_varying_locations->find(vname);
                            loc = (fit != fixed_varying_locations->end()) ? fit->second : next_varying_loc++;
                        } else {
                            loc = next_varying_loc++;
                        }
                        if (out_varyings) {
                            out_varyings->push_back(VaryingInterface{ vtype, vname, loc });
                        }
                        out << "layout(location = " << loc << ") " << vinterp << mapped_dir << " " << vtype << " " << vname << ";\n";
                    }
                    continue;
                }
            }
        }

        if (stage == ShaderStage::Vertex) {
            line = replace_ident(line, "attribute", "in");
            line = replace_ident(line, "varying", "out");
            line = replace_ftransform(line);
            line = replace_ident(line, "gl_ModelViewProjectionMatrixInverseTranspose", "transpose(inverse(ml_MVP))");
            line = replace_ident(line, "gl_ModelViewMatrixInverseTranspose", "transpose(inverse(ml_ModelView))");
            line = replace_ident(line, "gl_ProjectionMatrixInverseTranspose", "transpose(inverse(ml_Projection))");
            line = replace_ident(line, "gl_ModelViewProjectionMatrixInverse", "inverse(ml_MVP)");
            line = replace_ident(line, "gl_ModelViewMatrixInverse", "inverse(ml_ModelView)");
            line = replace_ident(line, "gl_ProjectionMatrixInverse", "inverse(ml_Projection)");
            line = replace_ident(line, "gl_ModelViewProjectionMatrixTranspose", "transpose(ml_MVP)");
            line = replace_ident(line, "gl_ModelViewMatrixTranspose", "transpose(ml_ModelView)");
            line = replace_ident(line, "gl_ProjectionMatrixTranspose", "transpose(ml_Projection)");
            line = replace_ident(line, "gl_ModelViewProjectionMatrix", "ml_MVP");
            line = replace_ident(line, "gl_ModelViewMatrix", "ml_ModelView");
            line = replace_ident(line, "gl_ProjectionMatrix", "ml_Projection");
            line = replace_ident(line, "gl_NormalMatrix", "mat3(ml_NormalMatrix)");
            line = replace_ident(line, "gl_NormalScale", "1.0");
            line = replace_indexed_ident(line, "gl_TextureMatrix", "ml_TexMatrix", true);
            line = replace_ident(line, "gl_Vertex", "ml_vertex");
            line = replace_ident(line, "gl_Color", "ml_color");
            line = replace_ident(line, "gl_Normal", "ml_normal");
            line = replace_ident(line, "gl_MultiTexCoord0", "ml_uv0");
            line = replace_ident(line, "gl_MultiTexCoord1", "ml_uv1");
            line = replace_ident(line, "gl_MultiTexCoord2", "vec4(0.0)");
            line = replace_ident(line, "gl_MultiTexCoord3", "vec4(0.0)");
            line = replace_ident(line, "gl_MultiTexCoord4", "vec4(0.0)");
            line = replace_ident(line, "gl_MultiTexCoord5", "vec4(0.0)");
            line = replace_ident(line, "gl_MultiTexCoord6", "vec4(0.0)");
            line = replace_ident(line, "gl_MultiTexCoord7", "vec4(0.0)");
            line = replace_indexed_ident(line, "gl_TexCoord", "ml_TexCoord", true);
            line = replace_ident(line, "gl_FrontColor", "ml_color");
            line = replace_ident(line, "gl_BackColor", "ml_color");
            line = replace_ident(line, "gl_SecondaryColor", "vec4(0.0)");
            line = replace_ident(line, "gl_BackSecondaryColor", "vec4(0.0)");
            line = replace_ident(line, "gl_FogFragCoord", "0.0");
            line = replace_ident(line, "gl_Fog", "ml_Fog");
            line = replace_ident(line, "gl_DepthRange", "ml_DepthRange");
        } else if (stage == ShaderStage::Fragment) {
            line = replace_ident(line, "varying", "in");
            line = replace_ident(line, "gl_FragColor", "ml_frag_color");
            line = replace_indexed_ident(line, "gl_FragData", "ml_frag_data_", false);
            line = replace_ident(line, "gl_Fog", "ml_Fog");
            line = replace_ident(line, "gl_DepthRange", "ml_DepthRange");
            line = replace_ident(line, "gl_FogFragCoord", "0.0");
            line = replace_ident(line, "gl_SecondaryColor", "vec4(0.0)");
            line = replace_ident(line, "gl_BackSecondaryColor", "vec4(0.0)");
        }

        line = replace_call_name(line, "texture2DGradARB", "textureGrad");
        line = replace_call_name(line, "texture2DGrad", "textureGrad");
        line = replace_call_name(line, "texture2DProjLod", "textureProjLod");
        line = replace_call_name(line, "texture2DLodEXT", "textureLod");
        line = replace_call_name(line, "texture2DLod", "textureLod");
        line = replace_call_name(line, "texture2DProj", "textureProj");
        line = replace_call_name(line, "textureCubeLodEXT", "textureLod");
        line = replace_call_name(line, "textureCubeLod", "textureLod");
        line = replace_call_name(line, "shadow2DGradARB", "textureGrad");
        line = replace_call_name(line, "shadow2DProjLod", "textureProjLod");
        line = replace_call_name(line, "shadow2DProj", "textureProj");
        line = replace_call_name(line, "shadow2DLod", "textureLod");
        line = replace_call_name(line, "texture2D", "texture");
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
                           std::string& error_out,
                           const std::map<std::string, uint32_t>* fixed_varying_locations) {
    out_shader = TranslatedShader{};
    out_shader.stage = stage;
    error_out.clear();

    std::string preprocessed;
    if (!pp.process(raw_source, filename, preprocessed, error_out)) {
        return false;
    }

    out_shader.glsl_es_source = rewrite_glsl_tokens(
        normalize_glsl_to_320es(
            preprocessed, stage, &out_shader.sampler_bindings, &out_shader.varyings, fixed_varying_locations));
    scan_uniforms(out_shader.glsl_es_source, out_shader.uniforms, out_shader.samplers);

    // Pack loose scalar/vector/matrix uniforms into std140 MLPlainUniforms block
    // so both Metal buffer binding and glslang/SPIR-V share the exact same layout.
    auto packed = pack_loose_uniforms_to_std140(out_shader.glsl_es_source, 1);
    out_shader.has_plain_uniforms = packed.modified;
    out_shader.plain_uniform_fields = packed.fields;
    out_shader.plain_uniform_size = packed.total_size;

    if (stage == ShaderStage::Fragment) {
        out_shader.fullscreen_vert_msl = build_fullscreen_vertex_msl(out_shader.varyings);
    }

#ifdef METALRTX_HAS_UPSTREAM_SHADERS
    static bool glslang_ready = []() {
        glslang::InitializeProcess();
        return true;
    }();
    (void)glslang_ready;

    EShLanguage lang = EShLangFragment;
    if (stage == ShaderStage::Vertex) lang = EShLangVertex;
    else if (stage == ShaderStage::Compute) lang = EShLangCompute;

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

#ifdef METALRTX_HAS_SPIRV_OPT
    // Run real Khronos SPIRV-Tools performance optimization passes to reduce
    // register pressure and dead code on iOS Metal GPUs.
    {
        spvtools::Optimizer spv_opt(SPV_ENV_VULKAN_1_1);
        spv_opt.RegisterPerformancePasses();
        std::vector<uint32_t> optimized;
        if (spv_opt.Run(spirv.data(), spirv.size(), &optimized) && !optimized.empty()) {
            spirv.swap(optimized);
        }
    }
#endif

    // Inspect raw SPIR-V bindings/hazards before compiling to iOS Metal MSL.
    auto spv_report = inspect_spirv_bindings(spirv);
    (void)spv_report;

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
