#pragma once
#include "metalrtx/draw_capture.hpp"
#include "metalrtx/iris_pipeline.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace metalrtx_iris {

enum class WorldPassKind : uint8_t {
    ShadowTerrain = 0,
    ShadowEntities,
    SkyBasic,
    SkyTextured,
    Clouds,
    TerrainOpaque,
    TerrainCutout,
    Entities,
    EntitiesGlint,
    WaterTranslucent,
    Weather,
    Hand,
    Skip,
};

struct WorldDrawRecord {
    metalrtx::game::DrawBucket bucket = metalrtx::game::DrawBucket::Ignored;
    WorldPassKind pass = WorldPassKind::Skip;
    uint32_t vertex_or_index_count = 0;
    uint32_t instance_count = 1;
    int32_t primary_texture_slot = -1;
    bool indexed = true;
    bool has_glint = false;
    bool has_glow = false;
    bool is_block_entity = false;
    bool is_alpha_tested = false;
};

struct WorldPassBatch {
    WorldPassKind kind = WorldPassKind::TerrainOpaque;
    std::string iris_stage;
    std::vector<WorldDrawRecord> draws;
};

/// Maps a captured Bedrock draw bucket + glint/glow flags to its Iris world pass stage.
WorldPassKind classify_world_pass(const WorldDrawRecord& rec);

/// Returns the canonical Iris shader stage name corresponding to a WorldPassKind.
const char* iris_stage_for_world_pass(WorldPassKind kind);

/// Bounded, GPU-object-free world-draw queue that partitions captured frame draws into
/// Iris shadow and gbuffers_* passes (honoring shadowEntities / shadowBlockEntities).
class WorldDrawQueue {
public:
    static constexpr size_t kMaxWorldDraws = 16384;

    void clear();
    bool push(const WorldDrawRecord& rec);

    size_t size() const { return draws_.size(); }
    size_t dropped_over_cap() const { return dropped_; }

    /// Produces ordered shadow + gbuffers_* replay batches matching the active pipeline plan.
    std::vector<WorldPassBatch> build_batches(const IrisPipelinePlan& plan) const;

private:
    std::vector<WorldDrawRecord> draws_;
    size_t dropped_ = 0;
};

} // namespace metalrtx_iris
