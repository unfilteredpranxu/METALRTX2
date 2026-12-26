#include "metalrtx/iris_gles.hpp"
#include "metalrtx/pack_math.hpp"
#include <cmath>
#include <cstring>

namespace metalrtx_iris {

IrisUniforms::IrisUniforms() {
    values_["shadowDistance"] = 128.0f;
    values_["shadowMapResolution"] = 2048.0f;
    values_["shadowBias"] = 0.0f;
    values_["shadowIntervalSize"] = 2.0f;
    values_["shadowFov"] = 90.0f;
    values_["sunPathRotation"] = -40.0f;
    values_["atlasSizeX"] = 1024.0f;
    values_["atlasSizeY"] = 1024.0f;
    values_["eyeBlockLight"] = 0.0f;
    values_["eyeSkyLight"] = 240.0f;
    values_["eyeBrightnessHalflife"] = 10.0f;
    values_["centerDepthHalflife"] = 1.0f;

    metalrtx_windows::mat4_identity(gpu_.gbufferModelView);
    metalrtx_windows::mat4_identity(gpu_.gbufferModelViewInverse);
    metalrtx_windows::mat4_identity(gpu_.gbufferProjection);
    metalrtx_windows::mat4_identity(gpu_.gbufferProjectionInverse);
    metalrtx_windows::mat4_identity(gpu_.gbufferPreviousModelView);
    metalrtx_windows::mat4_identity(gpu_.gbufferPreviousProjection);
    metalrtx_windows::mat4_identity(gpu_.shadowModelView);
    metalrtx_windows::mat4_identity(gpu_.shadowModelViewInverse);
    metalrtx_windows::mat4_identity(gpu_.shadowProjection);
    metalrtx_windows::mat4_identity(gpu_.shadowProjectionInverse);
    gpu_.upPosition[1] = 1.0f;
    gpu_.viewWidth = 1280.0f;
    gpu_.viewHeight = 720.0f;
    gpu_.aspectRatio = 1280.0f / 720.0f;
    gpu_.nearPlane = 0.05f;
    gpu_.farPlane = 256.0f;
    gpu_.sunPathRotation = -40.0f;
    gpu_.shadowDistance = 128.0f;
}

void IrisUniforms::set_properties(const ShaderOptionStore& props) {
    if (props.has("shadowDistance")) set_value("shadowDistance", props.get_float("shadowDistance", 128.0f));
    if (props.has("shadowMapResolution")) set_value("shadowMapResolution", props.get_float("shadowMapResolution", 2048.0f));
    if (props.has("shadowIntervalSize")) set_value("shadowIntervalSize", props.get_float("shadowIntervalSize", 2.0f));
    if (props.has("sunPathRotation")) set_value("sunPathRotation", props.get_float("sunPathRotation", -40.0f));
}

void IrisUniforms::set_directives(const PackDirectives& directives) {
    set_value("shadowDistance", directives.shadow_distance);
    set_value("shadowMapResolution", static_cast<float>(directives.shadow_map_resolution));
    set_value("sunPathRotation", directives.sun_path_rotation);
    set_value("eyeBrightnessHalflife", directives.eye_brightness_halflife);
    set_value("centerDepthHalflife", directives.center_depth_halflife);
    gpu_.shadowDistance = directives.shadow_distance;
    gpu_.sunPathRotation = directives.sun_path_rotation;
}

void IrisUniforms::set_shadow_fov(float fov_deg) { set_value("shadowFov", fov_deg); }

void IrisUniforms::set_atlas_size(uint32_t width, uint32_t height) {
    set_value("atlasSizeX", static_cast<float>(width));
    set_value("atlasSizeY", static_cast<float>(height));
}

void IrisUniforms::set_shadow_settings(float distance, float map_res, float bias, float interval_size) {
    set_value("shadowDistance", distance);
    set_value("shadowMapResolution", map_res);
    set_value("shadowBias", bias);
    set_value("shadowIntervalSize", interval_size);
    gpu_.shadowDistance = distance;
}

void IrisUniforms::set_eye_light(float block_light, float sky_light) {
    set_value("eyeBlockLight", block_light);
    set_value("eyeSkyLight", sky_light);
}

void IrisUniforms::set_half_lives(float eye_brightness_half_life, float center_depth_half_life) {
    set_value("eyeBrightnessHalflife", eye_brightness_half_life);
    set_value("centerDepthHalflife", center_depth_half_life);
}

void IrisUniforms::set_value(const std::string& name, float val) { values_[name] = val; }

bool IrisUniforms::has_value(const std::string& name) const {
    return values_.find(name) != values_.end();
}

float IrisUniforms::value(const std::string& name, float fallback) const {
    auto it = values_.find(name);
    return (it == values_.end()) ? fallback : it->second;
}

void IrisUniforms::update_frame(const FrameInputs& in) {
    if (has_previous_) {
        std::memcpy(gpu_.gbufferPreviousModelView, gpu_.gbufferModelView, sizeof(float) * 16);
        std::memcpy(gpu_.gbufferPreviousProjection, gpu_.gbufferProjection, sizeof(float) * 16);
        std::memcpy(gpu_.previousCameraPosition, gpu_.cameraPosition, sizeof(float) * 4);
    } else {
        std::memcpy(gpu_.gbufferPreviousModelView, in.model_view, sizeof(float) * 16);
        std::memcpy(gpu_.gbufferPreviousProjection, in.projection, sizeof(float) * 16);
        gpu_.previousCameraPosition[0] = in.camera_pos[0];
        gpu_.previousCameraPosition[1] = in.camera_pos[1];
        gpu_.previousCameraPosition[2] = in.camera_pos[2];
        gpu_.previousCameraPosition[3] = 0.0f;
        has_previous_ = true;
    }

    std::memcpy(gpu_.gbufferModelView, in.model_view, sizeof(float) * 16);
    std::memcpy(gpu_.gbufferProjection, in.projection, sizeof(float) * 16);
    std::memcpy(gpu_.shadowModelView, in.shadow_model_view, sizeof(float) * 16);
    std::memcpy(gpu_.shadowProjection, in.shadow_projection, sizeof(float) * 16);

    metalrtx_windows::mat4_invert(gpu_.gbufferModelView, gpu_.gbufferModelViewInverse);
    metalrtx_windows::mat4_invert(gpu_.gbufferProjection, gpu_.gbufferProjectionInverse);
    metalrtx_windows::mat4_invert(gpu_.shadowModelView, gpu_.shadowModelViewInverse);
    metalrtx_windows::mat4_invert(gpu_.shadowProjection, gpu_.shadowProjectionInverse);

    gpu_.cameraPosition[0] = in.camera_pos[0];
    gpu_.cameraPosition[1] = in.camera_pos[1];
    gpu_.cameraPosition[2] = in.camera_pos[2];
    gpu_.cameraPosition[3] = 0.0f;

    // Use std::floor (NOT (int) truncation!) so negative coords stay in [0, 1)
    const float cellX = std::floor(in.camera_pos[0]);
    const float cellY = std::floor(in.camera_pos[1]);
    const float cellZ = std::floor(in.camera_pos[2]);
    const double wrappedTicks = std::fmod(static_cast<double>(gpu_.frameTimeCounter) * 20.0, 131072.0);
    gpu_.rainCamera[0] = in.camera_pos[0] - cellX;
    gpu_.rainCamera[1] = in.camera_pos[1] - cellY;
    gpu_.rainCamera[2] = in.camera_pos[2] - cellZ;
    gpu_.rainCamera[3] = static_cast<float>(wrappedTicks);
    gpu_.rainCell[0] = cellX;
    gpu_.rainCell[1] = cellY;
    gpu_.rainCell[2] = cellZ;
    gpu_.rainCell[3] = in.rain_strength;

    gpu_.skyColor[0] = in.sky_color[0];
    gpu_.skyColor[1] = in.sky_color[1];
    gpu_.skyColor[2] = in.sky_color[2];
    gpu_.skyColor[3] = 1.0f;

    gpu_.fogColor[0] = in.fog_color[0];
    gpu_.fogColor[1] = in.fog_color[1];
    gpu_.fogColor[2] = in.fog_color[2];
    gpu_.fogColor[3] = 1.0f;

    gpu_.viewWidth = in.view_width;
    gpu_.viewHeight = in.view_height;
    gpu_.aspectRatio = (in.view_height > 0.0f) ? (in.view_width / in.view_height) : 1.0f;
    gpu_.nearPlane = in.near_plane;
    gpu_.farPlane = in.far_plane;
    gpu_.fogStart = in.fog_start;
    gpu_.fogEnd = in.fog_end;
    gpu_.rainStrength = in.rain_strength;
    // Smooth wetness decay matching typical Iris frame behavior
    float dt = (in.frame_time > 0.0f) ? in.frame_time : (1.0f / 60.0f);
    gpu_.wetness += (in.rain_strength - gpu_.wetness) * std::fmin(dt * 0.25f, 1.0f);
    gpu_.frameTime = dt;
    gpu_.frameTimeCounter += dt;
    gpu_.worldTime = in.world_time;
    gpu_.frameCounter += 1;
    gpu_.sunPathRotation = value("sunPathRotation", -40.0f);
    gpu_.shadowDistance = value("shadowDistance", 128.0f);

    // Compute sun/moon vectors in world-rotated celestial plane (24000-tick cycle)
    constexpr float kTwoPi = 6.28318530717958647692f;
    constexpr float kDegToRad = 0.01745329251994329577f;
    float sun_angle = (static_cast<float>((in.world_time % 24000 + 24000) % 24000) / 24000.0f) * kTwoPi;
    float rot = gpu_.sunPathRotation * kDegToRad;
    float sx = -std::sin(sun_angle) * 100.0f;
    float sy =  std::cos(sun_angle) * std::cos(rot) * 100.0f;
    float sz =  std::cos(sun_angle) * std::sin(rot) * 100.0f;

    gpu_.sunPosition[0] = sx;  gpu_.sunPosition[1] = sy;  gpu_.sunPosition[2] = sz;  gpu_.sunPosition[3] = 0.0f;
    gpu_.moonPosition[0] = -sx; gpu_.moonPosition[1] = -sy; gpu_.moonPosition[2] = -sz; gpu_.moonPosition[3] = 0.0f;

    bool day = (sy >= 0.0f);
    gpu_.shadowLightPosition[0] = day ? sx : -sx;
    gpu_.shadowLightPosition[1] = day ? sy : -sy;
    gpu_.shadowLightPosition[2] = day ? sz : -sz;
    gpu_.shadowLightPosition[3] = 0.0f;
}

IrisGles::IrisGles() {
    for (int i = 0; i < 16; ++i) {
        color_targets_[i].index = i;
    }
}

void IrisGles::configure(const IrisPipelinePlan& plan) {
    plan_ = plan;
    uniforms_.set_directives(plan.directives);
    for (int i = 0; i < 16; ++i) {
        auto idx = static_cast<size_t>(i);
        color_targets_[i].index = i;
        color_targets_[i].flipped = false;
        color_targets_[i].format = plan.directives.colortex_formats[idx];
        color_targets_[i].clear_each_frame = plan.directives.colortex_clear[idx];
        color_targets_[i].mipmap = plan.directives.colortex_mipmap[idx];
    }
}

void IrisGles::flip_color_target(int index) {
    if (index >= 0 && index < 16) {
        color_targets_[index].flipped = !color_targets_[index].flipped;
    }
}

bool IrisGles::is_color_target_flipped(int index) const {
    return (index >= 0 && index < 16) ? color_targets_[index].flipped : false;
}

const RenderTargetSlot& IrisGles::color_target(int index) const {
    int safe = (index >= 0 && index < 16) ? index : 0;
    return color_targets_[safe];
}

std::vector<ScheduledPass> IrisGles::build_frame_schedule() const {
    static const StagePhase kOrder[] = {
        StagePhase::Setup,
        StagePhase::Begin,
        StagePhase::Prepare,
        StagePhase::Shadow,
        StagePhase::ShadowCompute,
        StagePhase::GBuffers,
        StagePhase::Deferred,
        StagePhase::Composite,
        StagePhase::Final,
    };

    std::vector<ScheduledPass> passes;
    for (StagePhase phase : kOrder) {
        for (const StageSpec* s : plan_.stages_in_phase(phase)) {
            if (!s->enabled) continue;
            ScheduledPass p;
            p.stage_name = s->name;
            p.phase = phase;
            p.color_outputs = s->draw_buffers.empty() ? std::vector<int>{ 0 } : s->draw_buffers;
            p.writes_depth = (phase == StagePhase::Shadow || phase == StagePhase::GBuffers);
            passes.push_back(std::move(p));
        }
    }
    return passes;
}

} // namespace metalrtx_iris
