#include "metalrtx/debug_save.hpp"
#include <filesystem>
#include <fstream>
#include <sstream>

namespace metalrtx_renderer {

namespace fs = std::filesystem;

DebugSaver::DebugSaver(std::string output_dir) : output_dir_(std::move(output_dir)) {}

bool DebugSaver::save_text(const std::string& rel_path,
                           const std::string& content,
                           std::string& error_out) const {
    error_out.clear();
    std::error_code ec;
    fs::path dest = fs::path(output_dir_) / rel_path;
    fs::create_directories(dest.parent_path(), ec);
    if (ec) {
        error_out = "Failed creating directory: " + ec.message();
        return false;
    }
    fs::path tmp = dest;
    tmp += ".tmp";
    {
        std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
        if (!ofs) {
            error_out = "Failed opening temp file: " + tmp.string();
            return false;
        }
        ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
        if (!ofs.good()) {
            error_out = "Failed writing temp file: " + tmp.string();
            return false;
        }
    }
    fs::rename(tmp, dest, ec);
    if (ec) {
        error_out = "Failed atomic rename: " + ec.message();
        fs::remove(tmp, ec);
        return false;
    }
    return true;
}

bool DebugSaver::save_plan_summary(const metalrtx_iris::IrisPipelinePlan& plan,
                                   std::string& error_out) const {
    std::ostringstream oss;
    oss << "# MetalRTX Iris Pipeline Plan\n";
    oss << "shadowEntities=" << (plan.shadow_entities ? "true" : "false") << "\n";
    oss << "shadowBlockEntities=" << (plan.shadow_block_entities ? "true" : "false") << "\n";
    oss << "stageCount=" << plan.stages.size() << "\n";
    for (const auto& s : plan.stages) {
        oss << "stage=" << s.name
            << " enabled=" << (s.enabled ? "true" : "false")
            << " vsh=" << s.vertex_source.size()
            << " fsh=" << s.fragment_source.size()
            << " csh=" << s.compute_source.size() << "\n";
    }
    return save_text("pipeline_plan.txt", oss.str(), error_out);
}

} // namespace metalrtx_renderer
