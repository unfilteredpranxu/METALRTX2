#include "metalrtx/iris_pipeline.hpp"
#include "metalrtx/zip_reader.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace metalrtx_iris {

namespace fs = std::filesystem;

bool IrisFiles::read_file(const std::string& rel_path, std::string& out) const {
    auto it = files.find(rel_path);
    if (it != files.end()) {
        out = it->second;
        return true;
    }
    // Also tolerate leading "shaders/" or missing leading slash.
    std::string norm = rel_path;
    while (!norm.empty() && norm.front() == '/') norm.erase(norm.begin());
    it = files.find(norm);
    if (it != files.end()) {
        out = it->second;
        return true;
    }
    if (norm.compare(0, 8, "shaders/") == 0) {
        norm = norm.substr(8);
        it = files.find(norm);
        if (it != files.end()) {
            out = it->second;
            return true;
        }
    }
    // Modern Iris packs (BSL, Complementary, Photon, SEUS) store stages under world0/ (Overworld).
    it = files.find("world0/" + norm);
    if (it != files.end()) {
        out = it->second;
        return true;
    }
    // Also check case-insensitive match or trailing whitespace inside weird ZIPs.
    return false;
}

const StageSpec* IrisPipelinePlan::find_stage(const std::string& name) const {
    for (const auto& s : stages) {
        if (s.name == name) return &s;
    }
    return nullptr;
}

std::vector<const StageSpec*> IrisPipelinePlan::stages_in_phase(StagePhase phase) const {
    std::vector<const StageSpec*> out;
    for (const auto& s : stages) {
        if (s.phase == phase) out.push_back(&s);
    }
    return out;
}

const std::vector<std::string>& canonical_iris_stage_names() {
    static const std::vector<std::string> kNames = {
        "setup",
        "begin",
        "prepare",
        "shadow",
        "shadow_block",
        "shadow_entities",
        "shadow_lightning",
        "shadow_water",
        "shadowcomp",
        "shadow_compute",
        "gbuffers_basic",
        "gbuffers_line",
        "gbuffers_skybasic",
        "gbuffers_skytextured",
        "gbuffers_clouds",
        "gbuffers_terrain",
        "gbuffers_damagedblock",
        "gbuffers_block",
        "gbuffers_block_translucent",
        "gbuffers_beaconbeam",
        "gbuffers_entities",
        "gbuffers_entities_translucent",
        "gbuffers_armor_glint",
        "gbuffers_spidereyes",
        "gbuffers_hand",
        "gbuffers_hand_water",
        "gbuffers_weather",
        "gbuffers_water",
        "gbuffers_particles",
        "gbuffers_particles_translucent",
        "gbuffers_lightning",
        "deferred",
        "composite",
        "final",
    };
    return kNames;
}

StagePhase classify_stage_phase(const std::string& name) {
    if (name == "setup") return StagePhase::Setup;
    if (name.compare(0, 5, "begin") == 0) return StagePhase::Begin;
    if (name.compare(0, 7, "prepare") == 0) return StagePhase::Prepare;
    if (name.compare(0, 10, "shadowcomp") == 0 || name == "shadow_compute") {
        return StagePhase::ShadowCompute;
    }
    if (name.compare(0, 6, "shadow") == 0) return StagePhase::Shadow;
    if (name.compare(0, 8, "deferred") == 0) return StagePhase::Deferred;
    if (name.compare(0, 9, "composite") == 0) return StagePhase::Composite;
    if (name == "final") return StagePhase::Final;
    return StagePhase::GBuffers;
}

bool load_iris_pack_directory(const std::string& root_dir, IrisFiles& out_files, std::string& error_out) {
    out_files = IrisFiles{};
    out_files.pack_root = root_dir;
    error_out.clear();

    std::error_code ec;
    fs::path root(root_dir);
    fs::path shaders_dir = fs::is_directory(root / "shaders", ec) ? (root / "shaders") : root;
    if (!fs::is_directory(shaders_dir, ec)) {
        error_out = "Shader directory does not exist: " + shaders_dir.string();
        return false;
    }

    for (auto it = fs::recursive_directory_iterator(shaders_dir, ec);
         it != fs::recursive_directory_iterator(); ++it) {
        if (ec) {
            error_out = "Failed traversing pack directory: " + ec.message();
            return false;
        }
        if (!it->is_regular_file(ec)) continue;
        std::string rel = fs::relative(it->path(), shaders_dir, ec).generic_string();
        std::ifstream ifs(it->path(), std::ios::binary);
        if (!ifs) continue;
        std::ostringstream oss;
        oss << ifs.rdbuf();
        out_files.files[rel] = oss.str();
    }

    std::string text;
    if (out_files.read_file("shaders.properties", text)) out_files.shaders_properties.parse(text);
    if (out_files.read_file("block.properties", text)) out_files.block_properties.parse(text);
    if (out_files.read_file("item.properties", text)) out_files.item_properties.parse(text);
    if (out_files.read_file("entity.properties", text)) out_files.entity_properties.parse(text);
    return true;
}

bool load_iris_pack_zip(const std::string& zip_path, IrisFiles& out_files, std::string& error_out) {
    out_files = IrisFiles{};
    out_files.pack_root = zip_path;
    error_out.clear();

    std::map<std::string, std::string> raw;
    if (!metalrtx_pack::read_zip_entries(zip_path, raw, error_out)) {
        return false;
    }

    for (auto& kv : raw) {
        std::string norm = kv.first;
        std::replace(norm.begin(), norm.end(), '\\', '/');
        while (!norm.empty() && norm.front() == '/') norm.erase(norm.begin());
        size_t pos = norm.find("shaders/");
        if (pos != std::string::npos) {
            norm = norm.substr(pos + 8);
        }
        if (!norm.empty()) {
            out_files.files[norm] = std::move(kv.second);
        }
    }

    std::string text;
    if (out_files.read_file("shaders.properties", text)) out_files.shaders_properties.parse(text);
    if (out_files.read_file("block.properties", text)) out_files.block_properties.parse(text);
    if (out_files.read_file("item.properties", text)) out_files.item_properties.parse(text);
    if (out_files.read_file("entity.properties", text)) out_files.entity_properties.parse(text);
    return true;
}

IrisPipelinePlan plan_pipeline(const IrisFiles& files) {
    IrisPipelinePlan plan;
    plan.shadow_entities = files.shaders_properties.get_bool("shadowEntities", true);
    plan.shadow_block_entities = files.shaders_properties.get_bool("shadowBlockEntities", true);

    std::vector<std::string> candidate_names = canonical_iris_stage_names();
    // Discover numbered passes like composite1..15, deferred1..15, prepare1..15, shadowcomp1..15
    // and insert them immediately after their base pass (before 'final')!
    for (const char* prefix : { "begin", "prepare", "shadowcomp", "deferred", "composite" }) {
        for (int i = 1; i <= 15; ++i) {
            std::string numbered = std::string(prefix) + std::to_string(i);
            std::string probe;
            if (files.read_file(numbered + ".fsh", probe) ||
                files.read_file(numbered + ".csh", probe) ||
                files.read_file(numbered + ".vsh", probe)) {
                auto final_it = std::find(candidate_names.begin(), candidate_names.end(), "final");
                if (final_it != candidate_names.end()) {
                    candidate_names.insert(final_it, numbered);
                } else {
                    candidate_names.push_back(numbered);
                }
            }
        }
    }

    // Reorder so every phase runs strictly in Iris order:
    // Setup -> Begin -> Prepare -> Shadow -> ShadowCompute -> GBuffers -> Deferred(base,1..15) -> Composite(base,1..15) -> Final
    auto phase_rank = [](const std::string& name) -> int {
        StagePhase p = classify_stage_phase(name);
        switch (p) {
            case StagePhase::Setup:         return 0;
            case StagePhase::Begin:         return 1;
            case StagePhase::Prepare:       return 2;
            case StagePhase::Shadow:        return 3;
            case StagePhase::ShadowCompute: return 4;
            case StagePhase::GBuffers:      return 5;
            case StagePhase::Deferred:      return 6;
            case StagePhase::Composite:     return 7;
            case StagePhase::Final:         return 8;
        }
        return 5;
    };
    auto suffix_num = [](const std::string& name) -> int {
        size_t i = name.size();
        while (i > 0 && std::isdigit(static_cast<unsigned char>(name[i - 1]))) --i;
        if (i == name.size()) return 0;
        return std::atoi(name.substr(i).c_str());
    };
    std::stable_sort(candidate_names.begin(), candidate_names.end(), [&](const std::string& a, const std::string& b) {
        int ra = phase_rank(a), rb = phase_rank(b);
        if (ra != rb) return ra < rb;
        if (ra == 1 || ra == 2 || ra == 4 || ra == 6 || ra == 7) {
            return suffix_num(a) < suffix_num(b);
        }
        return false;
    });

    for (const auto& name : candidate_names) {
        StageSpec spec;
        spec.name = name;
        spec.phase = classify_stage_phase(name);

        bool has_any = false;
        if (files.read_file(name + ".vsh", spec.vertex_source)) has_any = true;
        if (files.read_file(name + ".fsh", spec.fragment_source)) has_any = true;
        if (files.read_file(name + ".csh", spec.compute_source)) has_any = true;
        if (files.read_file(name + ".tcs", spec.tess_control_source)) has_any = true;
        if (files.read_file(name + ".tes", spec.tess_eval_source)) has_any = true;

        if (!has_any) continue;

        if (!spec.fragment_source.empty()) {
            StageDirectives sd = parse_stage_directives(spec.fragment_source);
            if (sd.has_draw_buffers && !sd.draw_buffers.empty()) {
                spec.draw_buffers = std::move(sd.draw_buffers);
            }
            parse_pack_const_directives(spec.fragment_source, plan.directives);
        }
        if (!spec.vertex_source.empty()) {
            parse_pack_const_directives(spec.vertex_source, plan.directives);
        }

        std::string toggle_key = "program." + name + ".enabled";
        spec.enabled = files.shaders_properties.get_bool(toggle_key, true);
        plan.stages.push_back(std::move(spec));
    }

    return plan;
}

} // namespace metalrtx_iris
