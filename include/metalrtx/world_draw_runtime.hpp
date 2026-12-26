#pragma once
#include "metalrtx/iris_pipeline.hpp"
#include "metalrtx/world_replay.hpp"
#include <array>
#include <cstdint>
#include <vector>

namespace metalrtx_iris {

/// Byte-for-byte match for GLSL `layout(std140, binding = 3) uniform MLIrisDraw`
/// emitted by iris_translate.cpp for vertex shaders.
struct alignas(16) MLIrisDrawUniforms {
    float ml_Model[16];
    float ml_ModelView[16];
    float ml_Projection[16];
    float ml_MVP[16];
    float ml_NormalMatrix[16];
    float ml_TexMatrix0[16];
    float ml_TexMatrix1[16];
};

static_assert(sizeof(MLIrisDrawUniforms) == 7 * 64, "MLIrisDrawUniforms must be 448 bytes");

struct FrustumPlane {
    float nx = 0.0f;
    float ny = 1.0f;
    float nz = 0.0f;
    float d  = 0.0f;
};

struct WorldRenderStateDesc {
    std::string stage_name;
    WorldPassKind pass_kind = WorldPassKind::TerrainOpaque;
    std::vector<int> color_outputs;
    bool depth_test = true;
    bool depth_write = true;
    bool alpha_blend = false;
    bool additive_blend = false;
    bool cull_back_faces = true;
    uint32_t draw_count = 0;
};

/// Builds a complete MLIrisDrawUniforms block from column-major matrices,
/// computing ml_ModelView, ml_MVP, and inverse-transpose ml_NormalMatrix.
MLIrisDrawUniforms build_iris_draw_uniforms(const float model[16],
                                            const float view[16],
                                            const float proj[16],
                                            const float* tex_matrix0 = nullptr,
                                            const float* tex_matrix1 = nullptr);

/// Extracts 6 normalized clip-space frustum planes (Gribb-Hartmann method)
/// from a column-major view-projection matrix.
std::array<FrustumPlane, 6> extract_frustum_planes(const float view_proj[16]);

/// Returns true if an axis-aligned bounding box intersects or lies inside the frustum.
bool aabb_in_frustum(const std::array<FrustumPlane, 6>& planes,
                     const float min_xyz[3],
                     const float max_xyz[3]);

/// Derives Metal-ready raster/depth/blend state descriptors for every non-empty
/// WorldPassBatch scheduled against the active IrisPipelinePlan.
std::vector<WorldRenderStateDesc> plan_world_pass_states(const std::vector<WorldPassBatch>& batches,
                                                         const IrisPipelinePlan& plan);

} // namespace metalrtx_iris
