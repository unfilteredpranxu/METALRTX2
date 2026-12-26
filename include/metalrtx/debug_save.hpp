#pragma once
#include "metalrtx/iris_pipeline.hpp"
#include <string>

namespace metalrtx_renderer {

/// Atomic file writer for shader translation dumps and pipeline diagnostics.
class DebugSaver {
public:
    explicit DebugSaver(std::string output_dir);

    bool save_text(const std::string& rel_path, const std::string& content, std::string& error_out) const;
    bool save_plan_summary(const metalrtx_iris::IrisPipelinePlan& plan, std::string& error_out) const;

    const std::string& output_dir() const { return output_dir_; }

private:
    std::string output_dir_;
};

} // namespace metalrtx_renderer
