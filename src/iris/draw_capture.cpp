#include "metalrtx/draw_capture.hpp"
#include <limits>

namespace metalrtx::game {

DrawValidationStatus validate_draw_call(const DrawValidationInput& in) {
    if (in.count == 0) {
        return DrawValidationStatus::ZeroCount;
    }
    if (in.instance_count == 0 || in.instance_count > 1000000u) {
        return DrawValidationStatus::BadInstanceCount;
    }
    if (!in.has_vertex_buffer0) {
        return DrawValidationStatus::MissingVertexBuffer;
    }
    if (in.needs_primary_texture && !in.has_primary_texture) {
        return DrawValidationStatus::MissingPrimaryTexture;
    }
    if (in.indexed) {
        if (!in.has_index_buffer) {
            return DrawValidationStatus::MissingIndexBuffer;
        }
        uint32_t stride = (in.index_stride == 4) ? 4u : 2u;
        if (in.count > (std::numeric_limits<uint64_t>::max() / stride)) {
            return DrawValidationStatus::IndexBufferOverflow;
        }
        uint64_t bytes_needed = in.count * stride;
        if (in.index_buffer_offset > in.index_buffer_length ||
            bytes_needed > (in.index_buffer_length - in.index_buffer_offset)) {
            return DrawValidationStatus::IndexBufferOverflow;
        }
    }
    return DrawValidationStatus::Ok;
}

DrawBucket classify_draw_bucket(bool is_terrain,
                                bool is_water,
                                bool is_weather,
                                bool is_sky,
                                bool is_hand,
                                bool is_entity,
                                uint32_t bedrock_flags,
                                bool depth_write,
                                bool blended) {
    using namespace metalrtx_iris;

    if (bedrock_flags & BedrockFlagUiOrGlyph) return DrawBucket::UI;
    if (bedrock_flags & BedrockFlagGlint) return DrawBucket::Glint;
    if (is_hand) return DrawBucket::Hand;
    if (is_weather || (bedrock_flags & BedrockFlagWeather)) return DrawBucket::Weather;
    if (is_sky || (bedrock_flags & (BedrockFlagSky | BedrockFlagCloud))) return DrawBucket::Sky;
    if (bedrock_flags & BedrockFlagBanner) return DrawBucket::Banner;
    if (bedrock_flags & BedrockFlagSkinned) return DrawBucket::SkinnedEntity;
    if (is_entity || (bedrock_flags & BedrockFlagEntity)) return DrawBucket::Entity;
    if (is_water) return DrawBucket::TranslucentWater;
    if (is_terrain || (bedrock_flags & (BedrockFlagTerrainLike | BedrockFlagSingleBlock))) {
        if (blended && !depth_write) return DrawBucket::TranslucentWater;
        return blended ? DrawBucket::CutoutTerrain : DrawBucket::OpaqueTerrain;
    }
    return DrawBucket::Ignored;
}

void FrameDrawLedger::begin_frame() {
    std::lock_guard<std::mutex> lock(mutex_);
    active_.clear();
    active_stats_ = FrameDrawStats{};
}

bool FrameDrawLedger::record(const CapturedDrawMeta& meta, bool is_end_sky) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (meta.vertex_or_index_count == 0 || meta.instance_count == 0) {
        ++active_stats_.rejected_draws;
        return false;
    }
    ++active_stats_.total_draws;
    size_t idx = static_cast<size_t>(meta.bucket);
    if (idx < active_stats_.per_bucket.size()) {
        ++active_stats_.per_bucket[idx];
    }
    if (is_end_sky) active_stats_.saw_end_sky = true;
    if (meta.bucket == DrawBucket::Weather) active_stats_.saw_weather = true;
    if (meta.bucket == DrawBucket::OpaqueTerrain ||
        meta.bucket == DrawBucket::CutoutTerrain ||
        meta.bucket == DrawBucket::TranslucentWater) {
        active_stats_.saw_terrain = true;
    }

    if (active_.size() >= kMaxCapturedDraws) {
        ++active_stats_.dropped_over_cap;
        return false;
    }
    active_.push_back(meta);
    return true;
}

FrameDrawStats FrameDrawLedger::finish_frame() {
    std::lock_guard<std::mutex> lock(mutex_);
    completed_.swap(active_);
    active_.clear();
    completed_stats_ = active_stats_;
    active_stats_ = FrameDrawStats{};
    return completed_stats_;
}

FrameDrawStats FrameDrawLedger::last_stats() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return completed_stats_;
}

std::vector<CapturedDrawMeta> FrameDrawLedger::snapshot_draws() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return completed_;
}

} // namespace metalrtx::game
