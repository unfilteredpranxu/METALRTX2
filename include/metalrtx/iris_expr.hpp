#pragma once
#include "metalrtx/shader_options.hpp"
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace metalrtx_iris {

struct CustomUniformDecl {
    std::string name;
    std::string type; // "float", "int", "bool"
    std::string expr;
    bool is_variable = false; // variable.* vs uniform.*
};

/// Evaluates a single Iris/OptiFine shader-pack arithmetic/logic expression safely
/// (no exceptions, max recursion depth 32, NaN/Inf/div-zero guarded to 0.0).
float evaluate_iris_expr(const std::string& expr,
                         const std::map<std::string, float>& env,
                         std::map<std::string, float>* smooth_state = nullptr,
                         const std::string& smooth_key = "",
                         float dt_seconds = 1.0f / 60.0f);

/// Parses and evaluates custom `uniform.<type>.<name>` and `variable.<type>.<name>`
/// declarations from shaders.properties every frame, maintaining smooth() state.
class IrisExpressionStore {
public:
    void clear();
    void load_from_properties(const ShaderOptionStore& props);
    void evaluate_all(std::map<std::string, float>& in_out_values, float dt_seconds);

    size_t count() const { return decls_.size(); }
    const std::vector<CustomUniformDecl>& declarations() const { return decls_; }

private:
    std::vector<CustomUniformDecl> decls_;
    std::map<std::string, float> smooth_state_;
};

} // namespace metalrtx_iris
