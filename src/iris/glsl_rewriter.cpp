#include "metalrtx/glsl_rewriter.hpp"
#include <algorithm>
#include <cctype>
#include <set>
#include <sstream>

namespace metalrtx_iris {

namespace {

bool is_id_start(unsigned char c) {
    return std::isalpha(c) || c == '_';
}

bool is_id_char(unsigned char c) {
    return std::isalnum(c) || c == '_';
}

bool is_plain_int_literal(const std::string& s) {
    if (s.empty()) return false;
    size_t i = 0;
    if (s[0] == '0' && s.size() > 1 && (s[1] == 'x' || s[1] == 'X')) return false;
    for (; i < s.size(); ++i) {
        if (!std::isdigit(static_cast<unsigned char>(s[i]))) return false;
    }
    return true;
}

bool is_float_only_builtin(const std::string& name) {
    static const std::set<std::string> kFns = {
        "pow", "exp", "exp2", "log", "log2", "sqrt", "inversesqrt",
        "sin", "cos", "tan", "asin", "acos", "atan",
        "floor", "ceil", "fract", "mod", "step", "smoothstep",
        "mix", "clamp", "min", "max", "sign", "abs",
        "normalize", "length", "distance", "dot", "reflect", "refract",
        "textureLod",
    };
    return kFns.count(name) != 0;
}

bool is_vec_float_arg_builtin(const std::string& name) {
    return name == "vec2" || name == "vec3" || name == "vec4" ||
           name == "mat2" || name == "mat3" || name == "mat4";
}

// Finds the next non-space/non-newline token index starting from `i`.
size_t next_code_tok(const std::vector<GlslToken>& toks, size_t i) {
    while (i < toks.size() &&
           (toks[i].kind == GlslTokKind::Space || toks[i].kind == GlslTokKind::Newline)) {
        ++i;
    }
    return i;
}

bool is_single_float_arg_span(const std::vector<GlslToken>& toks, size_t s, size_t e, size_t& out_idx) {
    size_t count = 0;
    size_t found = 0;
    for (size_t k = s; k < e; ++k) {
        if (toks[k].kind == GlslTokKind::Space || toks[k].kind == GlslTokKind::Newline) continue;
        if (count == 0 && toks[k].kind == GlslTokKind::Punct &&
            (toks[k].text == "-" || toks[k].text == "+")) {
            continue;
        }
        ++count;
        found = k;
    }
    if (count == 1 && toks[found].kind == GlslTokKind::Number && is_plain_int_literal(toks[found].text)) {
        out_idx = found;
        return true;
    }
    return false;
}

bool span_looks_float(const std::vector<GlslToken>& toks, size_t s, size_t e) {
    for (size_t k = s; k < e; ++k) {
        if (toks[k].kind == GlslTokKind::Number &&
            (toks[k].text.find('.') != std::string::npos ||
             toks[k].text.find('e') != std::string::npos ||
             toks[k].text.find('E') != std::string::npos ||
             (!toks[k].text.empty() && (toks[k].text.back() == 'f' || toks[k].text.back() == 'F')))) {
            return true;
        }
        if (toks[k].kind == GlslTokKind::Ident &&
            (toks[k].text == "float" || toks[k].text == "vec2" ||
             toks[k].text == "vec3" || toks[k].text == "vec4")) {
            return true;
        }
    }
    return false;
}

bool span_looks_int_typed(const std::vector<GlslToken>& toks, size_t s, size_t e) {
    for (size_t k = s; k < e; ++k) {
        if (toks[k].kind == GlslTokKind::Ident &&
            (toks[k].text == "int" || toks[k].text == "uint" ||
             toks[k].text == "ivec2" || toks[k].text == "ivec3" || toks[k].text == "ivec4" ||
             toks[k].text == "uvec2" || toks[k].text == "uvec3" || toks[k].text == "uvec4" ||
             toks[k].text == "gl_VertexID" || toks[k].text == "gl_InstanceID" ||
             toks[k].text == "frameCounter" || toks[k].text == "worldTime")) {
            return true;
        }
        if (toks[k].kind == GlslTokKind::Number && !toks[k].text.empty() &&
            (toks[k].text.back() == 'u' || toks[k].text.back() == 'U')) {
            return true;
        }
    }
    return false;
}

const char* kFixedFunctionStub =
    "struct MLLightSourceParams {\n"
    "    vec4 ambient; vec4 diffuse; vec4 specular; vec4 position;\n"
    "    vec4 halfVector; vec3 spotDirection; float spotExponent;\n"
    "    float spotCutoff; float spotCosCutoff; float constantAttenuation;\n"
    "    float linearAttenuation; float quadraticAttenuation;\n"
    "};\n"
    "const MLLightSourceParams ml_LightSource[1] = MLLightSourceParams[1](\n"
    "    MLLightSourceParams(vec4(0.2), vec4(1.0), vec4(1.0), vec4(0.0, 1.0, 0.0, 0.0),\n"
    "                        vec4(0.0, 1.0, 0.0, 0.0), vec3(0.0, -1.0, 0.0), 0.0,\n"
    "                        180.0, -1.0, 1.0, 0.0, 0.0)\n"
    ");\n"
    "struct MLMaterialParams {\n"
    "    vec4 emission; vec4 ambient; vec4 diffuse; vec4 specular; float shininess;\n"
    "};\n"
    "const MLMaterialParams ml_Material = MLMaterialParams(\n"
    "    vec4(0.0), vec4(0.2), vec4(0.8), vec4(0.0), 0.0\n"
    ");\n"
    "struct MLLightModelParams { vec4 ambient; };\n"
    "const MLLightModelParams ml_LightModel = MLLightModelParams(vec4(0.2, 0.2, 0.2, 1.0));\n";

} // namespace

std::vector<GlslToken> tokenize_glsl(const std::string& source) {
    std::vector<GlslToken> tokens;
    tokens.reserve(source.size() / 4 + 8);
    uint32_t line = 1;
    size_t i = 0;
    const size_t n = source.size();

    while (i < n) {
        char c = source[i];
        if (c == '\n') {
            tokens.push_back({ GlslTokKind::Newline, "\n", line++ });
            ++i;
            continue;
        }
        if (c == ' ' || c == '\t' || c == '\r' || c == '\v' || c == '\f') {
            size_t s = i;
            while (i < n && (source[i] == ' ' || source[i] == '\t' || source[i] == '\r' ||
                             source[i] == '\v' || source[i] == '\f')) {
                ++i;
            }
            tokens.push_back({ GlslTokKind::Space, source.substr(s, i - s), line });
            continue;
        }
        if (c == '#') {
            size_t s = i;
            while (i < n && source[i] != '\n') ++i;
            tokens.push_back({ GlslTokKind::Directive, source.substr(s, i - s), line });
            continue;
        }
        if (c == '"') {
            size_t s = i++;
            while (i < n && source[i] != '"') {
                if (source[i] == '\\' && i + 1 < n) ++i;
                if (source[i] == '\n') ++line;
                ++i;
            }
            if (i < n) ++i;
            tokens.push_back({ GlslTokKind::String, source.substr(s, i - s), line });
            continue;
        }
        if (is_id_start(static_cast<unsigned char>(c))) {
            size_t s = i;
            while (i < n && is_id_char(static_cast<unsigned char>(source[i]))) ++i;
            tokens.push_back({ GlslTokKind::Ident, source.substr(s, i - s), line });
            continue;
        }
        if (std::isdigit(static_cast<unsigned char>(c)) ||
            (c == '.' && i + 1 < n && std::isdigit(static_cast<unsigned char>(source[i + 1])))) {
            size_t s = i;
            if (c == '0' && i + 1 < n && (source[i + 1] == 'x' || source[i + 1] == 'X')) {
                i += 2;
                while (i < n && std::isxdigit(static_cast<unsigned char>(source[i]))) ++i;
            } else {
                while (i < n && std::isdigit(static_cast<unsigned char>(source[i]))) ++i;
                if (i < n && source[i] == '.') {
                    ++i;
                    while (i < n && std::isdigit(static_cast<unsigned char>(source[i]))) ++i;
                }
                if (i < n && (source[i] == 'e' || source[i] == 'E')) {
                    ++i;
                    if (i < n && (source[i] == '+' || source[i] == '-')) ++i;
                    while (i < n && std::isdigit(static_cast<unsigned char>(source[i]))) ++i;
                }
            }
            while (i < n && (source[i] == 'f' || source[i] == 'F' ||
                             source[i] == 'u' || source[i] == 'U' ||
                             source[i] == 'l' || source[i] == 'L')) {
                ++i;
            }
            tokens.push_back({ GlslTokKind::Number, source.substr(s, i - s), line });
            continue;
        }
        // Two- or three-character operators
        if (i + 2 < n && (source.compare(i, 3, "<<=") == 0 || source.compare(i, 3, ">>=") == 0)) {
            tokens.push_back({ GlslTokKind::Punct, source.substr(i, 3), line });
            i += 3;
            continue;
        }
        if (i + 1 < n) {
            std::string two = source.substr(i, 2);
            if (two == "==" || two == "!=" || two == "<=" || two == ">=" ||
                two == "&&" || two == "||" || two == "++" || two == "--" ||
                two == "+=" || two == "-=" || two == "*=" || two == "/=" ||
                two == "<<" || two == ">>" || two == "^^") {
                tokens.push_back({ GlslTokKind::Punct, std::move(two), line });
                i += 2;
                continue;
            }
        }
        tokens.push_back({ GlslTokKind::Punct, std::string(1, c), line });
        ++i;
    }
    return tokens;
}

std::string detokenize_glsl(const std::vector<GlslToken>& tokens) {
    std::string out;
    size_t total = 0;
    for (const auto& t : tokens) total += t.text.size();
    out.reserve(total);
    for (const auto& t : tokens) out.append(t.text);
    return out;
}

std::string promote_builtin_int_literals(const std::string& glsl_source) {
    auto toks = tokenize_glsl(glsl_source);
    for (size_t i = 0; i < toks.size(); ++i) {
        if (toks[i].kind != GlslTokKind::Ident) continue;
        const std::string& fn = toks[i].text;
        bool is_fp_fn = is_float_only_builtin(fn);
        bool is_vec_fn = is_vec_float_arg_builtin(fn);
        if (!is_fp_fn && !is_vec_fn) continue;

        size_t lp = next_code_tok(toks, i + 1);
        if (lp >= toks.size() || toks[lp].kind != GlslTokKind::Punct || toks[lp].text != "(") continue;

        // Collect top-level comma-separated argument spans.
        std::vector<std::pair<size_t, size_t>> args;
        size_t arg_start = lp + 1;
        int depth = 1;
        size_t k = lp + 1;
        while (k < toks.size() && depth > 0) {
            if (toks[k].kind == GlslTokKind::Punct) {
                if (toks[k].text == "(") ++depth;
                else if (toks[k].text == ")") {
                    --depth;
                    if (depth == 0) {
                        args.emplace_back(arg_start, k);
                        break;
                    }
                } else if (toks[k].text == "," && depth == 1) {
                    args.emplace_back(arg_start, k);
                    arg_start = k + 1;
                }
            }
            ++k;
        }
        if (depth != 0 || args.empty()) continue;

        // For min/max/clamp/abs/sign, skip promotion if any argument looks integer-typed
        // and none looks float-typed (avoids turning `min(i, 4)` into invalid `min(i, 4.0)`).
        bool any_float = false;
        bool any_int_typed = false;
        for (const auto& sp : args) {
            if (span_looks_float(toks, sp.first, sp.second)) any_float = true;
            if (span_looks_int_typed(toks, sp.first, sp.second)) any_int_typed = true;
        }
        bool polymorphic = (fn == "min" || fn == "max" || fn == "clamp" || fn == "abs" || fn == "sign");
        if (polymorphic && (any_int_typed || !any_float)) continue;

        for (const auto& sp : args) {
            size_t num_idx = 0;
            if (is_single_float_arg_span(toks, sp.first, sp.second, num_idx)) {
                toks[num_idx].text += ".0";
            }
        }
    }
    return detokenize_glsl(toks);
}

std::string normalize_legacy_array_constructors(const std::string& glsl_source) {
    // Handles patterns like "float[](1, 2, 3)" -> "float[](1.0, 2.0, 3.0)" cleanly.
    auto toks = tokenize_glsl(glsl_source);
    for (size_t i = 0; i < toks.size(); ++i) {
        if (toks[i].kind != GlslTokKind::Ident || toks[i].text != "float") continue;
        size_t lb = next_code_tok(toks, i + 1);
        if (lb >= toks.size() || toks[lb].text != "[") continue;
        size_t cur = next_code_tok(toks, lb + 1);
        // Optional array size integer
        if (cur < toks.size() && toks[cur].kind == GlslTokKind::Number) {
            cur = next_code_tok(toks, cur + 1);
        }
        if (cur >= toks.size() || toks[cur].text != "]") continue;
        size_t lp = next_code_tok(toks, cur + 1);
        if (lp >= toks.size() || toks[lp].text != "(") continue;

        int depth = 1;
        size_t arg_start = lp + 1;
        std::vector<std::pair<size_t, size_t>> args;
        size_t k = lp + 1;
        while (k < toks.size() && depth > 0) {
            if (toks[k].kind == GlslTokKind::Punct) {
                if (toks[k].text == "(") ++depth;
                else if (toks[k].text == ")") {
                    --depth;
                    if (depth == 0) {
                        args.emplace_back(arg_start, k);
                        break;
                    }
                } else if (toks[k].text == "," && depth == 1) {
                    args.emplace_back(arg_start, k);
                    arg_start = k + 1;
                }
            }
            ++k;
        }
        if (depth != 0) continue;
        for (const auto& sp : args) {
            size_t num_idx = 0;
            if (is_single_float_arg_span(toks, sp.first, sp.second, num_idx)) {
                toks[num_idx].text += ".0";
            }
        }
    }
    return detokenize_glsl(toks);
}

std::string inject_fixed_function_stubs(const std::string& glsl_source) {
    bool needs = (glsl_source.find("gl_LightSource") != std::string::npos ||
                  glsl_source.find("gl_FrontMaterial") != std::string::npos ||
                  glsl_source.find("gl_BackMaterial") != std::string::npos ||
                  glsl_source.find("gl_LightModel") != std::string::npos);
    if (!needs || glsl_source.find("MLLightSourceParams") != std::string::npos) {
        return glsl_source;
    }

    auto toks = tokenize_glsl(glsl_source);
    for (auto& t : toks) {
        if (t.kind != GlslTokKind::Ident) continue;
        if (t.text == "gl_LightSource") t.text = "ml_LightSource";
        else if (t.text == "gl_FrontMaterial" || t.text == "gl_BackMaterial") t.text = "ml_Material";
        else if (t.text == "gl_LightModel") t.text = "ml_LightModel";
    }
    std::string body = detokenize_glsl(toks);

    size_t insert_at = 0;
    size_t ls = 0;
    while (ls < body.size()) {
        size_t nl = body.find('\n', ls);
        size_t le = (nl == std::string::npos) ? body.size() : (nl + 1);
        size_t ws = ls;
        while (ws < le && (body[ws] == ' ' || body[ws] == '\t' || body[ws] == '\r')) ++ws;
        if (body.compare(ws, 8, "#version") == 0 ||
            body.compare(ws, 9, "precision") == 0 ||
            body.compare(ws, 10, "#extension") == 0 ||
            body.compare(ws, 7, "#pragma") == 0) {
            insert_at = le;
            ls = le;
        } else {
            break;
        }
    }
    body.insert(insert_at, kFixedFunctionStub);
    return body;
}

std::string rewrite_glsl_tokens(const std::string& glsl_source) {
    std::string s = inject_fixed_function_stubs(glsl_source);
    s = normalize_legacy_array_constructors(s);
    s = promote_builtin_int_literals(s);
    return s;
}

std::vector<std::string> list_glsl_functions(const std::string& glsl_source) {
    std::vector<std::string> fns;
    auto toks = tokenize_glsl(glsl_source);
    int brace_depth = 0;
    for (size_t i = 0; i < toks.size(); ++i) {
        if (toks[i].kind == GlslTokKind::Punct) {
            if (toks[i].text == "{") ++brace_depth;
            else if (toks[i].text == "}" && brace_depth > 0) --brace_depth;
            continue;
        }
        if (brace_depth != 0 || toks[i].kind != GlslTokKind::Ident) continue;
        size_t name_i = next_code_tok(toks, i + 1);
        if (name_i >= toks.size() || toks[name_i].kind != GlslTokKind::Ident) continue;
        size_t lp = next_code_tok(toks, name_i + 1);
        if (lp >= toks.size() || toks[lp].text != "(") continue;
        // Skip control keywords & struct/uniform constructors
        if (toks[i].text == "return" || toks[i].text == "if" || toks[i].text == "for" ||
            toks[i].text == "while" || toks[i].text == "layout" || toks[i].text == "const") {
            continue;
        }
        int pdepth = 1;
        size_t cur = lp + 1;
        while (cur < toks.size() && pdepth > 0) {
            if (toks[cur].text == "(") ++pdepth;
            else if (toks[cur].text == ")") --pdepth;
            ++cur;
        }
        if (pdepth == 0) {
            size_t body = next_code_tok(toks, cur);
            if (body < toks.size() && toks[body].text == "{") {
                fns.push_back(toks[name_i].text);
            }
        }
    }
    return fns;
}

} // namespace metalrtx_iris
