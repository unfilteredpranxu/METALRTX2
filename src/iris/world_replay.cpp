#include "metalrtx/world_replay.hpp"
#include <algorithm>

namespace metalrtx_iris {

WorldPassKind classify_world_pass(const WorldDrawRecord& rec) {
    using B = metalrtx::game::DrawBucket;
    switch (rec.bucket) {
        case B::Sky:
            return WorldPassKind::SkyBasic;
        case B::OpaqueTerrain:
            return rec.is_alpha_tested ? WorldPassKind::TerrainCutout : WorldPassKind::TerrainOpaque;
        case B::CutoutTerrain:
            return WorldPassKind::TerrainCutout;
        case B::TranslucentWater:
            return WorldPassKind::WaterTranslucent;
        case B::Weather:
            return WorldPassKind::Weather;
        case B::Hand:
            return WorldPassKind::Hand;
        case B::Glint:
            return WorldPassKind::EntitiesGlint;
        case B::Entity:
        case B::SkinnedEntity:
        case B::Banner:
            return (rec.has_glint || rec.has_glow) ? WorldPassKind::EntitiesGlint : WorldPassKind::Entities;
        case B::UI:
        case B::Ignored:
        default:
            return WorldPassKind::Skip;
    }
}

const char* iris_stage_for_world_pass(WorldPassKind kind) {
    switch (kind) {
        case WorldPassKind::ShadowTerrain:    return "shadow";
        case WorldPassKind::ShadowEntities:   return "shadow_entities";
        case WorldPassKind::SkyBasic:         return "gbuffers_skybasic";
        case WorldPassKind::SkyTextured:      return "gbuffers_skytextured";
        case WorldPassKind::Clouds:           return "gbuffers_clouds";
        case WorldPassKind::TerrainOpaque:    return "gbuffers_terrain";
        case WorldPassKind::TerrainCutout:    return "gbuffers_terrain";
        case WorldPassKind::Entities:         return "gbuffers_entities";
        case WorldPassKind::EntitiesGlint:    return "gbuffers_armor_glint";
        case WorldPassKind::WaterTranslucent: return "gbuffers_water";
        case WorldPassKind::Weather:          return "gbuffers_weather";
        case WorldPassKind::Hand:             return "gbuffers_hand";
        case WorldPassKind::Skip:
        default:                              return "";
    }
}

void WorldDrawQueue::clear() {
    draws_.clear();
    dropped_ = 0;
}

bool WorldDrawQueue::push(const WorldDrawRecord& rec) {
    if (rec.vertex_or_index_count == 0 || rec.instance_count == 0) return false;
    if (draws_.size() >= kMaxWorldDraws) {
        ++dropped_;
        return false;
    }
    WorldDrawRecord copy = rec;
    if (copy.pass == WorldPassKind::Skip) {
        copy.pass = classify_world_pass(copy);
    }
    if (copy.pass == WorldPassKind::Skip) return false;
    draws_.push_back(copy);
    return true;
}

std::vector<WorldPassBatch> WorldDrawQueue::build_batches(const IrisPipelinePlan& plan) const {
    const bool has_shadow_stage = (plan.find_stage("shadow") != nullptr && plan.find_stage("shadow")->enabled);

    auto make_batch = [](WorldPassKind k, const char* stage) {
        WorldPassBatch b;
        b.kind = k;
        b.iris_stage = stage;
        return b;
    };

    WorldPassBatch shadow_terrain = make_batch(WorldPassKind::ShadowTerrain, "shadow");
    WorldPassBatch shadow_entities = make_batch(WorldPassKind::ShadowEntities, "shadow_entities");
    WorldPassBatch sky_basic = make_batch(WorldPassKind::SkyBasic, "gbuffers_skybasic");
    WorldPassBatch sky_tex = make_batch(WorldPassKind::SkyTextured, "gbuffers_skytextured");
    WorldPassBatch clouds = make_batch(WorldPassKind::Clouds, "gbuffers_clouds");
    WorldPassBatch terrain_opaque = make_batch(WorldPassKind::TerrainOpaque, "gbuffers_terrain");
    WorldPassBatch terrain_cutout = make_batch(WorldPassKind::TerrainCutout, "gbuffers_terrain");
    WorldPassBatch entities = make_batch(WorldPassKind::Entities, "gbuffers_entities");
    WorldPassBatch entities_glint = make_batch(WorldPassKind::EntitiesGlint, "gbuffers_armor_glint");
    WorldPassBatch water = make_batch(WorldPassKind::WaterTranslucent, "gbuffers_water");
    WorldPassBatch weather = make_batch(WorldPassKind::Weather, "gbuffers_weather");
    WorldPassBatch hand = make_batch(WorldPassKind::Hand, "gbuffers_hand");

    for (const auto& d : draws_) {
        switch (d.pass) {
            case WorldPassKind::SkyBasic:         sky_basic.draws.push_back(d); break;
            case WorldPassKind::SkyTextured:      sky_tex.draws.push_back(d); break;
            case WorldPassKind::Clouds:           clouds.draws.push_back(d); break;
            case WorldPassKind::TerrainOpaque:
                terrain_opaque.draws.push_back(d);
                if (has_shadow_stage) shadow_terrain.draws.push_back(d);
                break;
            case WorldPassKind::TerrainCutout:
                terrain_cutout.draws.push_back(d);
                if (has_shadow_stage) shadow_terrain.draws.push_back(d);
                break;
            case WorldPassKind::Entities:
                entities.draws.push_back(d);
                if (has_shadow_stage &&
                    ((d.is_block_entity && plan.shadow_block_entities) ||
                     (!d.is_block_entity && plan.shadow_entities))) {
                    shadow_entities.draws.push_back(d);
                }
                break;
            case WorldPassKind::EntitiesGlint:
                entities_glint.draws.push_back(d);
                break;
            case WorldPassKind::WaterTranslucent: water.draws.push_back(d); break;
            case WorldPassKind::Weather:          weather.draws.push_back(d); break;
            case WorldPassKind::Hand:             hand.draws.push_back(d); break;
            case WorldPassKind::ShadowTerrain:    shadow_terrain.draws.push_back(d); break;
            case WorldPassKind::ShadowEntities:   shadow_entities.draws.push_back(d); break;
            case WorldPassKind::Skip:
            default: break;
        }
    }

    std::vector<WorldPassBatch> out;
    auto emit_if_nonempty = [&](WorldPassBatch& b) {
        if (!b.draws.empty()) out.push_back(std::move(b));
    };
    emit_if_nonempty(shadow_terrain);
    emit_if_nonempty(shadow_entities);
    emit_if_nonempty(sky_basic);
    emit_if_nonempty(sky_tex);
    emit_if_nonempty(clouds);
    emit_if_nonempty(terrain_opaque);
    emit_if_nonempty(terrain_cutout);
    emit_if_nonempty(entities);
    emit_if_nonempty(entities_glint);
    emit_if_nonempty(water);
    emit_if_nonempty(weather);
    emit_if_nonempty(hand);
    return out;
}

} // namespace metalrtx_iris
