#pragma once
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace metalrtx_iris {

/// Supports: comment stripping, #version, #define (object & function macros),
/// #undef, #ifdef/#ifndef/#if/#elif/#else/#endif (integer & logical expressions),
/// and #include resolution via caller-supplied callback.
class GlslPreprocessor {
public:
    using IncludeResolver = std::function<bool(const std::string& path, std::string& out_source)>;

    struct Macro {
        std::vector<std::string> params;
        bool is_function = false;
        std::string body;
    };

    void define(const std::string& name, const std::string& value = "1");
    void undef(const std::string& name);
    bool is_defined(const std::string& name) const;
    void set_include_resolver(IncludeResolver resolver);

    /// Preprocess GLSL source text; returns false on fatal error (details in error_out).
    bool process(const std::string& source,
                 const std::string& filename,
                 std::string& out_source,
                 std::string& error_out,
                 int max_include_depth = 16,
                 bool keep_directive_comments = false);

private:
    std::string strip_comments(const std::string& src, bool keep_directive_comments) const;
    std::string expand_macros(const std::string& line, int depth = 0) const;
    bool eval_condition(const std::string& expr) const;
    bool process_internal(const std::string& source,
                          const std::string& filename,
                          std::string& out_source,
                          std::string& error_out,
                          int include_depth,
                          int max_include_depth,
                          bool keep_directive_comments);

    std::map<std::string, Macro> macros_;
    IncludeResolver include_resolver_;
};

} // namespace metalrtx_iris
