#pragma once
#include "metalrtx/iris_directives.hpp"
#include "metalrtx/shader_options.hpp"
#include <map>
#include <string>
#include <vector>

namespace metalrtx_iris {

/// Stage phase order matching plan_pipeline().
enum class StagePhase {
    Setup,
    Begin,
    Prepare,
    Shadow,
    ShadowCompute,
    GBuffers,
    Deferred,
    Composite,
    Final,
};

struct StageSpec {
    std::string name;
    StagePhase phase = StagePhase::GBuffers;
    bool enabled = true;
    std::string vertex_source;
    std::string fragment_source;
    std::string compute_source;
    std::string tess_control_source;
    std::string tess_eval_source;
    std::vector<int> draw_buffers = { 0 };
};

struct IrisFiles {
    std::string pack_root;
    std::map<std::string, std::string> files; // relative path -> UTF-8 source
    ShaderOptionStore shaders_properties;
    ShaderOptionStore block_properties;
    ShaderOptionStore item_properties;
    ShaderOptionStore entity_properties;

    bool read_file(const std::string& rel_path, std::string& out) const;
    /// Reads a shader file preferring the requested dimension folder
    /// (0 = world0/, 1 = world-1/ Nether, 2 = world1/ End), then root.
    bool read_file_for_dimension(const std::string& rel_path, int dimension, std::string& out) const;
};

struct IrisPipelinePlan {
    std::vector<StageSpec> stages;
    bool shadow_entities = true;
    bool shadow_block_entities = true;
    int max_color_targets = 16; // colortex0..15 supported
    PackDirectives directives;
    std::vector<std::string> samplers = {
        "ml_LinearClamp",
        "ml_LinearWrap",
        "ml_PointClamp",
        "ml_PointWrap",
    };

    const StageSpec* find_stage(const std::string& name) const;
    std::vector<const StageSpec*> stages_in_phase(StagePhase phase) const;
};

const std::vector<std::string>& canonical_iris_stage_names();

/// Classifies an Iris stage name (e.g. "gbuffers_terrain", "composite1", "shadowcomp").
StagePhase classify_stage_phase(const std::string& name);

/// Loads a shader pack's shaders/ directory from disk into IrisFiles.
bool load_iris_pack_directory(const std::string& root_dir, IrisFiles& out_files, std::string& error_out);

/// Loads an Iris `.zip` shader pack using zlib (`zip_reader.cpp`) into IrisFiles.
bool load_iris_pack_zip(const std::string& zip_path, IrisFiles& out_files, std::string& error_out);

/// Builds an IrisPipelinePlan from loaded pack files and properties.
/// Honors program.<name>.enabled, shadowEntities, shadowBlockEntities,
/// active #include/#ifdef DRAWBUFFERS/RENDERTARGETS/const directives,
/// and dimension directory selection (0=Overworld/world0, 1=Nether/world-1, 2=End/world1).
IrisPipelinePlan plan_pipeline(const IrisFiles& files,
                               int dimension = 0,
                               const std::map<std::string, std::string>& option_overrides = {});

} // namespace metalrtx_iris
