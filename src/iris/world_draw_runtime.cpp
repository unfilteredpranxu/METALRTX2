#include "metalrtx/world_draw_runtime.hpp"
#include "metalrtx/pack_math.hpp"
#include <cmath>
#include <cstring>

namespace metalrtx_iris {

namespace {

void transpose4(const float in[16], float out[16]) {
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            out[c * 4 + r] = in[r * 4 + c];
        }
    }
}

void normalize_plane(FrustumPlane& p) {
    float len = std::sqrt(p.nx * p.nx + p.ny * p.ny + p.nz * p.nz);
    if (len > 1e-6f) {
        p.nx /= len;
        p.ny /= len;
        p.nz /= len;
        p.d  /= len;
    }
}

} // namespace

MLIrisDrawUniforms build_iris_draw_uniforms(const float model[16],
                                            const float view[16],
                                            const float proj[16],
                                            const float* tex_matrix0,
                                            const float* tex_matrix1) {
    MLIrisDrawUniforms u{};
    float m[16], v[16], p[16];
    if (model) std::memcpy(m, model, 64); else metalrtx_windows::mat4_identity(m);
    if (view)  std::memcpy(v, view, 64);  else metalrtx_windows::mat4_identity(v);
    if (proj)  std::memcpy(p, proj, 64);  else metalrtx_windows::mat4_identity(p);

    std::memcpy(u.ml_Model, m, 64);
    metalrtx_windows::mat4_multiply(v, m, u.ml_ModelView);
    std::memcpy(u.ml_Projection, p, 64);
    metalrtx_windows::mat4_multiply(p, u.ml_ModelView, u.ml_MVP);

    float mv_inv[16]{};
    if (metalrtx_windows::mat4_invert(u.ml_ModelView, mv_inv)) {
        transpose4(mv_inv, u.ml_NormalMatrix);
    } else {
        metalrtx_windows::mat4_identity(u.ml_NormalMatrix);
    }

    if (tex_matrix0) std::memcpy(u.ml_TexMatrix0, tex_matrix0, 64);
    else metalrtx_windows::mat4_identity(u.ml_TexMatrix0);

    if (tex_matrix1) std::memcpy(u.ml_TexMatrix1, tex_matrix1, 64);
    else metalrtx_windows::mat4_identity(u.ml_TexMatrix1);

    return u;
}

std::array<FrustumPlane, 6> extract_frustum_planes(const float vp[16]) {
    std::array<FrustumPlane, 6> pl{};
    // Column-major row accessor: row r, col c -> vp[c*4 + r]
    auto row = [vp](int r, int c) { return vp[c * 4 + r]; };

    // Left:   row3 + row0
    pl[0] = { row(3,0)+row(0,0), row(3,1)+row(0,1), row(3,2)+row(0,2), row(3,3)+row(0,3) };
    // Right:  row3 - row0
    pl[1] = { row(3,0)-row(0,0), row(3,1)-row(0,1), row(3,2)-row(0,2), row(3,3)-row(0,3) };
    // Bottom: row3 + row1
    pl[2] = { row(3,0)+row(1,0), row(3,1)+row(1,1), row(3,2)+row(1,2), row(3,3)+row(1,3) };
    // Top:    row3 - row1
    pl[3] = { row(3,0)-row(1,0), row(3,1)-row(1,1), row(3,2)-row(1,2), row(3,3)-row(1,3) };
    // Near (Metal Z >= 0): row2
    pl[4] = { row(2,0),          row(2,1),          row(2,2),          row(2,3) };
    // Far:    row3 - row2
    pl[5] = { row(3,0)-row(2,0), row(3,1)-row(2,1), row(3,2)-row(2,2), row(3,3)-row(2,3) };

    for (auto& p : pl) normalize_plane(p);
    return pl;
}

bool aabb_in_frustum(const std::array<FrustumPlane, 6>& planes,
                     const float min_xyz[3],
                     const float max_xyz[3]) {
    if (!min_xyz || !max_xyz) return true;
    for (const auto& p : planes) {
        float px = (p.nx >= 0.0f) ? max_xyz[0] : min_xyz[0];
        float py = (p.ny >= 0.0f) ? max_xyz[1] : min_xyz[1];
        float pz = (p.nz >= 0.0f) ? max_xyz[2] : min_xyz[2];
        if (p.nx * px + p.ny * py + p.nz * pz + p.d < 0.0f) {
            return false;
        }
    }
    return true;
}

std::vector<WorldRenderStateDesc> plan_world_pass_states(const std::vector<WorldPassBatch>& batches,
                                                         const IrisPipelinePlan& plan) {
    std::vector<WorldRenderStateDesc> out;
    out.reserve(batches.size());

    for (const auto& batch : batches) {
        if (batch.draws.empty()) continue;
        WorldRenderStateDesc desc;
        desc.stage_name = batch.iris_stage;
        desc.pass_kind = batch.kind;
        desc.draw_count = static_cast<uint32_t>(batch.draws.size());

        const StageSpec* spec = plan.find_stage(batch.iris_stage);
        desc.color_outputs = (spec && !spec->draw_buffers.empty())
            ? spec->draw_buffers
            : std::vector<int>{ 0 };

        switch (batch.kind) {
            case WorldPassKind::ShadowTerrain:
            case WorldPassKind::ShadowEntities:
                desc.depth_test = true;
                desc.depth_write = true;
                desc.alpha_blend = false;
                desc.cull_back_faces = false;
                break;
            case WorldPassKind::SkyBasic:
            case WorldPassKind::SkyTextured:
                desc.depth_test = true;
                desc.depth_write = false;
                desc.alpha_blend = false;
                desc.cull_back_faces = false;
                break;
            case WorldPassKind::Clouds:
                desc.depth_test = true;
                desc.depth_write = true;
                desc.alpha_blend = true;
                desc.cull_back_faces = false;
                break;
            case WorldPassKind::TerrainOpaque:
                desc.depth_test = true;
                desc.depth_write = true;
                desc.alpha_blend = false;
                desc.cull_back_faces = true;
                break;
            case WorldPassKind::TerrainCutout:
                desc.depth_test = true;
                desc.depth_write = true;
                desc.alpha_blend = false;
                desc.cull_back_faces = false;
                break;
            case WorldPassKind::WaterTranslucent:
                desc.depth_test = true;
                desc.depth_write = false;
                desc.alpha_blend = true;
                desc.cull_back_faces = false;
                break;
            case WorldPassKind::Entities:
                desc.depth_test = true;
                desc.depth_write = true;
                desc.alpha_blend = true;
                desc.cull_back_faces = false;
                break;
            case WorldPassKind::EntitiesGlint:
                desc.depth_test = true;
                desc.depth_write = false;
                desc.alpha_blend = true;
                desc.additive_blend = true;
                desc.cull_back_faces = false;
                break;
            case WorldPassKind::Weather:
                desc.depth_test = true;
                desc.depth_write = false;
                desc.alpha_blend = true;
                desc.cull_back_faces = false;
                break;
            case WorldPassKind::Hand:
                desc.depth_test = true;
                desc.depth_write = true;
                desc.alpha_blend = true;
                desc.cull_back_faces = true;
                break;
            case WorldPassKind::Skip:
            default:
                continue;
        }
        out.push_back(std::move(desc));
    }
    return out;
}

} // namespace metalrtx_iris
