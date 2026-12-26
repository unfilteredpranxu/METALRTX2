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
        "worldTime", "frameCounter",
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
    if (name != "mc_Entity" && name != "at_tangent" && name != "at_midBlock" && name != "mc_midTexCoord") return false;
    i = skip_ws(trimmed, i);
    return i < trimmed.size() && trimmed[i] == ';';
}

bool is_sampler_type(const std::string& t) {
    return t == "sampler2D" || t == "sampler3D" || t == "samplerCube" ||
           t == "sampler2DShadow" || t == "samplerBuffer" ||
           t == "isampler2D" || t == "isampler3D" || t == "isamplerCube" ||
           t == "usampler2D" || t == "usampler3D" || t == "usamplerCube" ||
           t == "image2D" || t == "image3D" ||
           t == "iimage2D" || t == "iimage3D" ||
           t == "uimage2D" || t == "uimage3D";
}

bool is_image_type(const std::string& t) {
    return t == "image2D" || t == "image3D" ||
           t == "iimage2D" || t == "iimage3D" ||
           t == "uimage2D" || t == "uimage3D";
}

// Renames identifier `texture` -> `ml_texture` when NOT immediately followed by '(',
// because GLSL 120 packs commonly declare `uniform sampler2D texture;`.
std::string rename_texture_var(const std::string& src) {
    const size_t len = 7;
    size_t pos = src.find("texture");
    if (pos == std::string::npos) return src;
    std::string out;
    out.reserve(src.size() + 8);
    size_t prev = 0;
    while (pos != std::string::npos) {
        bool left_ok = (pos == 0) || !is_ident_char(static_cast<unsigned char>(src[pos - 1]));
        size_t after = pos + len;
        bool right_ok = (after == src.size()) || !is_ident_char(static_cast<unsigned char>(src[after]));
        size_t next_nw = skip_ws(src, after);
        bool is_call = (next_nw < src.size() && src[next_nw] == '(');
        if (left_ok && right_ok && !is_call) {
            out.append(src, prev, pos - prev);
            out.append("ml_texture");
            prev = after;
            pos = src.find("texture", after);
        } else {
            out.append(src, prev, pos + 1 - prev);
            prev = pos + 1;
            pos = src.find("texture", prev);
        }
    }
    out.append(src, prev, src.size() - prev);
    return out;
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

// Parses "[memqual...] uniform [prec] <type> <name1>[, <name2> ...];"
bool parse_uniform_decl_list(const std::string& trimmed,
                             std::string& out_type,
                             std::string& out_memqual,
                             std::vector<std::string>& out_names) {
    out_names.clear();
    out_memqual.clear();
    if (trimmed.compare(0, 6, "layout") == 0) return false;
    size_t i = 0;
    auto take_word = [&]() -> std::string {
        i = skip_ws(trimmed, i);
        size_t s = i;
        while (i < trimmed.size() && is_ident_char(static_cast<unsigned char>(trimmed[i]))) ++i;
        return trimmed.substr(s, i - s);
    };
    auto is_mem_qual = [](const std::string& w) {
        return w == "readonly" || w == "writeonly" || w == "coherent" ||
               w == "volatile" || w == "restrict";
    };
    std::string tok = take_word();
    while (is_mem_qual(tok)) {
        out_memqual += tok + " ";
        tok = take_word();
    }
    if (tok != "uniform") return false;
    std::string type = take_word();
    while (is_mem_qual(type) || type == "highp" || type == "mediump" || type == "lowp") {
        if (is_mem_qual(type)) out_memqual += type + " ";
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
    "    vec3 sunPosition; float _ml_pad_sun;\n"
    "    vec3 moonPosition; float _ml_pad_moon;\n"
    "    vec3 shadowLightPosition; float _ml_pad_slight;\n"
    "    vec3 upPosition; float _ml_pad_up;\n"
    "    vec3 cameraPosition; float _ml_pad_cam;\n"
    "    vec3 previousCameraPosition; float _ml_pad_pcam;\n"
    "    vec3 skyColor; float _ml_pad_sky;\n"
    "    vec3 fogColor; float _ml_pad_fog;\n"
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
    "    float _ml_ubo_sunPathRotation;\n"
    "    float _ml_ubo_shadowDistance;\n"
    "    float _ml_pad0;\n"
    "    vec4 rainCamera;\n"
    "    vec4 rainCell;\n"
    "    vec3 cameraPositionFract; float _ml_pad_cpf;\n"
    "    vec3 previousCameraPositionFract; float _ml_pad_pcpf;\n"
    "    ivec3 cameraPositionInt; int _ml_pad_cpi;\n"
    "    ivec3 previousCameraPositionInt; int _ml_pad_pcpi;\n"
    "    vec3 playerLookVector; float _ml_pad_look;\n"
    "    vec3 playerBodyVector; float _ml_pad_body;\n"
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
    if (src.find("mc_midTexCoord") != std::string::npos) {
        h << "layout(location = 8) in vec4 mc_midTexCoord;\n";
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
    pp.define("MC_RENDER_STAGE_NONE", "0");
    pp.define("MC_RENDER_STAGE_SKY", "1");
    pp.define("MC_RENDER_STAGE_SUNSET", "2");
    pp.define("MC_RENDER_STAGE_CUSTOM_SKY", "3");
    pp.define("MC_RENDER_STAGE_SUN", "4");
    pp.define("MC_RENDER_STAGE_MOON", "5");
    pp.define("MC_RENDER_STAGE_STARS", "6");
    pp.define("MC_RENDER_STAGE_VOID", "7");
    pp.define("MC_RENDER_STAGE_TERRAIN_SOLID", "8");
    pp.define("MC_RENDER_STAGE_TERRAIN_CUTOUT_MIPPED", "9");
    pp.define("MC_RENDER_STAGE_TERRAIN_CUTOUT", "10");
    pp.define("MC_RENDER_STAGE_ENTITIES", "11");
    pp.define("MC_RENDER_STAGE_BLOCK_ENTITIES", "12");
    pp.define("MC_RENDER_STAGE_DESTROY", "13");
    pp.define("MC_RENDER_STAGE_OUTLINE", "14");
    pp.define("MC_RENDER_STAGE_DEBUG", "15");
    pp.define("MC_RENDER_STAGE_HAND_SOLID", "16");
    pp.define("MC_RENDER_STAGE_TERRAIN_TRANSLUCENT", "17");
    pp.define("MC_RENDER_STAGE_TRIPWIRE", "18");
    pp.define("MC_RENDER_STAGE_PARTICLES", "19");
    pp.define("MC_RENDER_STAGE_CLOUDS", "20");
    pp.define("MC_RENDER_STAGE_RAIN_SNOW", "21");
    pp.define("MC_RENDER_STAGE_WORLD_BORDER", "22");
    pp.define("MC_RENDER_STAGE_HAND_TRANSLUCENT", "23");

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
            if (lower.find("up") != std::string::npos) {
                oss << "    out.loc" << v.location << " = float3(0.0, 1.0, 0.0);\n";
            } else if (lower.find("sun") != std::string::npos || lower.find("light") != std::string::npos) {
                oss << "    out.loc" << v.location << " = normalize(float3(0.35, 0.85, 0.38));\n";
            } else if (lower.find("east") != std::string::npos) {
                oss << "    out.loc" << v.location << " = float3(1.0, 0.0, 0.0);\n";
            } else {
                oss << "    out.loc" << v.location << " = float3(uv, 1.0);\n";
            }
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
        out << "#extension GL_EXT_shader_non_constant_global_initializers : enable\n";
        if (stage == ShaderStage::Compute) {
            out << "precision highp float;\n";
            out << "precision highp int;\n";
            out << "precision highp image2D;\n";
            out << "precision highp image3D;\n";
            out << "precision highp sampler2D;\n";
            out << "precision highp sampler3D;\n";
        }
        if (stage == ShaderStage::Fragment) {
            out << "precision highp float;\n";
            out << "precision highp int;\n";
            out << "precision highp sampler2D;\n";
            out << "precision highp sampler2DShadow;\n";
            out << "precision highp sampler3D;\n";
            out << "precision highp samplerCube;\n";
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
    // Always emit #version 320 es at byte 0 before any comments, newlines, or #defines.
    emit_preamble(out);
    // Start sampler/image GLSL bindings at 4 so Vulkan descriptor set 0 never
    // collides with UBO blocks MLIrisUniforms (0), MLPlainUniforms (1), MLIrisDraw (3).
    uint32_t next_sampler_binding = 4;
    uint32_t next_varying_loc = 0;
    if (fixed_varying_locations) {
        for (const auto& kv : *fixed_varying_locations) {
            next_varying_loc = std::max(next_varying_loc, kv.second + 1u);
        }
    }
    const auto& ubo_fields = iris_ubo_field_names();
    std::unordered_set<std::string> seen_samplers;
    std::unordered_set<std::string> seen_loose_uniforms;

    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();

        size_t first_non_ws = skip_ws(line, 0);
        std::string trimmed = line.substr(first_non_ws);

        if (trimmed.compare(0, 8, "#version") == 0) {
            continue;
        }

        if (is_unsupported_desktop_extension(trimmed)) {
            continue;
        }
        // Preserve #extension/#pragma lines verbatim after #version.
        if (!trimmed.empty() && trimmed[0] == '#') {
            out << trimmed << '\n';
            continue;
        }

        if (stage == ShaderStage::Vertex && is_duplicate_iris_attr_decl(trimmed)) {
            continue;
        }

        // Deduplicate loose uniforms already provided by MLIrisUniforms UBO, split
        // comma-separated declarations, and inject explicit layout(binding = N) on samplers/images.
        {
            std::string utype, umemqual;
            std::vector<std::string> unames;
            if (parse_uniform_decl_list(trimmed, utype, umemqual, unames)) {
                bool handled_any = false;
                bool kept_all = true;
                std::ostringstream emitted;
                for (const auto& orig_uname : unames) {
                    const std::string uname = (orig_uname == "texture") ? "ml_texture" : orig_uname;
                    if (uses_ubo_ref && ubo_fields.find(uname) != ubo_fields.end()) {
                        handled_any = true;
                        continue; // already inside MLIrisUniforms
                    }
                    if (is_sampler_type(utype)) {
                        if (!seen_samplers.insert(uname).second) {
                            handled_any = true;
                            continue; // deduplicate repeated sampler across #includes
                        }
                        uint32_t bind = next_sampler_binding++;
                        if (out_bindings) {
                            SamplerBinding sb = classify_iris_sampler(orig_uname, bind);
                            sb.is_shadow_sampler = (utype == "sampler2DShadow");
                            out_bindings->push_back(std::move(sb));
                        }
                        if (is_image_type(utype)) {
                            emitted << "layout(rgba16f, binding = " << bind << ") " << umemqual
                                    << "uniform highp " << utype << " " << uname << ";\n";
                        } else {
                            emitted << "layout(binding = " << bind << ") uniform highp "
                                    << utype << " " << uname << ";\n";
                        }
                        handled_any = true;
                    } else if (unames.size() > 1 || trimmed.find('=') != std::string::npos) {
                        if (seen_loose_uniforms.insert(uname).second) {
                            emitted << "uniform " << utype << " " << uname << ";\n";
                        }
                        handled_any = true;
                    } else {
                        if (!seen_loose_uniforms.insert(uname).second) {
                            handled_any = true;
                            continue;
                        }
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

        line = rename_texture_var(line);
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
        // Strip legacy scalar swizzle (.z/.x/.r) from sampler2DShadow texture() calls
        // AFTER shadow2D -> texture conversion so composite.fsh/gbuffers_*.fsh compile cleanly.
        for (const char* sname : { "shadowtex0", "shadowtex1", "shadowtex" }) {
            size_t sp = 0;
            std::string pat = std::string("texture(") + sname + ",";
            while ((sp = line.find(pat, sp)) != std::string::npos) {
                int depth = 1;
                size_t k = sp + 8;
                while (k < line.size() && depth > 0) {
                    if (line[k] == '(') ++depth;
                    else if (line[k] == ')') --depth;
                    ++k;
                }
                if (depth == 0 && k + 1 < line.size() && line[k] == '.' &&
                    (line[k + 1] == 'z' || line[k + 1] == 'x' || line[k + 1] == 'r') &&
                    (k + 2 >= line.size() || !is_ident_char(static_cast<unsigned char>(line[k + 2])))) {
                    line.erase(k, 2);
                }
                sp = k;
            }
        }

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

    // Compile through desktop GLSL 450 core -> SPIR-V -> iOS Metal 2.4 MSL so
    // standard Iris/OptiFine implicit int->float conversions work cleanly without
    // per-pack string hacks, while keeping out_shader.glsl_es_source as 320 es.
    std::string glsl_for_spv = packed.modified ? packed.rewritten_glsl : out_shader.glsl_es_source;
    if (glsl_for_spv.compare(0, 15, "#version 320 es") == 0) {
        glsl_for_spv.replace(0, 15, "#version 450 core");
    }

    glslang::TShader shader(lang);
    const char* src_ptr = glsl_for_spv.c_str();
    shader.setStrings(&src_ptr, 1);
    shader.setEnvInput(glslang::EShSourceGlsl, lang, glslang::EShClientVulkan, 100);
    shader.setEnvClient(glslang::EShClientVulkan, glslang::EShTargetVulkan_1_1);
    shader.setEnvTarget(glslang::EShTargetSpv, glslang::EShTargetSpv_1_3);

    EShMessages msgs = static_cast<EShMessages>(EShMsgSpvRules | EShMsgVulkanRules);
    if (!shader.parse(GetDefaultResources(), 450, ECoreProfile, false, false, msgs)) {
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

    // Build lookup from GLSL layout(binding = B) -> original SamplerBinding metadata
    std::map<uint32_t, SamplerBinding> by_glsl_binding;
    std::map<std::string, SamplerBinding> by_name;
    for (const auto& sb : out_shader.sampler_bindings) {
        by_glsl_binding[sb.binding] = sb;
        by_name[sb.name] = sb;
        if (sb.name == "texture") by_name["ml_texture"] = sb;
    }

    spirv_cross::CompilerMSL msl_compiler(std::move(spirv));
    spirv_cross::CompilerMSL::Options opts;
    opts.platform = spirv_cross::CompilerMSL::Options::iOS;
    opts.set_msl_version(2, 4);
    msl_compiler.set_msl_options(opts);

    spv::ExecutionModel exec_model = spv::ExecutionModelFragment;
    if (stage == ShaderStage::Vertex) exec_model = spv::ExecutionModelVertex;
    else if (stage == ShaderStage::Compute) exec_model = spv::ExecutionModelGLCompute;

    // Explicitly pin uniform buffers so [[buffer(0)]]=MLIrisUniforms,
    // [[buffer(1)]]=MLPlainUniforms, [[buffer(3)]]=MLIrisDraw deterministically.
    // Use basetype=Struct and count=1 (samplers start at Vulkan binding 4) so
    // UBO rules never collide with SPIRV-Cross automatic texture/sampler slots.
    spirv_cross::ShaderResources spv_res = msl_compiler.get_shader_resources();
    for (const auto& ubo : spv_res.uniform_buffers) {
        uint32_t ds = msl_compiler.get_decoration(ubo.id, spv::DecorationDescriptorSet);
        uint32_t b = msl_compiler.get_decoration(ubo.id, spv::DecorationBinding);
        spirv_cross::MSLResourceBinding rb{};
        rb.stage = exec_model;
        rb.basetype = spirv_cross::SPIRType::Struct;
        rb.desc_set = ds;
        rb.binding = b;
        rb.count = 1;
        rb.msl_buffer = b;
        msl_compiler.add_msl_resource_binding(rb);
    }

    // Explicitly assign strictly unique, collision-free MSL [[texture(N)]] / [[sampler(M)]]
    // slots starting at 0 in ascending GLSL binding order so zero duplicate slots exist.
    struct SpvTexEntry {
        uint32_t id = 0;
        uint32_t ds = 0;
        uint32_t glsl_binding = 0;
        bool is_storage = false;
    };
    std::vector<SpvTexEntry> all_tex;
    auto push_tex_group = [&](const spirv_cross::SmallVector<spirv_cross::Resource>& grp, bool is_storage) {
        for (const auto& res : grp) {
            SpvTexEntry e;
            e.id = static_cast<uint32_t>(res.id);
            e.ds = msl_compiler.get_decoration(res.id, spv::DecorationDescriptorSet);
            e.glsl_binding = msl_compiler.get_decoration(res.id, spv::DecorationBinding);
            e.is_storage = is_storage;
            all_tex.push_back(e);
        }
    };
    push_tex_group(spv_res.sampled_images, false);
    push_tex_group(spv_res.separate_images, false);
    push_tex_group(spv_res.storage_images, true);
    std::sort(all_tex.begin(), all_tex.end(), [](const SpvTexEntry& a, const SpvTexEntry& b) {
        if (a.ds != b.ds) return a.ds < b.ds;
        return a.glsl_binding < b.glsl_binding;
    });
    // Track explicit assignments (we let SPIRV-Cross auto-omit unused variables after compile,
    // while guaranteeing zero duplicate [[texture(N)]] / [[sampler(M)]] slots).
    uint32_t next_msl_tex = 0;
    uint32_t next_msl_smp = 0;
    for (const auto& e : all_tex) {
        spirv_cross::MSLResourceBinding rb{};
        rb.stage = exec_model;
        rb.desc_set = e.ds;
        rb.binding = e.glsl_binding;
        rb.count = 1;
        rb.msl_texture = next_msl_tex++;
        rb.msl_sampler = e.is_storage ? 0u : next_msl_smp++;
        msl_compiler.add_msl_resource_binding(rb);
    }

    // Compile first, then inspect the actual [[texture(N)]] and [[sampler(M)]]
    // slots emitted by SPIRV-Cross so sampler_bindings matches MSL 1-to-1 even
    // after SPIRV-Tools dead-code elimination removes unused samplers.
    std::string raw_msl = msl_compiler.compile();
    std::string final_msl = metal_share_samplers(raw_msl, 16);

    auto parse_msl_attr_slots = [](const std::string& msl, const char* attr_prefix) {
        std::map<std::string, uint32_t> slots;
        const size_t entry = msl.find(" main0(");
        const size_t start_search = (entry != std::string::npos) ? entry : 0;
        const size_t close_paren = (entry != std::string::npos) ? msl.find(")\n{", entry) : std::string::npos;
        const size_t end_search = (close_paren != std::string::npos) ? close_paren : msl.size();
        const std::string needle = attr_prefix;
        size_t pos = start_search;
        while ((pos = msl.find(needle, pos)) != std::string::npos && pos < end_search) {
            size_t d0 = pos + needle.size();
            size_t d1 = msl.find(")]]", d0);
            if (d1 == std::string::npos || d1 > end_search) break;
            uint32_t idx = static_cast<uint32_t>(std::strtoul(msl.substr(d0, d1 - d0).c_str(), nullptr, 10));
            size_t name_end = pos;
            while (name_end > start_search && std::isspace(static_cast<unsigned char>(msl[name_end - 1]))) --name_end;
            size_t name_start = name_end;
            while (name_start > start_search && is_ident_char(static_cast<unsigned char>(msl[name_start - 1]))) --name_start;
            std::string var_name = msl.substr(name_start, name_end - name_start);
            if (!var_name.empty()) slots[var_name] = idx;
            pos = d1 + 3;
        }
        return slots;
    };

    auto msl_tex_slots = parse_msl_attr_slots(final_msl, "[[texture(");
    auto msl_smp_slots = parse_msl_attr_slots(final_msl, "[[sampler(");

    // Map each emitted MSL texture parameter back to its exact SamplerBinding via SPIRV-Cross.
    std::vector<SamplerBinding> matched_bindings;
    std::unordered_set<uint32_t> seen_tex_slots;
    auto collect_res = [&](const spirv_cross::SmallVector<spirv_cross::Resource>& resources) {
        for (const auto& res : resources) {
            std::string rname = msl_compiler.get_name(res.id);
            if (rname.empty()) rname = res.name;
            uint32_t tex_slot = 0xFFFFFFFFu;
            uint32_t smp_slot = 0xFFFFFFFFu;
            auto tit = msl_tex_slots.find(rname);
            if (tit != msl_tex_slots.end()) {
                tex_slot = tit->second;
            } else {
                uint32_t auto_t = msl_compiler.get_automatic_msl_resource_binding(res.id);
                if (auto_t != static_cast<uint32_t>(-1)) {
                    for (const auto& kv : msl_tex_slots) {
                        if (kv.second == auto_t) {
                            tex_slot = auto_t;
                            break;
                        }
                    }
                }
            }
            if (tex_slot == 0xFFFFFFFFu || !seen_tex_slots.insert(tex_slot).second) continue;

            auto sit = msl_smp_slots.find(rname + "Smplr");
            if (sit != msl_smp_slots.end()) {
                smp_slot = sit->second;
            } else {
                uint32_t auto_s = msl_compiler.get_automatic_msl_resource_binding_secondary(res.id);
                if (auto_s != static_cast<uint32_t>(-1) && auto_s < 16u) {
                    smp_slot = auto_s;
                }
            }

            uint32_t glsl_b = msl_compiler.get_decoration(res.id, spv::DecorationBinding);
            SamplerBinding sb;
            auto bit = by_glsl_binding.find(glsl_b);
            if (bit != by_glsl_binding.end()) {
                sb = bit->second;
            } else {
                auto nit = by_name.find(rname);
                if (nit != by_name.end()) {
                    sb = nit->second;
                } else {
                    sb = classify_iris_sampler(rname, tex_slot);
                }
            }
            sb.binding = tex_slot;
            sb.sampler_slot = smp_slot;
            matched_bindings.push_back(std::move(sb));
        }
    };
    collect_res(spv_res.sampled_images);
    collect_res(spv_res.separate_images);
    collect_res(spv_res.storage_images);

    // Fallback safety: if any [[texture(N)]] in final_msl was missed (e.g. unnamed), recover it.
    for (const auto& kv : msl_tex_slots) {
        if (seen_tex_slots.insert(kv.second).second) {
            SamplerBinding sb;
            auto nit = by_name.find(kv.first);
            if (nit != by_name.end()) sb = nit->second;
            else sb = classify_iris_sampler(kv.first, kv.second);
            sb.binding = kv.second;
            auto sit = msl_smp_slots.find(kv.first + "Smplr");
            sb.sampler_slot = (sit != msl_smp_slots.end()) ? sit->second : 0xFFFFFFFFu;
            matched_bindings.push_back(std::move(sb));
        }
    }

    std::sort(matched_bindings.begin(), matched_bindings.end(),
              [](const SamplerBinding& a, const SamplerBinding& b) { return a.binding < b.binding; });
    out_shader.sampler_bindings = std::move(matched_bindings);
    out_shader.metal_msl_source = std::move(final_msl);
    out_shader.used_spirv_cross = true;
#endif

    return true;
}

} // namespace metalrtx_iris
