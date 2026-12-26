
#include <metal_stdlib>
using namespace metal;

constant float DISPLAY_GAMMA = 2.2;
constant float3 LUMA = float3(0.2126, 0.7152, 0.0722);

struct Corner { float4 position [[position]]; float2 uv; };
struct Look {
    packed_float3 tint;
    float exposure;
    float exposure_compensation;
    float hdr_strength;
    float saturation;
    float contrast;
    float vignette;
    float bloom_intensity;
    float bloom_threshold;
    int tonemap;
    uint auto_exposure;
    uint srgb;
};
struct Adapt { float key; float speed; float least; float most; };
struct Exposure { float value; float average; };

vertex Corner metalrtx_corner(uint id [[vertex_id]]) {
    const float2 p = float2(float((id << 1) & 2), float(id & 2));
    return {float4(p.x * 2.0 - 1.0, 1.0 - p.y * 2.0, 0.0, 1.0), p};
}

static float3 written(float3 c, uint srgb) {
    return srgb == 0 ? c : select(pow((c + 0.055) / 1.055, 2.4), c / 12.92, c <= 0.04045);
}

static float3 to_linear(float3 display) { return pow(max(display, 0.0), DISPLAY_GAMMA); }
static float3 to_display(float3 light) { return pow(clamp(light, 0.0, 1.0), 1.0 / DISPLAY_GAMMA); }
static float3 expand_hdr(float3 light, float strength) { return light / max(1.0 - strength * dot(light, LUMA), 0.05); }
static float3 aces(float3 x) { return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0); }

static float3 agx_contrast(float3 x) {
    const float3 x2 = x * x;
    const float3 x4 = x2 * x2;
    return 15.5 * x4 * x2 - 40.14 * x4 * x + 31.96 * x4 - 6.868 * x2 * x + 0.4298 * x2 + 0.1191 * x - 0.00232;
}

static float3 agx(float3 x) {
    const float3x3 inset = float3x3(float3(0.842479062253094, 0.0423282422610123, 0.0423756549057051), float3(0.0784335999999992, 0.878468636469772, 0.0784336),
                                    float3(0.0792237451477643, 0.0791661274605434, 0.879142973793104));
    const float3x3 outset = float3x3(float3(1.19687900512017, -0.0528968517574562, -0.0529716355144438), float3(-0.0980208811401368, 1.15190312990417, -0.0980434501171241),
                                     float3(-0.0990297440797205, -0.0989611768448433, 1.15107367264116));
    const float min_ev = -12.47393;
    const float max_ev = 4.026069;
    const float3 v = clamp(log2(max(inset * x, 1.0e-10)), min_ev, max_ev);
    return pow(max(outset * agx_contrast((v - min_ev) / (max_ev - min_ev)), 0.0), DISPLAY_GAMMA);
}

static float3 pbr_neutral(float3 color) {
    const float start = 0.76;
    const float desaturation = 0.15;
    const float x = min(color.r, min(color.g, color.b));
    color -= x < 0.08 ? x - 6.25 * x * x : 0.04;
    const float peak = max(color.r, max(color.g, color.b));
    if (peak < start) return color;
    const float d = 1.0 - start;
    const float new_peak = 1.0 - d * d / (peak + d - start);
    color *= new_peak / peak;
    return mix(color, float3(new_peak), 1.0 - 1.0 / (desaturation * (peak - new_peak) + 1.0));
}

static float3 tonemap(float3 light, int op) {
    if (op == 1) return aces(light);
    if (op == 2) return agx(light);
    if (op == 3) return pbr_neutral(light);
    return light / (light + 1.0);
}

constexpr sampler smooth(filter::linear, address::clamp_to_edge);

fragment float4 metalrtx_bright(Corner in [[stage_in]], texture2d<float> scene [[texture(0)]], constant Look& look [[buffer(0)]]) {
    const float3 c = scene.sample(smooth, in.uv).rgb;
    const float l = dot(c, LUMA);
    const float knee = max(look.bloom_threshold * 0.5, 1e-4);
    float soft = clamp(l - look.bloom_threshold + knee, 0.0, 2.0 * knee);
    soft = soft * soft / (4.0 * knee);
    return float4(c * max(max(soft, l - look.bloom_threshold) / max(l, 1e-4), 0.0), 1.0);
}

fragment float4 metalrtx_blur(Corner in [[stage_in]], texture2d<float> from [[texture(0)]], constant float2& stride [[buffer(0)]]) {
    const float w[5] = {0.227027, 0.194594, 0.121621, 0.054054, 0.016216};
    float3 acc = from.sample(smooth, in.uv).rgb * w[0];
    for (int i = 1; i < 5; ++i) acc += (from.sample(smooth, in.uv + stride * float(i)).rgb + from.sample(smooth, in.uv - stride * float(i)).rgb) * w[i];
    return float4(acc, 1.0);
}

fragment float4 metalrtx_composite(Corner in [[stage_in]], texture2d<float> scene [[texture(0)]], texture2d<float> bloom [[texture(1)]],
                                constant Look& look [[buffer(0)]], constant Exposure& adapted [[buffer(1)]]) {
    const float4 was = scene.read(uint2(in.position.xy));
    const float exposure = look.auto_exposure != 0 && adapted.value > 0.0 ? adapted.value : look.exposure;
    float3 light = expand_hdr(to_linear(was.rgb), look.hdr_strength);
    if (look.bloom_intensity > 0.0) light += to_linear(bloom.sample(smooth, in.uv).rgb) * look.bloom_intensity;
    const float3 display = to_display(tonemap(light * exposure * look.exposure_compensation * float3(look.tint), look.tonemap));
    float3 graded = mix(float3(dot(display, LUMA)), display, look.saturation);
    graded = (graded - 0.5) * look.contrast + 0.5;
    const float2 d = in.uv - 0.5;
    graded *= clamp(1.0 - look.vignette * dot(d, d) * 2.0, 0.0, 1.0);
    return float4(written(clamp(graded, 0.0, 1.0), look.srgb), was.a);
}

constant float MIN_LOG = -8.0;
constant float LOG_RANGE = 12.0;
constant uint STEP = 2;

kernel void metalrtx_histogram(uint2 at [[thread_position_in_grid]], texture2d<float> scene [[texture(0)]], device atomic_uint* bins [[buffer(0)]], constant Adapt& adapt [[buffer(1)]]) {
    const uint2 p = at * STEP;
    if (p.x >= scene.get_width() || p.y >= scene.get_height()) return;
    const float lum = dot(pow(scene.read(p).rgb, 2.2), LUMA);
    const float t = clamp((log2(max(lum, 1.0e-5)) - MIN_LOG) / LOG_RANGE, 0.0, 1.0);
    atomic_fetch_add_explicit(&bins[int(t * 255.0 + 0.5)], 1u, memory_order_relaxed);
}

kernel void metalrtx_adapt(device const uint* bins [[buffer(0)]], constant Adapt& adapt [[buffer(1)]], device Exposure& exposure [[buffer(2)]]) {
    float total = 0.0;
    float weighted = 0.0;
    for (int i = 0; i < 256; i++) {
        const float count = float(bins[i]);
        weighted += count * (MIN_LOG + float(i) / 255.0 * LOG_RANGE);
        total += count;
    }
    const float average = exp2(total > 0.0 ? weighted / total : MIN_LOG);
    const float target = clamp(adapt.key / max(average, 1.0e-4), adapt.least, adapt.most);
    exposure.value = exposure.value <= 0.0 ? target : mix(exposure.value, target, adapt.speed);
    exposure.average = average;
}
