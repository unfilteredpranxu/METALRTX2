#include "metalrtx/iris_pipeline.hpp"
#include "metalrtx/glsl_preprocessor.hpp"
#include "metalrtx/zip_reader.hpp"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace metalrtx_iris {

namespace fs = std::filesystem;

namespace {
bool equals_icase(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

const char* dimension_subdir(int dimension) {
    if (dimension == 1) return "world-1/";
    if (dimension == 2) return "world1/";
    return "world0/";
}

bool find_with_icase(const std::map<std::string, std::string>& files,
                     const std::string& key,
                     std::string& out) {
    auto it = files.find(key);
    if (it != files.end()) {
        out = it->second;
        return true;
    }
    for (const auto& kv : files) {
        if (equals_icase(kv.first, key)) {
            out = kv.second;
            return true;
        }
    }
    return false;
}
} // namespace

bool IrisFiles::read_file_for_dimension(const std::string& rel_path, int dimension, std::string& out) const {
    std::string norm = rel_path;
    while (!norm.empty() && norm.front() == '/') norm.erase(norm.begin());
    if (norm.compare(0, 8, "shaders/") == 0) {
        norm = norm.substr(8);
    }
    // Check explicit path first if caller passed "world-1/..." or "lib/...".
    auto exact = files.find(rel_path);
    if (exact != files.end()) {
        out = exact->second;
        return true;
    }
    const std::string dim_prefix = dimension_subdir(dimension);
    if (find_with_icase(files, dim_prefix + norm, out)) return true;
    if (find_with_icase(files, norm, out)) return true;
    // Fallback to Overworld directory for shared stage lookups.
    if (dimension != 0 && find_with_icase(files, "world0/" + norm, out)) return true;
    return false;
}

bool IrisFiles::read_file(const std::string& rel_path, std::string& out) const {
    return read_file_for_dimension(rel_path, 0, out);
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

IrisPipelinePlan plan_pipeline(const IrisFiles& files,
                               int dimension,
                               const std::map<std::string, std::string>& option_overrides) {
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
            if (files.read_file_for_dimension(numbered + ".fsh", dimension, probe) ||
                files.read_file_for_dimension(numbered + ".csh", dimension, probe) ||
                files.read_file_for_dimension(numbered + ".vsh", dimension, probe)) {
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
        if (files.read_file_for_dimension(name + ".vsh", dimension, spec.vertex_source)) has_any = true;
        if (files.read_file_for_dimension(name + ".fsh", dimension, spec.fragment_source)) has_any = true;
        if (files.read_file_for_dimension(name + ".csh", dimension, spec.compute_source)) has_any = true;
        if (files.read_file_for_dimension(name + ".tcs", dimension, spec.tess_control_source)) has_any = true;
        if (files.read_file_for_dimension(name + ".tes", dimension, spec.tess_eval_source)) has_any = true;

        if (!has_any) continue;

        auto preprocess_for_directives = [&](const std::string& src,
                                             const std::string& fname,
                                             bool is_frag) -> std::string {
            GlslPreprocessor pp;
            pp.define("IS_IRIS", "1");
            pp.define("MC_VERSION", "12104");
            pp.define("MC_GL_VERSION", "320");
            pp.define("MC_GLSL_VERSION", "320");
            pp.define("MC_OS_IOS", "1");
            if (is_frag) pp.define("FSH", "1");
            else pp.define("VSH", "1");
            if (dimension == 1) pp.define("NETHER", "1");
            else if (dimension == 2) pp.define("END", "1");
            else pp.define("OVERWORLD", "1");
            for (const auto& kv : option_overrides) {
                if (kv.first.empty() || kv.first[0] == '#') continue;
                if (kv.second == "false") pp.undef(kv.first);
                else if (kv.second == "true") pp.define(kv.first, "1");
                else pp.define(kv.first, kv.second);
            }
            pp.set_include_resolver([&files, dimension](const std::string& path, std::string& out_src) -> bool {
                return files.read_file_for_dimension(path, dimension, out_src);
            });
            std::string expanded, perr;
            if (pp.process(src, fname, expanded, perr, 16, true) && !expanded.empty()) {
                return expanded;
            }
            return src;
        };

        if (!spec.fragment_source.empty()) {
            std::string prep_frag = preprocess_for_directives(spec.fragment_source, name + ".fsh", true);
            StageDirectives sd = parse_stage_directives(prep_frag);
            if (!sd.has_draw_buffers) {
                sd = parse_stage_directives(spec.fragment_source);
            }
            if (sd.has_draw_buffers && !sd.draw_buffers.empty()) {
                spec.draw_buffers = std::move(sd.draw_buffers);
            }
            parse_pack_const_directives(prep_frag, plan.directives);
        }
        if (!spec.vertex_source.empty()) {
            std::string prep_vert = preprocess_for_directives(spec.vertex_source, name + ".vsh", false);
            parse_pack_const_directives(prep_vert, plan.directives);
        }

        std::string toggle_key = "program." + name + ".enabled";
        std::string dim_toggle_key = std::string("program.") + dimension_subdir(dimension) + name + ".enabled";
        spec.enabled = files.shaders_properties.get_bool(toggle_key, true);
        if (files.shaders_properties.has(dim_toggle_key)) {
            std::string expr = files.shaders_properties.get(dim_toggle_key);
            if (expr == "false" || expr == "0") {
                spec.enabled = false;
            } else if (expr == "MULTICOLORED_BLOCKLIGHT") {
                // Only enable MCBL compute passes when MULTICOLORED_BLOCKLIGHT is actually defined (uncommented).
                std::string settings_txt;
                bool enabled_mcbl = false;
                if (files.read_file("lib/settings.glsl", settings_txt)) {
                    std::istringstream ss(settings_txt);
                    std::string sl;
                    while (std::getline(ss, sl)) {
                        size_t ws = 0;
                        while (ws < sl.size() && std::isspace(static_cast<unsigned char>(sl[ws]))) ++ws;
                        if (sl.compare(ws, 31, "#define MULTICOLORED_BLOCKLIGHT") == 0) {
                            enabled_mcbl = true;
                            break;
                        }
                    }
                }
                spec.enabled = enabled_mcbl;
            }
        }
        plan.stages.push_back(std::move(spec));
    }

    return plan;
}

} // namespace metalrtx_iris
