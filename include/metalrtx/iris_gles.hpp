#pragma once
#include "metalrtx/iris_expr.hpp"
#include "metalrtx/iris_pipeline.hpp"
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace metalrtx_iris {

/// std140-aligned per-frame GPU uniform buffer shared between C++ and MSL/GLSL.
struct alignas(16) IrisFrameUniforms {
    float gbufferModelView[16];
    float gbufferModelViewInverse[16];
    float gbufferProjection[16];
    float gbufferProjectionInverse[16];
    float gbufferPreviousModelView[16];
    float gbufferPreviousProjection[16];
    float shadowModelView[16];
    float shadowModelViewInverse[16];
    float shadowProjection[16];
    float shadowProjectionInverse[16];

    float sunPosition[4];
    float moonPosition[4];
    float shadowLightPosition[4];
    float upPosition[4];
    float cameraPosition[4];
    float previousCameraPosition[4];
    float skyColor[4];
    float fogColor[4];

    float viewWidth;
    float viewHeight;
    float aspectRatio;
    float nearPlane;

    float farPlane;
    float fogStart;
    float fogEnd;
    float rainStrength;

    float wetness;
    float frameTime;
    float frameTimeCounter;
    int32_t worldTime;

    int32_t frameCounter;
    float sunPathRotation;
    float shadowDistance;
    float _pad0;

    // Rain camera/cell split using floor() so negative X/Y/Z coordinates stay in [0, 1)
    float rainCamera[4]; // (fracX, fracY, fracZ, wrappedTicks)
    float rainCell[4];   // (floorX, floorY, floorZ, rainStrength)

    // Extended Iris 1.7+ camera, celestial, and world metadata uniforms
    float cameraPositionFract[4];
    float previousCameraPositionFract[4];
    int32_t cameraPositionInt[4];
    int32_t previousCameraPositionInt[4];
    float playerLookVector[4];
    float playerBodyVector[4];

    float sunAngle;
    float shadowAngle;
    float eyeAltitude;
    float alphaTestRef;

    int32_t isEyeInWater;
    int32_t fogMode;
    int32_t worldDay;
    int32_t moonPhase;

    int32_t bedrockLevel;
    int32_t heightLimit;
    int32_t logicalHeightLimit;
    int32_t seaLevel;

    float cloudHeight;
    float cloudTime;
    int32_t hasSkylight;
    int32_t hasCeiling;
};

static_assert(sizeof(IrisFrameUniforms) % 16 == 0, "IrisFrameUniforms must be 16-byte aligned");

struct FrameInputs {
    float model_view[16];
    float projection[16];
    float shadow_model_view[16];
    float shadow_projection[16];
    float camera_pos[3] = { 0.0f, 64.0f, 0.0f };
    float sky_color[3] = { 0.47f, 0.65f, 1.0f };
    float fog_color[3] = { 0.75f, 0.85f, 1.0f };
    float view_width = 1280.0f;
    float view_height = 720.0f;
    float near_plane = 0.05f;
    float far_plane = 256.0f;
    float fog_start = 192.0f;
    float fog_end = 256.0f;
    float rain_strength = 0.0f;
    float frame_time = 1.0f / 60.0f;
    int32_t world_time = 6000;
};

class IrisUniforms {
public:
    IrisUniforms();

    void set_properties(const ShaderOptionStore& props);
    void set_directives(const PackDirectives& directives);
    void set_shadow_fov(float fov_deg);
    void set_atlas_size(uint32_t width, uint32_t height);
    void set_shadow_settings(float distance, float map_res, float bias, float interval_size);
    void set_eye_light(float block_light, float sky_light);
    void set_half_lives(float eye_brightness_half_life, float center_depth_half_life);
    void set_value(const std::string& name, float val);

    /// Updates live per-frame GPU uniform block (inverses, sun/moon vectors, wetness, history).
    void update_frame(const FrameInputs& in);
    const IrisFrameUniforms& gpu_uniforms() const { return gpu_; }

    bool has_value(const std::string& name) const;
    float value(const std::string& name, float fallback = 0.0f) const;
    const std::map<std::string, float>& all_values() const { return values_; }

private:
    std::map<std::string, float> values_;
    IrisExpressionStore expressions_;
    IrisFrameUniforms gpu_{};
    bool has_previous_ = false;
};

struct RenderTargetSlot {
    int index = 0;
    bool flipped = false;
    ColortexFormat format = ColortexFormat::RGBA8;
    bool clear_each_frame = true;
    bool mipmap = false;
};

struct ScheduledPass {
    std::string stage_name;
    StagePhase phase = StagePhase::GBuffers;
    std::vector<int> color_outputs;
    bool writes_depth = true;
};

class IrisGles {
public:
    IrisGles();

    void configure(const IrisPipelinePlan& plan);
    IrisUniforms& uniforms() { return uniforms_; }
    const IrisUniforms& uniforms() const { return uniforms_; }
    const IrisPipelinePlan& plan() const { return plan_; }

    void flip_color_target(int index);
    bool is_color_target_flipped(int index) const;
    const RenderTargetSlot& color_target(int index) const;

    std::vector<ScheduledPass> build_frame_schedule() const;

private:
    IrisPipelinePlan plan_;
    IrisUniforms uniforms_;
    RenderTargetSlot color_targets_[16];
};

} // namespace metalrtx_iris
