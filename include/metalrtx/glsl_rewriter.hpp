#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace metalrtx_iris {

enum class GlslTokKind : uint8_t {
    Ident = 0,
    Number,
    Punct,
    String,
    Directive,
    Newline,
    Space,
};

struct GlslToken {
    GlslTokKind kind = GlslTokKind::Ident;
    std::string text;
    uint32_t line = 1;
};

/// Full GLSL lexer preserving whitespace, newlines, preprocessor directives,
/// identifiers, numeric literals (hex/float/int/suffix), and multi-char operators.
std::vector<GlslToken> tokenize_glsl(const std::string& source);

/// Reassembles tokens back into GLSL source verbatim.
std::string detokenize_glsl(const std::vector<GlslToken>& tokens);

/// Promotes bare integer literal arguments to float literals in floating-point
/// GLSL built-ins (e.g. `clamp(x, 0, 1)` -> `clamp(x, 0.0, 1.0)`, `pow(a, 2)` ->
/// `pow(a, 2.0)`), preventing strict Vulkan/glslang parse errors on legacy packs.
std::string promote_builtin_int_literals(const std::string& glsl_source);

/// Rewrites legacy GLSL 110/120 array initializer syntax such as
/// `float a[3] = float[3](1, 2, 3);` or `const float a[] = float[](1, 2);`
/// and normalizes `vec`/`mat` integer constructors where strict ES requires floats.
std::string normalize_legacy_array_constructors(const std::string& glsl_source);

/// Rewrites legacy `gl_LightSource[0]` / `gl_FrontMaterial` / `gl_LightModel`
/// fixed-function struct references to safe GLSL 320 ES constant declarations.
std::string inject_fixed_function_stubs(const std::string& glsl_source);

/// Runs all token-level GLSL compatibility passes in safe deterministic order.
std::string rewrite_glsl_tokens(const std::string& glsl_source);

/// Extracts all top-level function names declared in a GLSL translation unit.
std::vector<std::string> list_glsl_functions(const std::string& glsl_source);

} // namespace metalrtx_iris
