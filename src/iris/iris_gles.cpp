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
    values_["eyeBrightnessSmoothX"] = 240.0f;
    values_["eyeBrightnessSmoothY"] = 240.0f;
    values_["eyeBrightnessHalflife"] = 10.0f;
    values_["centerDepthHalflife"] = 1.0f;
    values_["alphaTestRef"] = 0.1f;
    values_["atlasSize"] = 1024.0f;
    values_["bedrockLevel"] = -64.0f;
    values_["biome"] = 1.0f;
    values_["biome_category"] = 0.0f;
    values_["biome_precipitation"] = 0.0f;
    values_["blindFactor"] = 0.0f;
    values_["blindness"] = 0.0f;
    values_["endFlashIntensity"] = 0.0f;
    values_["shadowFade"] = 1.0f;
    values_["timeAngle"] = 0.25f;
    values_["timeBrightness"] = 1.0f;
    values_["blockEntityId"] = 0.0f;
    values_["centerDepthSmooth"] = 0.5f;
    values_["cloudHeight"] = 192.0f;
    values_["cloudTime"] = 0.0f;
    values_["constantMood"] = 0.0f;
    values_["currentPlayerAir"] = 300.0f;
    values_["currentPlayerArmor"] = 0.0f;
    values_["currentPlayerHealth"] = 20.0f;
    values_["currentPlayerHunger"] = 20.0f;
    values_["currentRenderedItemId"] = 0.0f;
    values_["darknessFactor"] = 0.0f;
    values_["darknessLightFactor"] = 0.0f;
    values_["entityId"] = 0.0f;
    values_["eyeAltitude"] = 64.0f;
    values_["firstPersonCamera"] = 1.0f;
    values_["fogDensity"] = 0.0f;
    values_["fogMode"] = 9729.0f;
    values_["fogShape"] = 0.0f;
    values_["hasCeiling"] = 0.0f;
    values_["hasSkylight"] = 1.0f;
    values_["heightLimit"] = 384.0f;
    values_["heldBlockLightValue"] = 0.0f;
    values_["heldBlockLightValue2"] = 0.0f;
    values_["heldItemId"] = 0.0f;
    values_["heldItemId2"] = 0.0f;
    values_["hideGUI"] = 0.0f;
    values_["isEyeInWater"] = 0.0f;
    values_["isRightHanded"] = 1.0f;
    values_["isSpectator"] = 0.0f;
    values_["is_on_ground"] = 1.0f;
    values_["logicalHeightLimit"] = 384.0f;
    values_["maxPlayerAir"] = 300.0f;
    values_["maxPlayerArmor"] = 20.0f;
    values_["maxPlayerHealth"] = 20.0f;
    values_["maxPlayerHunger"] = 20.0f;
    values_["moonPhase"] = 0.0f;
    values_["nightVision"] = 0.0f;
    values_["playerMood"] = 0.0f;
    values_["rainfall"] = 0.0f;
    values_["screenBrightness"] = 0.5f;
    values_["seaLevel"] = 63.0f;
    values_["shadowAngle"] = 0.25f;
    values_["sunAngle"] = 0.25f;
    values_["temperature"] = 0.8f;
    values_["thunderStrength"] = 0.0f;
    values_["worldDay"] = 0.0f;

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
    gpu_.playerLookVector[2] = -1.0f;
    gpu_.playerBodyVector[2] = -1.0f;
    gpu_.viewWidth = 1280.0f;
    gpu_.viewHeight = 720.0f;
    gpu_.aspectRatio = 1280.0f / 720.0f;
    gpu_.nearPlane = 0.05f;
    gpu_.farPlane = 256.0f;
    gpu_.sunPathRotation = -40.0f;
    gpu_.shadowDistance = 128.0f;
    gpu_.alphaTestRef = 0.1f;
    gpu_.fogMode = 9729;
    gpu_.bedrockLevel = -64;
    gpu_.heightLimit = 384;
    gpu_.logicalHeightLimit = 384;
    gpu_.seaLevel = 63;
    gpu_.cloudHeight = 192.0f;
    gpu_.hasSkylight = 1;
    gpu_.hasCeiling = 0;
}

void IrisUniforms::set_properties(const ShaderOptionStore& props) {
    if (props.has("shadowDistance")) set_value("shadowDistance", props.get_float("shadowDistance", 128.0f));
    if (props.has("shadowMapResolution")) set_value("shadowMapResolution", props.get_float("shadowMapResolution", 2048.0f));
    if (props.has("shadowIntervalSize")) set_value("shadowIntervalSize", props.get_float("shadowIntervalSize", 2.0f));
    if (props.has("sunPathRotation")) set_value("sunPathRotation", props.get_float("sunPathRotation", -40.0f));
    expressions_.load_from_properties(props);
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

    if (!metalrtx_windows::mat4_invert(gpu_.gbufferModelView, gpu_.gbufferModelViewInverse)) {
        metalrtx_windows::mat4_identity(gpu_.gbufferModelView);
        metalrtx_windows::mat4_identity(gpu_.gbufferModelViewInverse);
    }
    if (!metalrtx_windows::mat4_invert(gpu_.gbufferProjection, gpu_.gbufferProjectionInverse)) {
        // Fallback non-singular perspective matrix (70 deg FOV, safe aspect)
        const float w = (in.view_width > 1.0f) ? in.view_width : 1280.0f;
        const float h = (in.view_height > 1.0f) ? in.view_height : 720.0f;
        const float aspect = w / h;
        const float n = (in.near_plane > 0.001f) ? in.near_plane : 0.05f;
        const float f = (in.far_plane > n + 1.0f) ? in.far_plane : 256.0f;
        const float fy = 1.0f / std::tan(0.5f * 70.0f * 0.01745329251994329577f);
        std::memset(gpu_.gbufferProjection, 0, sizeof(float) * 16);
        gpu_.gbufferProjection[0] = fy / aspect;
        gpu_.gbufferProjection[5] = fy;
        gpu_.gbufferProjection[10] = -(f + n) / (f - n);
        gpu_.gbufferProjection[11] = -1.0f;
        gpu_.gbufferProjection[14] = -(2.0f * f * n) / (f - n);
        if (!metalrtx_windows::mat4_invert(gpu_.gbufferProjection, gpu_.gbufferProjectionInverse)) {
            metalrtx_windows::mat4_identity(gpu_.gbufferProjection);
            metalrtx_windows::mat4_identity(gpu_.gbufferProjectionInverse);
        }
    }
    if (!metalrtx_windows::mat4_invert(gpu_.shadowModelView, gpu_.shadowModelViewInverse)) {
        metalrtx_windows::mat4_identity(gpu_.shadowModelView);
        metalrtx_windows::mat4_identity(gpu_.shadowModelViewInverse);
    }
    if (!metalrtx_windows::mat4_invert(gpu_.shadowProjection, gpu_.shadowProjectionInverse)) {
        metalrtx_windows::mat4_identity(gpu_.shadowProjection);
        metalrtx_windows::mat4_identity(gpu_.shadowProjectionInverse);
    }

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

    gpu_.viewWidth = (in.view_width > 1.0f && std::isfinite(in.view_width)) ? in.view_width : 1280.0f;
    gpu_.viewHeight = (in.view_height > 1.0f && std::isfinite(in.view_height)) ? in.view_height : 720.0f;
    gpu_.aspectRatio = gpu_.viewWidth / gpu_.viewHeight;
    gpu_.nearPlane = (in.near_plane > 0.001f && std::isfinite(in.near_plane)) ? in.near_plane : 0.05f;
    gpu_.farPlane = (in.far_plane > gpu_.nearPlane + 1.0f && std::isfinite(in.far_plane)) ? in.far_plane : 256.0f;
    gpu_.upPosition[0] = 0.0f;
    gpu_.upPosition[1] = 1.0f;
    gpu_.upPosition[2] = 0.0f;
    gpu_.upPosition[3] = 0.0f;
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

    // Populate extended Iris 1.7+ camera, celestial, and world metadata uniforms
    const float prev_fx = std::floor(gpu_.previousCameraPosition[0]);
    const float prev_fy = std::floor(gpu_.previousCameraPosition[1]);
    const float prev_fz = std::floor(gpu_.previousCameraPosition[2]);
    gpu_.cameraPositionInt[0] = static_cast<int32_t>(cellX);
    gpu_.cameraPositionInt[1] = static_cast<int32_t>(cellY);
    gpu_.cameraPositionInt[2] = static_cast<int32_t>(cellZ);
    gpu_.cameraPositionInt[3] = 0;
    gpu_.cameraPositionFract[0] = in.camera_pos[0] - cellX;
    gpu_.cameraPositionFract[1] = in.camera_pos[1] - cellY;
    gpu_.cameraPositionFract[2] = in.camera_pos[2] - cellZ;
    gpu_.cameraPositionFract[3] = 0.0f;
    gpu_.previousCameraPositionInt[0] = static_cast<int32_t>(prev_fx);
    gpu_.previousCameraPositionInt[1] = static_cast<int32_t>(prev_fy);
    gpu_.previousCameraPositionInt[2] = static_cast<int32_t>(prev_fz);
    gpu_.previousCameraPositionInt[3] = 0;
    gpu_.previousCameraPositionFract[0] = gpu_.previousCameraPosition[0] - prev_fx;
    gpu_.previousCameraPositionFract[1] = gpu_.previousCameraPosition[1] - prev_fy;
    gpu_.previousCameraPositionFract[2] = gpu_.previousCameraPosition[2] - prev_fz;
    gpu_.previousCameraPositionFract[3] = 0.0f;

    // Forward look vector from inverse model-view (-Z column)
    gpu_.playerLookVector[0] = -gpu_.gbufferModelViewInverse[8];
    gpu_.playerLookVector[1] = -gpu_.gbufferModelViewInverse[9];
    gpu_.playerLookVector[2] = -gpu_.gbufferModelViewInverse[10];
    gpu_.playerLookVector[3] = 0.0f;
    float bx = gpu_.playerLookVector[0];
    float bz = gpu_.playerLookVector[2];
    float blen = std::sqrt(bx * bx + bz * bz);
    if (blen > 1e-4f) {
        gpu_.playerBodyVector[0] = bx / blen;
        gpu_.playerBodyVector[1] = 0.0f;
        gpu_.playerBodyVector[2] = bz / blen;
    } else {
        gpu_.playerBodyVector[0] = 0.0f;
        gpu_.playerBodyVector[1] = 0.0f;
        gpu_.playerBodyVector[2] = -1.0f;
    }
    gpu_.playerBodyVector[3] = 0.0f;

    float wrapped_sun_angle = static_cast<float>((in.world_time % 24000 + 24000) % 24000) / 24000.0f;
    gpu_.sunAngle = wrapped_sun_angle;
    gpu_.shadowAngle = day ? wrapped_sun_angle : std::fmod(wrapped_sun_angle + 0.5f, 1.0f);
    set_value("timeAngle", wrapped_sun_angle);
    set_value("timeBrightness", std::fmax(0.0f, std::fmin(1.0f, sy / 50.0f)));
    set_value("shadowFade", 1.0f);
    set_value("eyeBrightnessSmoothX", 240.0f);
    set_value("eyeBrightnessSmoothY", 240.0f);
    gpu_.eyeAltitude = in.camera_pos[1];
    gpu_.alphaTestRef = value("alphaTestRef", 0.1f);
    gpu_.isEyeInWater = static_cast<int32_t>(value("isEyeInWater", 0.0f));
    gpu_.fogMode = static_cast<int32_t>(value("fogMode", 9729.0f));
    gpu_.worldDay = (in.world_time >= 0) ? (in.world_time / 24000) : 0;
    gpu_.moonPhase = gpu_.worldDay % 8;
    gpu_.bedrockLevel = static_cast<int32_t>(value("bedrockLevel", -64.0f));
    gpu_.heightLimit = static_cast<int32_t>(value("heightLimit", 384.0f));
    gpu_.logicalHeightLimit = static_cast<int32_t>(value("logicalHeightLimit", 384.0f));
    gpu_.seaLevel = static_cast<int32_t>(value("seaLevel", 63.0f));
    gpu_.cloudHeight = value("cloudHeight", 192.0f);
    gpu_.cloudTime = gpu_.frameTimeCounter * 20.0f;
    gpu_.hasSkylight = static_cast<int32_t>(value("hasSkylight", 1.0f));
    gpu_.hasCeiling = static_cast<int32_t>(value("hasCeiling", 0.0f));

    set_value("sunAngle", gpu_.sunAngle);
    set_value("shadowAngle", gpu_.shadowAngle);
    set_value("eyeAltitude", gpu_.eyeAltitude);
    set_value("worldDay", static_cast<float>(gpu_.worldDay));
    set_value("moonPhase", static_cast<float>(gpu_.moonPhase));
    set_value("cloudTime", gpu_.cloudTime);
    set_value("frameTime", gpu_.frameTime);
    set_value("frameTimeCounter", gpu_.frameTimeCounter);
    set_value("rainStrength", gpu_.rainStrength);
    set_value("wetness", gpu_.wetness);
    set_value("worldTime", static_cast<float>(gpu_.worldTime));
    set_value("cameraPositionX", gpu_.cameraPosition[0]);
    set_value("cameraPositionY", gpu_.cameraPosition[1]);
    set_value("cameraPositionZ", gpu_.cameraPosition[2]);
    expressions_.evaluate_all(values_, dt);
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
