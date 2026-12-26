#pragma once
#include "metalrtx/bedrock_frame.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

namespace metalrtx::game {

enum class DrawBucket : uint8_t {
    Ignored = 0,
    OpaqueTerrain,
    CutoutTerrain,
    TranslucentWater,
    Entity,
    SkinnedEntity,
    Banner,
    Sky,
    Weather,
    Hand,
    Glint,
    UI,
};

struct DrawValidationInput {
    uint64_t count = 0;               // indexCount or vertexCount
    uint64_t instance_count = 1;
    bool indexed = false;
    bool has_index_buffer = false;
    uint64_t index_buffer_length = 0;
    uint64_t index_buffer_offset = 0;
    uint32_t index_stride = 2;        // 2 (UInt16) or 4 (UInt32)
    bool has_vertex_buffer0 = true;
    bool has_primary_texture = true;
    bool needs_primary_texture = false;
};

enum class DrawValidationStatus : uint8_t {
    Ok = 0,
    ZeroCount,
    BadInstanceCount,
    MissingIndexBuffer,
    IndexBufferOverflow,
    MissingVertexBuffer,
    MissingPrimaryTexture,
};

struct CapturedDrawMeta {
    DrawBucket bucket = DrawBucket::Ignored;
    uint32_t vertex_or_index_count = 0;
    uint32_t instance_count = 1;
    bool indexed = false;
    bool writes_depth = true;
    bool blended = false;
    int32_t primary_texture_slot = -1;
};

struct FrameDrawStats {
    uint32_t total_draws = 0;
    uint32_t rejected_draws = 0;
    uint32_t dropped_over_cap = 0;
    std::array<uint32_t, 12> per_bucket{};
    bool saw_end_sky = false;
    bool saw_weather = false;
    bool saw_terrain = false;
};

/// Validates draw parameters before issuing or replaying on Metal (prevents
/// validation traps and out-of-bounds buffer crashes matching ready_to_draw).
DrawValidationStatus validate_draw_call(const DrawValidationInput& in);

/// Maps pipeline facts + render state into a deterministic Iris render bucket.
DrawBucket classify_draw_bucket(bool is_terrain,
                                bool is_water,
                                bool is_weather,
                                bool is_sky,
                                bool is_hand,
                                bool is_entity,
                                uint32_t bedrock_flags,
                                bool depth_write,
                                bool blended);

/// Bounded, thread-safe per-frame draw ledger (never retains Metal objects,
/// strictly capped at kMaxCapturedDraws so RAM stays flat across long sessions).
class FrameDrawLedger {
public:
    static constexpr size_t kMaxCapturedDraws = 16384;

    void begin_frame();
    bool record(const CapturedDrawMeta& meta, bool is_end_sky = false);
    FrameDrawStats finish_frame();
    FrameDrawStats last_stats() const;
    std::vector<CapturedDrawMeta> snapshot_draws() const;

private:
    mutable std::mutex mutex_;
    std::vector<CapturedDrawMeta> active_;
    std::vector<CapturedDrawMeta> completed_;
    FrameDrawStats active_stats_{};
    FrameDrawStats completed_stats_{};
};

} // namespace metalrtx::game
