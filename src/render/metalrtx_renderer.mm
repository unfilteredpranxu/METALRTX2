#include "metalrtx/auto_logger.hpp"
#include "metalrtx/metalrtx_renderer.hpp"
#include "metalrtx/cache_key.hpp"
#include "metalrtx/glsl_preprocessor.hpp"
#include "metalrtx/iris_translate.hpp"
#include "metalrtx/metal_translator.hpp"
#include "metalrtx/modules.hpp"
#include "metalrtx/shadow_and_world.hpp"
#import <os/log.h>
#include <algorithm>
#include <cstring>

namespace metalrtx::renderer {

namespace {

// Embedded copy of src/shaders/postprocess.metal so the injected dylib never
// depends on external bundle paths when running inside a host iOS app.
const char* kPostProcessMSL = R"METAL(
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
    const float3x3 inset = float3x3(
        float3(0.842479062253094, 0.0423282422610123, 0.0423756549057051),
        float3(0.0784335999999992, 0.878468636469772, 0.0784336),
        float3(0.0792237451477643, 0.0791661274605434, 0.879142973793104));
    const float3x3 outset = float3x3(
        float3(1.19687900512017, -0.0528968517574562, -0.0529716355144438),
        float3(-0.0980208811401368, 1.15190312990417, -0.0980434501171241),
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

fragment float4 metalrtx_copy(Corner in [[stage_in]], texture2d<float> src [[texture(0)]]) {
    return src.sample(smooth, in.uv);
}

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
    for (int i = 1; i < 5; ++i) {
        acc += (from.sample(smooth, in.uv + stride * float(i)).rgb +
                from.sample(smooth, in.uv - stride * float(i)).rgb) * w[i];
    }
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

kernel void metalrtx_histogram(uint2 at [[thread_position_in_grid]], texture2d<float> scene [[texture(0)]],
                               device atomic_uint* bins [[buffer(0)]], constant Adapt& adapt [[buffer(1)]]) {
    (void)adapt;
    const uint2 p = at * STEP;
    if (p.x >= scene.get_width() || p.y >= scene.get_height()) return;
    const float lum = dot(pow(scene.read(p).rgb, 2.2), LUMA);
    const float t = clamp((log2(max(lum, 1.0e-5)) - MIN_LOG) / LOG_RANGE, 0.0, 1.0);
    atomic_fetch_add_explicit(&bins[int(t * 255.0 + 0.5)], 1u, memory_order_relaxed);
}

kernel void metalrtx_adapt(device const uint* bins [[buffer(0)]], constant Adapt& adapt [[buffer(1)]],
                           device Exposure& exposure [[buffer(2)]]) {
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
)METAL";

// Byte-for-byte layout matching `Look`, `Adapt`, and `Exposure` in postprocess.metal
struct PostLook {
    float tint[3];
    float exposure;
    float exposure_compensation;
    float hdr_strength;
    float saturation;
    float contrast;
    float vignette;
    float bloom_intensity;
    float bloom_threshold;
    int32_t tonemap;
    uint32_t auto_exposure;
    uint32_t srgb;
};

struct PostAdapt {
    float key;
    float speed;
    float least;
    float most;
};

struct PostExposure {
    float value;
    float average;
};

struct PostPipelineState {
    id<MTLRenderPipelineState> copyPso = nil;
    MTLPixelFormat copyFormat = MTLPixelFormatInvalid;
    id<MTLRenderPipelineState> brightPso = nil;
    id<MTLRenderPipelineState> blurPso = nil;
    id<MTLRenderPipelineState> compositePso = nil;
    id<MTLComputePipelineState> histPso = nil;
    id<MTLComputePipelineState> adaptPso = nil;
    id<MTLTexture> sceneCopy = nil;
    id<MTLTexture> bloomA = nil;
    id<MTLTexture> bloomB = nil;
    id<MTLBuffer> histogramBuf = nil;
    id<MTLBuffer> exposureBuf = nil;
    id<MTLBinaryArchive> binaryArchive = nil;
    NSURL* archiveURL = nil;
    BOOL archiveDirty = NO;
    MTLPixelFormat compositeFormat = MTLPixelFormatInvalid;
    NSUInteger w = 0;
    NSUInteger h = 0;
};

PostPipelineState& post_state() {
    static PostPipelineState s;
    return s;
}

void ensure_postprocess(id<MTLDevice> device, NSUInteger w, NSUInteger h, MTLPixelFormat drawableFormat) {
    auto& ps = post_state();
    if (!device || w == 0 || h == 0) return;

    if (!ps.histPso || ps.compositeFormat != drawableFormat) {
        NSError* err = nil;
        NSString* src = [NSString stringWithUTF8String:kPostProcessMSL];
        id<MTLLibrary> lib = [device newLibraryWithSource:src options:nil error:&err];
        if (!lib) {
#ifdef METALRTX_ENABLE_LOGGING
            os_log_error(metalrtx::log(), "postprocess.metal compile failed: %{public}@", err);
#endif
            return;
        }
        id<MTLFunction> vCorner = [lib newFunctionWithName:@"metalrtx_corner"];
        id<MTLFunction> fCopy   = [lib newFunctionWithName:@"metalrtx_copy"];
        id<MTLFunction> fBright = [lib newFunctionWithName:@"metalrtx_bright"];
        id<MTLFunction> fBlur   = [lib newFunctionWithName:@"metalrtx_blur"];
        id<MTLFunction> fComp   = [lib newFunctionWithName:@"metalrtx_composite"];
        id<MTLFunction> kHist   = [lib newFunctionWithName:@"metalrtx_histogram"];
        id<MTLFunction> kAdapt  = [lib newFunctionWithName:@"metalrtx_adapt"];

        if (@available(iOS 14.0, *)) {
            if (!ps.binaryArchive) {
                NSArray<NSString*>* caches = NSSearchPathForDirectoriesInDomains(NSCachesDirectory, NSUserDomainMask, YES);
                if (caches.count > 0) {
                    NSString* dir = [caches.firstObject stringByAppendingPathComponent:@"MetalRTX"];
                    [[NSFileManager defaultManager] createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:nil];
                    ps.archiveURL = [NSURL fileURLWithPath:[dir stringByAppendingPathComponent:@"pipeline_cache.metallib"]];
                    MTLBinaryArchiveDescriptor* ad = [[MTLBinaryArchiveDescriptor alloc] init];
                    NSError* aerr = nil;
                    if ([[NSFileManager defaultManager] fileExistsAtPath:ps.archiveURL.path]) {
                        ad.url = ps.archiveURL;
                        ps.binaryArchive = [device newBinaryArchiveWithDescriptor:ad error:&aerr];
                    }
                    if (!ps.binaryArchive) {
                        ad.url = nil;
                        aerr = nil;
                        ps.binaryArchive = [device newBinaryArchiveWithDescriptor:ad error:&aerr];
                    }
                }
            }
        }

        auto make_rps = [&](id<MTLFunction> frag, MTLPixelFormat fmt) -> id<MTLRenderPipelineState> {
            MTLRenderPipelineDescriptor* d = [[MTLRenderPipelineDescriptor alloc] init];
            d.vertexFunction = vCorner;
            d.fragmentFunction = frag;
            d.colorAttachments[0].pixelFormat = fmt;
            if (@available(iOS 14.0, *)) {
                if (ps.binaryArchive) {
                    d.binaryArchives = @[ ps.binaryArchive ];
                }
            }
            id<MTLRenderPipelineState> built = [device newRenderPipelineStateWithDescriptor:d error:&err];
            if (@available(iOS 14.0, *)) {
                if (built && ps.binaryArchive) {
                    NSError* perr = nil;
                    if ([ps.binaryArchive addRenderPipelineFunctionsWithDescriptor:d error:&perr]) {
                        ps.archiveDirty = YES;
                    }
                }
            }
            return built;
        };
        ps.copyPso = make_rps(fCopy, MTLPixelFormatRGBA8Unorm);
        ps.copyFormat = MTLPixelFormatRGBA8Unorm;
        ps.brightPso = make_rps(fBright, MTLPixelFormatRGBA16Float);
        ps.blurPso = make_rps(fBlur, MTLPixelFormatRGBA16Float);
        ps.compositePso = make_rps(fComp, drawableFormat);
        ps.histPso = [device newComputePipelineStateWithFunction:kHist error:&err];
        ps.adaptPso = [device newComputePipelineStateWithFunction:kAdapt error:&err];
        ps.compositeFormat = drawableFormat;
        if (@available(iOS 14.0, *)) {
            if (ps.archiveDirty && ps.binaryArchive && ps.archiveURL) {
                NSError* serr = nil;
                [ps.binaryArchive serializeToURL:ps.archiveURL error:&serr];
                ps.archiveDirty = NO;
            }
        }

        if (!ps.histogramBuf) {
            ps.histogramBuf = [device newBufferWithLength:256 * sizeof(uint32_t) options:MTLResourceStorageModeShared];
        }
        if (!ps.exposureBuf) {
            ps.exposureBuf = [device newBufferWithLength:sizeof(PostExposure) options:MTLResourceStorageModeShared];
            PostExposure init{ 1.0f, 0.18f };
            std::memcpy(ps.exposureBuf.contents, &init, sizeof(init));
        }
    }

    if (ps.w != w || ps.h != h || !ps.sceneCopy || ps.sceneCopy.pixelFormat != drawableFormat) {
        ps.w = w;
        ps.h = h;
        MTLTextureDescriptor* sceneDesc = [MTLTextureDescriptor
            texture2DDescriptorWithPixelFormat:drawableFormat width:w height:h mipmapped:NO];
        sceneDesc.usage = MTLTextureUsageShaderRead;
        sceneDesc.storageMode = MTLStorageModePrivate;
        ps.sceneCopy = [device newTextureWithDescriptor:sceneDesc];

        NSUInteger bw = (w / 2 > 1) ? (w / 2) : 1;
        NSUInteger bh = (h / 2 > 1) ? (h / 2) : 1;
        MTLTextureDescriptor* bloomDesc = [MTLTextureDescriptor
            texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA16Float width:bw height:bh mipmapped:NO];
        bloomDesc.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
        bloomDesc.storageMode = MTLStorageModePrivate;
        ps.bloomA = [device newTextureWithDescriptor:bloomDesc];
        ps.bloomB = [device newTextureWithDescriptor:bloomDesc];
    }
}

struct CachedLookValues {
    float exposure = 1.0f;
    float bloom = 0.35f;
    float saturation = 1.12f;
    float contrast = 1.06f;
    float vignette = 0.18f;
    int32_t autoExp = 1;
    int32_t tonemap = 1;
    bool initialized = false;
    bool dirty = true;
};

CachedLookValues& cached_look_ref() {
    static CachedLookValues sLook;
    if (!sLook.initialized) {
        sLook.initialized = true;
        [[NSNotificationCenter defaultCenter]
            addObserverForName:NSUserDefaultsDidChangeNotification
                        object:nil
                         queue:nil
                    usingBlock:^(NSNotification* /*note*/) {
                        sLook.dirty = true;
                    }];
    }
    if (sLook.dirty) {
        sLook.dirty = false;
        NSUserDefaults* defaults = [NSUserDefaults standardUserDefaults];
        sLook.exposure = [defaults objectForKey:@"metalrtx_exposure"] ? [defaults floatForKey:@"metalrtx_exposure"] : 1.0f;
        sLook.bloom = [defaults objectForKey:@"metalrtx_bloom_strength"] ? [defaults floatForKey:@"metalrtx_bloom_strength"] : 0.35f;
        sLook.saturation = [defaults objectForKey:@"metalrtx_saturation"] ? [defaults floatForKey:@"metalrtx_saturation"] : 1.12f;
        sLook.contrast = [defaults objectForKey:@"metalrtx_contrast"] ? [defaults floatForKey:@"metalrtx_contrast"] : 1.06f;
        sLook.vignette = [defaults objectForKey:@"metalrtx_vignette"] ? [defaults floatForKey:@"metalrtx_vignette"] : 0.18f;
        sLook.autoExp = ([defaults objectForKey:@"metalrtx_auto_exposure"] != nil)
            ? ([defaults boolForKey:@"metalrtx_auto_exposure"] ? 1 : 0) : 1;
        sLook.tonemap = ([defaults objectForKey:@"metalrtx_tonemap"] != nil)
            ? static_cast<int32_t>([defaults integerForKey:@"metalrtx_tonemap"]) : 1;
    }
    return sLook;
}

void run_postprocess(id<MTLDevice> device,
                     id<MTLCommandBuffer> cmd,
                     id<MTLTexture> drawableTex) {
    if (!device || !cmd || !drawableTex ||
        drawableTex.width == 0 || drawableTex.height == 0 ||
        drawableTex.pixelFormat == MTLPixelFormatInvalid ||
        drawableTex.textureType != MTLTextureType2D ||
        drawableTex.sampleCount != 1 || drawableTex.framebufferOnly) {
        return;
    }
    ensure_postprocess(device, drawableTex.width, drawableTex.height, drawableTex.pixelFormat);
    auto& ps = post_state();
    if (!ps.compositePso || !ps.brightPso || !ps.blurPso || !ps.sceneCopy || !ps.bloomA || !ps.bloomB) {
        return;
    }

    // 1. Snapshot rendered game frame into sceneCopy
    id<MTLBlitCommandEncoder> blit = [cmd blitCommandEncoder];
    if (!blit) return;
    [blit copyFromTexture:drawableTex
              sourceSlice:0 sourceLevel:0
             sourceOrigin:MTLOriginMake(0, 0, 0)
               sourceSize:MTLSizeMake(drawableTex.width, drawableTex.height, 1)
                toTexture:ps.sceneCopy
         destinationSlice:0 destinationLevel:0
        destinationOrigin:MTLOriginMake(0, 0, 0)];
    if (ps.histogramBuf) {
        [blit fillBuffer:ps.histogramBuf range:NSMakeRange(0, 256 * sizeof(uint32_t)) value:0];
    }
    [blit endEncoding];

    // Cache NSUserDefaults look settings in memory and refresh only when changed
    // (eliminates per-frame CFPrefsSearchListSource lookups seen in live iPad logs).
    const CachedLookValues& sLook = cached_look_ref();

    PostLook look{};
    look.tint[0] = 1.0f; look.tint[1] = 1.0f; look.tint[2] = 1.0f;
    look.exposure = (sLook.exposure > 0.0f) ? sLook.exposure : 1.0f;
    look.exposure_compensation = 1.0f;
    look.hdr_strength = 0.25f;
    look.saturation = sLook.saturation;
    look.contrast = sLook.contrast;
    look.vignette = sLook.vignette;
    look.bloom_intensity = sLook.bloom;
    look.bloom_threshold = 0.72f;
    look.tonemap = sLook.tonemap; // 0=Reinhard, 1=ACES, 2=AgX, 3=PBR Neutral
    look.auto_exposure = sLook.autoExp;
    look.srgb = 0;

    PostAdapt adapt{ 0.22f, 0.08f, 0.5f, 2.2f };

    // 2. Histogram & auto-exposure compute passes
    if (ps.histPso && ps.adaptPso && ps.histogramBuf && ps.exposureBuf) {
        id<MTLComputeCommandEncoder> ce = [cmd computeCommandEncoder];
        if (ce) {
            [ce setComputePipelineState:ps.histPso];
            [ce setTexture:ps.sceneCopy atIndex:0];
            [ce setBuffer:ps.histogramBuf offset:0 atIndex:0];
            [ce setBytes:&adapt length:sizeof(adapt) atIndex:1];
            NSUInteger gw = (ps.sceneCopy.width + 1) / 2;
            NSUInteger gh = (ps.sceneCopy.height + 1) / 2;
            MTLSize tg = MTLSizeMake(16, 16, 1);
            MTLSize grid = MTLSizeMake((gw + 15) / 16, (gh + 15) / 16, 1);
            [ce dispatchThreadgroups:grid threadsPerThreadgroup:tg];

            [ce setComputePipelineState:ps.adaptPso];
            [ce setBuffer:ps.histogramBuf offset:0 atIndex:0];
            [ce setBytes:&adapt length:sizeof(adapt) atIndex:1];
            [ce setBuffer:ps.exposureBuf offset:0 atIndex:2];
            [ce dispatchThreadgroups:MTLSizeMake(1, 1, 1) threadsPerThreadgroup:MTLSizeMake(1, 1, 1)];
            [ce endEncoding];
        }
    }

    // 3. Bloom passes (skip completely when bloom_intensity <= 0.001 to save GPU bandwidth)
    const bool runBloom = (look.bloom_intensity > 0.001f);
    if (runBloom) {
        MTLRenderPassDescriptor* rpd = [MTLRenderPassDescriptor renderPassDescriptor];
        rpd.colorAttachments[0].texture = ps.bloomA;
        rpd.colorAttachments[0].loadAction = MTLLoadActionDontCare;
        rpd.colorAttachments[0].storeAction = MTLStoreActionStore;
        id<MTLRenderCommandEncoder> enc = [cmd renderCommandEncoderWithDescriptor:rpd];
        if (enc) {
            [enc setRenderPipelineState:ps.brightPso];
            [enc setFragmentTexture:ps.sceneCopy atIndex:0];
            [enc setFragmentBytes:&look length:sizeof(look) atIndex:0];
            [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
            [enc endEncoding];
        }

        float strideH[2] = { 1.0f / static_cast<float>(ps.bloomA.width), 0.0f };
        float strideV[2] = { 0.0f, 1.0f / static_cast<float>(ps.bloomA.height) };
        {
            MTLRenderPassDescriptor* brpd = [MTLRenderPassDescriptor renderPassDescriptor];
            brpd.colorAttachments[0].texture = ps.bloomB;
            brpd.colorAttachments[0].loadAction = MTLLoadActionDontCare;
            brpd.colorAttachments[0].storeAction = MTLStoreActionStore;
            id<MTLRenderCommandEncoder> benc = [cmd renderCommandEncoderWithDescriptor:brpd];
            if (benc) {
                [benc setRenderPipelineState:ps.blurPso];
                [benc setFragmentTexture:ps.bloomA atIndex:0];
                [benc setFragmentBytes:strideH length:sizeof(strideH) atIndex:0];
                [benc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
                [benc endEncoding];
            }
        }
        {
            MTLRenderPassDescriptor* brpd = [MTLRenderPassDescriptor renderPassDescriptor];
            brpd.colorAttachments[0].texture = ps.bloomA;
            brpd.colorAttachments[0].loadAction = MTLLoadActionDontCare;
            brpd.colorAttachments[0].storeAction = MTLStoreActionStore;
            id<MTLRenderCommandEncoder> benc = [cmd renderCommandEncoderWithDescriptor:brpd];
            if (benc) {
                [benc setRenderPipelineState:ps.blurPso];
                [benc setFragmentTexture:ps.bloomB atIndex:0];
                [benc setFragmentBytes:strideV length:sizeof(strideV) atIndex:0];
                [benc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
                [benc endEncoding];
            }
        }
    }

    // 5. Final composite + ACES tonemap + bloom + auto-exposure onto drawable
    {
        MTLRenderPassDescriptor* rpd = [MTLRenderPassDescriptor renderPassDescriptor];
        rpd.colorAttachments[0].texture = drawableTex;
        rpd.colorAttachments[0].loadAction = MTLLoadActionDontCare;
        rpd.colorAttachments[0].storeAction = MTLStoreActionStore;
        id<MTLRenderCommandEncoder> enc = [cmd renderCommandEncoderWithDescriptor:rpd];
        if (enc) {
            [enc setRenderPipelineState:ps.compositePso];
            [enc setFragmentTexture:ps.sceneCopy atIndex:0];
            [enc setFragmentTexture:ps.bloomA atIndex:1];
            [enc setFragmentBytes:&look length:sizeof(look) atIndex:0];
            if (ps.exposureBuf) [enc setFragmentBuffer:ps.exposureBuf offset:0 atIndex:1];
            [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
            [enc endEncoding];
        }
    }
}

} // namespace

MTLPixelFormat to_mtl_pixel_format(metalrtx_iris::ColortexFormat fmt) {
    using F = metalrtx_iris::ColortexFormat;
    switch (fmt) {
        case F::RGBA16F:    return MTLPixelFormatRGBA16Float;
        case F::RGBA32F:    return MTLPixelFormatRGBA32Float;
        case F::R11G11B10F: return MTLPixelFormatRG11B10Float;
        case F::RGB16F:     return MTLPixelFormatRGBA16Float;
        case F::RG16F:      return MTLPixelFormatRG16Float;
        case F::RG32F:      return MTLPixelFormatRG32Float;
        case F::R16F:       return MTLPixelFormatR16Float;
        case F::R32F:       return MTLPixelFormatR32Float;
        case F::RGB8:       return MTLPixelFormatRGBA8Unorm;
        case F::RGBA8:
        default:            return MTLPixelFormatRGBA8Unorm;
    }
}

MetalRenderer& MetalRenderer::shared() {
    static MetalRenderer instance;
    return instance;
}

void MetalRenderer::set_device(id<MTLDevice> device) {
    if (!device || device_ == device) return;
    device_ = device;
    pipeline_cache_ = [NSMutableDictionary dictionary];
    compute_cache_ = [NSMutableDictionary dictionary];
    for (int i = 0; i < 3; ++i) {
        uniform_ring_[i] = [device_ newBufferWithLength:sizeof(metalrtx_iris::IrisFrameUniforms)
                                                options:MTLResourceStorageModeShared];
        plain_uniform_ring_[i] = [device_ newBufferWithLength:4096
                                                      options:MTLResourceStorageModeShared];
    }
}

void MetalRenderer::get_iris_compile_counts(int& out_ok, int& out_total) const {
    std::lock_guard<std::mutex> lock(state_mutex_);
    int ok = 0;
    int total = 0;
    for (const auto& kv : translated_pass_cache_) {
        ++total;
        if (kv.second.valid) ++ok;
    }
    for (const auto& kv : translated_compute_cache_) {
        ++total;
        if (kv.second.valid) ++ok;
    }
    out_ok = ok;
    out_total = total;
}

void MetalRenderer::configure_plan(const metalrtx_iris::IrisPipelinePlan& plan) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    gles_.configure(plan);
    has_pack_files_ = false;
    world_diagnostics_logged_ = false;
    pack_files_ = metalrtx_iris::IrisFiles{};
    option_overrides_.clear();
    shadow_res_ = plan.directives.shadow_map_resolution;
    width_ = 0;
    height_ = 0;
    translated_pass_cache_.clear();
    translated_world_cache_.clear();
    translated_compute_cache_.clear();
    if (pipeline_cache_) {
        [pipeline_cache_ removeAllObjects];
    }
    if (compute_cache_) {
        [compute_cache_ removeAllObjects];
    }
}

void MetalRenderer::configure_plan(const metalrtx_iris::IrisPipelinePlan& plan,
                                   const metalrtx_iris::IrisFiles& files,
                                   const std::map<std::string, std::string>& option_overrides) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    gles_.configure(plan);
    gles_.uniforms().set_properties(files.shaders_properties);
    pack_files_ = files;
    option_overrides_ = option_overrides;
    has_pack_files_ = true;
    world_diagnostics_logged_ = false;
    shadow_res_ = plan.directives.shadow_map_resolution;
    width_ = 0;
    height_ = 0;
    translated_pass_cache_.clear();
    translated_world_cache_.clear();
    translated_compute_cache_.clear();
    if (pipeline_cache_) [pipeline_cache_ removeAllObjects];
    if (compute_cache_) [compute_cache_ removeAllObjects];
}

void MetalRenderer::set_scene_depth(id<MTLTexture> depth_tex) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    last_scene_depth_ = depth_tex;
}

void MetalRenderer::set_dimension(int dimension) {
    std::lock_guard<std::mutex> lock(state_mutex_);
    if (dimension < 0 || dimension > 2 || dimension == current_dimension_) return;
    current_dimension_ = dimension;
    if (!has_pack_files_) return;
    auto replanned = metalrtx_iris::plan_pipeline(pack_files_, dimension, option_overrides_);
    gles_.configure(replanned);
    gles_.uniforms().set_properties(pack_files_.shaders_properties);
    shadow_res_ = replanned.directives.shadow_map_resolution;
    width_ = 0;
    height_ = 0;
    needs_initial_clear_ = true;
    world_diagnostics_logged_ = false;
    translated_pass_cache_.clear();
    translated_world_cache_.clear();
    translated_compute_cache_.clear();
    if (pipeline_cache_) {
        [pipeline_cache_ removeAllObjects];
    }
    if (compute_cache_) {
        [compute_cache_ removeAllObjects];
    }
    autolog::log_line("DIM", "Switched Iris pipeline to dimension=" + std::to_string(dimension) +
                             " stages=" + std::to_string(replanned.stages.size()));
}

void MetalRenderer::current_look_values(float& exposure, float& bloom, float& saturation,
                                        float& contrast, float& vignette) const {
    const CachedLookValues& lk = cached_look_ref();
    exposure = lk.exposure;
    bloom = lk.bloom;
    saturation = lk.saturation;
    contrast = lk.contrast;
    vignette = lk.vignette;
}

void MetalRenderer::ensure_noise_and_sampler() {
    if (!device_) return;
    if (!linear_repeat_sampler_) {
        MTLSamplerDescriptor* sd = [[MTLSamplerDescriptor alloc] init];
        sd.minFilter = MTLSamplerMinMagFilterLinear;
        sd.magFilter = MTLSamplerMinMagFilterLinear;
        sd.mipFilter = MTLSamplerMipFilterNotMipmapped;
        sd.sAddressMode = MTLSamplerAddressModeRepeat;
        sd.tAddressMode = MTLSamplerAddressModeRepeat;
        sd.rAddressMode = MTLSamplerAddressModeRepeat;
        linear_repeat_sampler_ = [device_ newSamplerStateWithDescriptor:sd];
    }
    if (!shadow_compare_sampler_) {
        MTLSamplerDescriptor* cd = [[MTLSamplerDescriptor alloc] init];
        cd.minFilter = MTLSamplerMinMagFilterLinear;
        cd.magFilter = MTLSamplerMinMagFilterLinear;
        cd.sAddressMode = MTLSamplerAddressModeClampToEdge;
        cd.tAddressMode = MTLSamplerAddressModeClampToEdge;
        cd.compareFunction = MTLCompareFunctionLessEqual;
        shadow_compare_sampler_ = [device_ newSamplerStateWithDescriptor:cd];
    }
    if (!noisetex_) {
        constexpr NSUInteger kSize = 256;
        auto pixels = metalrtx_iris::generate_tileable_noise_rgba8(kSize, 0x9E3779B9u);
        MTLTextureDescriptor* nd = [MTLTextureDescriptor
            texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:kSize height:kSize mipmapped:NO];
        nd.usage = MTLTextureUsageShaderRead;
        nd.storageMode = MTLStorageModeShared;
        id<MTLTexture> tex = [device_ newTextureWithDescriptor:nd];
        if (tex) {
            [tex replaceRegion:MTLRegionMake2D(0, 0, kSize, kSize)
                   mipmapLevel:0
                     withBytes:pixels.data()
                   bytesPerRow:kSize * 4];
            noisetex_ = tex;
        }
    }
    auto make_1x1 = [&](uint8_t r, uint8_t g, uint8_t b, uint8_t a) -> id<MTLTexture> {
        MTLTextureDescriptor* td = [MTLTextureDescriptor
            texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:1 height:1 mipmapped:NO];
        td.usage = MTLTextureUsageShaderRead;
        td.storageMode = MTLStorageModeShared;
        id<MTLTexture> t = [device_ newTextureWithDescriptor:td];
        if (t) {
            uint8_t px[4] = { r, g, b, a };
            [t replaceRegion:MTLRegionMake2D(0, 0, 1, 1) mipmapLevel:0 withBytes:px bytesPerRow:4];
        }
        return t;
    };
    if (!flat_normal_tex_) flat_normal_tex_ = make_1x1(128, 128, 255, 255);
    if (!default_spec_tex_) default_spec_tex_ = make_1x1(0, 0, 0, 0);
    if (!lightmap_tex_) lightmap_tex_ = make_1x1(240, 240, 240, 255);
    if (!white_tex_) white_tex_ = make_1x1(255, 255, 255, 255);
    if (!shadowcolor_[0]) shadowcolor_[0] = make_1x1(255, 255, 255, 255);
    if (!shadowcolor_[1]) shadowcolor_[1] = make_1x1(255, 255, 255, 255);
}

void MetalRenderer::prewarm_world_stage_diagnostics_locked() {
    if (world_diagnostics_logged_ || !has_pack_files_) return;
    world_diagnostics_logged_ = true;
    static const char* kWorldStages[] = {
        "shadow", "gbuffers_skybasic", "gbuffers_terrain",
        "gbuffers_water", "gbuffers_entities", "gbuffers_weather",
    };
    for (const char* sname : kWorldStages) {
        const auto* spec = gles_.plan().find_stage(sname);
        if (!spec || spec->vertex_source.empty() || spec->fragment_source.empty()) continue;
        try {
            metalrtx_iris::GlslPreprocessor vpp;
            metalrtx_iris::configure_iris_preprocessor(vpp, pack_files_, option_overrides_);
            metalrtx_iris::TranslatedShader vert;
            std::string verr;
            if (!metalrtx_iris::translate_iris_shader(
                    spec->vertex_source, metalrtx_iris::ShaderStage::Vertex,
                    spec->name + ".vsh", vpp, vert, verr) || !vert.used_spirv_cross) {
                autolog::log_line("IRIS_WORLD_VERR", spec->name + ".vsh: " + (verr.empty() ? "no MSL" : verr));
                continue;
            }
            std::map<std::string, uint32_t> locMap;
            for (const auto& v : vert.varyings) locMap[v.name] = v.location;
            metalrtx_iris::GlslPreprocessor fpp;
            metalrtx_iris::configure_iris_preprocessor(fpp, pack_files_, option_overrides_);
            metalrtx_iris::TranslatedShader frag;
            std::string ferr;
            if (!metalrtx_iris::translate_iris_shader(
                    spec->fragment_source, metalrtx_iris::ShaderStage::Fragment,
                    spec->name + ".fsh", fpp, frag, ferr, &locMap) || !frag.used_spirv_cross) {
                autolog::log_line("IRIS_WORLD_FERR", spec->name + ".fsh: " + (ferr.empty() ? "no MSL" : ferr));
                continue;
            }
            CachedIrisPassProgram wp;
            wp.vertex_msl = metalrtx_iris::metal_share_samplers(vert.metal_msl_source, 16);
            wp.fragment_msl = metalrtx_iris::metal_share_samplers(frag.metal_msl_source, 16);
            wp.sampler_bindings = std::move(frag.sampler_bindings);
            wp.plain_uniform_fields = std::move(frag.plain_uniform_fields);
            wp.plain_uniform_size = frag.plain_uniform_size;
            wp.has_plain_uniforms = frag.has_plain_uniforms;
            wp.iris_ubo_slot = metalrtx_iris::find_msl_uniform_buffer_slot(wp.fragment_msl, "MLIrisUniforms");
            wp.plain_ubo_slot = metalrtx_iris::find_msl_uniform_buffer_slot(wp.fragment_msl, "MLPlainUniforms");
            wp.valid = true;
            translated_world_cache_[spec->name] = std::move(wp);
            autolog::log_line("IRIS_WORLD_OK", spec->name + " (" +
                              std::to_string(locMap.size()) + " matched varyings)");
        } catch (const std::exception& ex) {
            autolog::log_line("IRIS_WORLD_EXC", std::string(sname) + ": " + ex.what());
        } catch (...) {
            autolog::log_line("IRIS_WORLD_EXC", std::string(sname) + ": unknown exception");
        }
    }

    // Diagnose and cache compute stages (shadowcomp, prepare*.csh, deferred*.csh, composite*.csh)
    for (const auto& st : gles_.plan().stages) {
        if (!st.enabled || st.compute_source.empty()) continue;
        CachedIrisPassProgram cp;
        try {
            metalrtx_iris::GlslPreprocessor cpp;
            metalrtx_iris::configure_iris_preprocessor(cpp, pack_files_, option_overrides_);
            metalrtx_iris::TranslatedShader comp;
            std::string cerr;
            if (metalrtx_iris::translate_iris_shader(
                    st.compute_source, metalrtx_iris::ShaderStage::Compute,
                    st.name + ".csh", cpp, comp, cerr) && comp.used_spirv_cross &&
                !comp.metal_msl_source.empty()) {
                cp.fragment_msl = metalrtx_iris::metal_share_samplers(comp.metal_msl_source, 16);
                cp.sampler_bindings = std::move(comp.sampler_bindings);
                cp.plain_uniform_fields = std::move(comp.plain_uniform_fields);
                cp.plain_uniform_size = comp.plain_uniform_size;
                cp.has_plain_uniforms = comp.has_plain_uniforms;
                cp.iris_ubo_slot = metalrtx_iris::find_msl_uniform_buffer_slot(cp.fragment_msl, "MLIrisUniforms");
                cp.plain_ubo_slot = metalrtx_iris::find_msl_uniform_buffer_slot(cp.fragment_msl, "MLPlainUniforms");
                cp.valid = true;
                autolog::log_line("IRIS_COMP_OK", st.name + ".csh -> " +
                                  std::to_string(cp.fragment_msl.size()) + "B MSL");
            } else {
                autolog::log_line("IRIS_COMP_ERR", st.name + ".csh: " + (cerr.empty() ? "no MSL" : cerr));
            }
        } catch (const std::exception& ex) {
            autolog::log_line("IRIS_COMP_EXC", st.name + ": " + ex.what());
        } catch (...) {
            autolog::log_line("IRIS_COMP_EXC", st.name + ": unknown exception");
        }
        translated_compute_cache_[st.name] = std::move(cp);
    }
}

void MetalRenderer::ensure_targets(NSUInteger width, NSUInteger height) {
    if (!device_ || width == 0 || height == 0) return;
    if (width_ == width && height_ == height && colortex_a_[0] != nil) return;
    width_ = width;
    height_ = height;

    for (int i = 0; i < 16; ++i) {
        const auto& slot = gles_.color_target(i);
        MTLTextureDescriptor* desc = [MTLTextureDescriptor
            texture2DDescriptorWithPixelFormat:to_mtl_pixel_format(slot.format)
                                         width:width
                                        height:height
                                     mipmapped:slot.mipmap ? YES : NO];
        desc.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
        desc.storageMode = MTLStorageModePrivate;
        colortex_a_[i] = [device_ newTextureWithDescriptor:desc];
        colortex_b_[i] = [device_ newTextureWithDescriptor:desc];
    }

    MTLTextureDescriptor* depth_desc = [MTLTextureDescriptor
        texture2DDescriptorWithPixelFormat:MTLPixelFormatDepth32Float
                                     width:width
                                    height:height
                                 mipmapped:NO];
    depth_desc.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    depth_desc.storageMode = MTLStorageModePrivate;
    for (int i = 0; i < 3; ++i) {
        depthtex_[i] = [device_ newTextureWithDescriptor:depth_desc];
    }

    NSUInteger sr = static_cast<NSUInteger>(shadow_res_ > 0 ? shadow_res_ : 2048);
    MTLTextureDescriptor* shadow_desc = [MTLTextureDescriptor
        texture2DDescriptorWithPixelFormat:MTLPixelFormatDepth32Float
                                     width:sr
                                    height:sr
                                 mipmapped:NO];
    shadow_desc.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    shadow_desc.storageMode = MTLStorageModePrivate;
    for (int i = 0; i < 2; ++i) {
        shadowtex_[i] = [device_ newTextureWithDescriptor:shadow_desc];
    }
    needs_initial_clear_ = true;
}

id<MTLRenderPipelineState> MetalRenderer::pipeline_for(const std::string& cache_key,
                                                       NSString* msl_source,
                                                       NSString* vertex_entry,
                                                       NSString* fragment_entry,
                                                       MTLPixelFormat color_format,
                                                       MTLPixelFormat depth_format) {
    if (!device_ || !msl_source) return nil;
    NSString* key = [NSString stringWithUTF8String:cache_key.c_str()];
    id<MTLRenderPipelineState> cached = pipeline_cache_[key];
    if (cached) return cached;

    NSError* err = nil;
    id<MTLLibrary> lib = [device_ newLibraryWithSource:msl_source options:nil error:&err];
    if (!lib) {
        std::string errStr = (err && err.localizedDescription && err.localizedDescription.UTF8String)
            ? err.localizedDescription.UTF8String : "unknown";
        autolog::log_line("MSL_ERR", cache_key + ": " + errStr);
#ifdef METALRTX_ENABLE_LOGGING
        os_log_error(metalrtx::log(), "MSL compile failed (%{public}@): %{public}@", key, err);
#endif
        return nil;
    }
    id<MTLFunction> vfn = [lib newFunctionWithName:vertex_entry];
    id<MTLFunction> ffn = [lib newFunctionWithName:fragment_entry];
    if (!vfn || !ffn) return nil;

    MTLRenderPipelineDescriptor* pso_desc = [[MTLRenderPipelineDescriptor alloc] init];
    pso_desc.vertexFunction = vfn;
    pso_desc.fragmentFunction = ffn;
    pso_desc.colorAttachments[0].pixelFormat = color_format;
    pso_desc.depthAttachmentPixelFormat = depth_format;
    auto& ps = post_state();
    if (@available(iOS 14.0, *)) {
        if (ps.binaryArchive) {
            pso_desc.binaryArchives = @[ ps.binaryArchive ];
        }
    }

    id<MTLRenderPipelineState> pso = [device_ newRenderPipelineStateWithDescriptor:pso_desc error:&err];
    if (!pso) return nil;
    if (@available(iOS 14.0, *)) {
        if (ps.binaryArchive && ps.archiveURL) {
            NSError* perr = nil;
            if ([ps.binaryArchive addRenderPipelineFunctionsWithDescriptor:pso_desc error:&perr]) {
                NSError* serr = nil;
                [ps.binaryArchive serializeToURL:ps.archiveURL error:&serr];
            }
        }
    }
    pipeline_cache_[key] = pso;
    return pso;
}

id<MTLRenderPipelineState> MetalRenderer::pipeline_for_pair(const std::string& cache_key,
                                                            NSString* vert_msl,
                                                            NSString* vert_entry,
                                                            NSString* frag_msl,
                                                            NSString* frag_entry,
                                                            const std::vector<MTLPixelFormat>& color_formats,
                                                            MTLPixelFormat depth_format) {
    if (!device_ || !vert_msl || !frag_msl || color_formats.empty()) return nil;
    NSString* key = [NSString stringWithUTF8String:cache_key.c_str()];
    id<MTLRenderPipelineState> cached = pipeline_cache_[key];
    if (cached) return cached;

    NSError* err = nil;
    id<MTLLibrary> vlib = [device_ newLibraryWithSource:vert_msl options:nil error:&err];
    if (!vlib) {
        std::string es = (err && err.localizedDescription && err.localizedDescription.UTF8String)
            ? err.localizedDescription.UTF8String : "vert compile error";
        autolog::log_line("MSL_VERR", cache_key + ": " + es);
        return nil;
    }
    err = nil;
    id<MTLLibrary> flib = [device_ newLibraryWithSource:frag_msl options:nil error:&err];
    if (!flib) {
        std::string es = (err && err.localizedDescription && err.localizedDescription.UTF8String)
            ? err.localizedDescription.UTF8String : "frag compile error";
        autolog::log_line("MSL_FERR", cache_key + ": " + es);
        return nil;
    }

    id<MTLFunction> vfn = [vlib newFunctionWithName:vert_entry];
    id<MTLFunction> ffn = [flib newFunctionWithName:frag_entry];
    if (!vfn || !ffn) {
        autolog::log_line("MSL_ENTRY", cache_key + ": missing entry function");
        return nil;
    }

    MTLRenderPipelineDescriptor* pso_desc = [[MTLRenderPipelineDescriptor alloc] init];
    pso_desc.vertexFunction = vfn;
    pso_desc.fragmentFunction = ffn;
    NSUInteger numAtt = std::min<NSUInteger>(color_formats.size(), 8);
    for (NSUInteger i = 0; i < numAtt; ++i) {
        pso_desc.colorAttachments[i].pixelFormat = color_formats[i];
    }
    pso_desc.depthAttachmentPixelFormat = depth_format;
    auto& ps = post_state();
    if (@available(iOS 14.0, *)) {
        if (ps.binaryArchive) {
            pso_desc.binaryArchives = @[ ps.binaryArchive ];
        }
    }

    err = nil;
    id<MTLRenderPipelineState> pso = [device_ newRenderPipelineStateWithDescriptor:pso_desc error:&err];
    if (!pso) {
        std::string es = (err && err.localizedDescription && err.localizedDescription.UTF8String)
            ? err.localizedDescription.UTF8String : "pso link error";
        autolog::log_line("PSO_ERR", cache_key + ": " + es);
        return nil;
    }
    if (@available(iOS 14.0, *)) {
        if (ps.binaryArchive && ps.archiveURL) {
            NSError* perr = nil;
            if ([ps.binaryArchive addRenderPipelineFunctionsWithDescriptor:pso_desc error:&perr]) {
                NSError* serr = nil;
                [ps.binaryArchive serializeToURL:ps.archiveURL error:&serr];
            }
        }
    }
    pipeline_cache_[key] = pso;
    return pso;
}

id<MTLComputePipelineState> MetalRenderer::compute_pipeline_for(const std::string& cache_key,
                                                                NSString* comp_msl,
                                                                NSString* comp_entry) {
    if (!device_ || !comp_msl || !comp_entry) return nil;
    NSString* key = [NSString stringWithUTF8String:cache_key.c_str()];
    id<MTLComputePipelineState> cached = compute_cache_[key];
    if (cached) return cached;

    NSError* err = nil;
    id<MTLLibrary> lib = [device_ newLibraryWithSource:comp_msl options:nil error:&err];
    if (!lib) {
        std::string es = (err && err.localizedDescription && err.localizedDescription.UTF8String)
            ? err.localizedDescription.UTF8String : "comp compile error";
        autolog::log_line("MSL_CERR", cache_key + ": " + es);
        return nil;
    }
    id<MTLFunction> fn = [lib newFunctionWithName:comp_entry];
    if (!fn) return nil;
    err = nil;
    id<MTLComputePipelineState> pso = [device_ newComputePipelineStateWithFunction:fn error:&err];
    if (!pso) return nil;
    compute_cache_[key] = pso;
    return pso;
}

id<MTLTexture> MetalRenderer::colortex(int index, bool read_alt) const {
    if (index < 0 || index >= 16) return nil;
    bool use_b = gles_.is_color_target_flipped(index) ^ read_alt;
    return use_b ? colortex_b_[index] : colortex_a_[index];
}

id<MTLTexture> MetalRenderer::depthtex(int index) const {
    return (index >= 0 && index < 3) ? depthtex_[index] : nil;
}

id<MTLTexture> MetalRenderer::shadowtex(int index) const {
    return (index >= 0 && index < 2) ? shadowtex_[index] : nil;
}

void MetalRenderer::execute_frame_passes(id<MTLCommandBuffer> command_buffer,
                                         id<MTLTexture> drawable_texture,
                                         const metalrtx_iris::FrameInputs& inputs) {
    if (!device_ || !command_buffer || !drawable_texture) return;

    bool irisFinalRan = false;
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        auto schedule = gles_.build_frame_schedule();
        if (!schedule.empty()) {
            ensure_targets(drawable_texture.width, drawable_texture.height);
            ensure_noise_and_sampler();
            ensure_postprocess(device_, drawable_texture.width, drawable_texture.height, drawable_texture.pixelFormat);
            prewarm_world_stage_diagnostics_locked();
            gles_.uniforms().update_frame(inputs);
            const NSUInteger slotIdx = frame_slot_;
            id<MTLBuffer> ubuf = uniform_ring_[slotIdx];
            id<MTLBuffer> pbuf = plain_uniform_ring_[slotIdx];
            frame_slot_ = (frame_slot_ + 1) % 3;
            if (ubuf) {
                std::memcpy(ubuf.contents, &gles_.uniforms().gpu_uniforms(), sizeof(metalrtx_iris::IrisFrameUniforms));
            }

            // Clear unpopulated Iris color/depth targets so MTLStorageModePrivate garbage
            // never leaks into deferred, bloom, auto-exposure, or final passes.
            auto clear_color_tex = [&](id<MTLTexture> tex, double r, double g, double b, double a) {
                if (!tex) return;
                MTLRenderPassDescriptor* crpd = [MTLRenderPassDescriptor renderPassDescriptor];
                crpd.colorAttachments[0].texture = tex;
                crpd.colorAttachments[0].loadAction = MTLLoadActionClear;
                crpd.colorAttachments[0].storeAction = MTLStoreActionStore;
                crpd.colorAttachments[0].clearColor = MTLClearColorMake(r, g, b, a);
                id<MTLRenderCommandEncoder> cenc = [command_buffer renderCommandEncoderWithDescriptor:crpd];
                if (cenc) [cenc endEncoding];
            };
            auto clear_depth_tex = [&](id<MTLTexture> tex, double d) {
                if (!tex) return;
                MTLRenderPassDescriptor* drpd = [MTLRenderPassDescriptor renderPassDescriptor];
                drpd.depthAttachment.texture = tex;
                drpd.depthAttachment.loadAction = MTLLoadActionClear;
                drpd.depthAttachment.storeAction = MTLStoreActionStore;
                drpd.depthAttachment.clearDepth = d;
                id<MTLRenderCommandEncoder> denc = [command_buffer renderCommandEncoderWithDescriptor:drpd];
                if (denc) [denc endEncoding];
            };

            if (needs_initial_clear_) {
                needs_initial_clear_ = false;
                for (int i = 0; i < 16; ++i) {
                    const bool is_norm = (i == 6);
                    clear_color_tex(colortex_a_[i], is_norm ? 0.5 : 0.0, is_norm ? 0.5 : 0.0, is_norm ? 1.0 : 0.0, 1.0);
                    clear_color_tex(colortex_b_[i], is_norm ? 0.5 : 0.0, is_norm ? 0.5 : 0.0, is_norm ? 1.0 : 0.0, 1.0);
                }
                for (int i = 0; i < 2; ++i) clear_depth_tex(shadowtex_[i], 1.0);
            }
            for (int i = 1; i <= 7; ++i) {
                const bool is_norm = (i == 6);
                clear_color_tex(colortex(i, false), is_norm ? 0.5 : 0.0, is_norm ? 0.5 : 0.0, is_norm ? 1.0 : 0.0, 1.0);
            }
            for (int i = 0; i < 3; ++i) {
                clear_depth_tex(depthtex_[i], 1.0);
            }

            // Seed colortex0 via fullscreen render-pass copy (with MTLLoadActionClear first)
            // so BGRA8Unorm (format=80) converts cleanly into RGBA8Unorm / RGBA16Float / RG11B10Float.
            id<MTLTexture> dst0 = colortex(0, false);
            if (dst0 && dst0.width > 0 && dst0.height > 0 &&
                drawable_texture.textureType == MTLTextureType2D &&
                !drawable_texture.framebufferOnly) {
                std::string copyKey = "metalrtx_copy_" + std::to_string(static_cast<uint32_t>(dst0.pixelFormat));
                id<MTLRenderPipelineState> copyPso = pipeline_for(
                    copyKey,
                    [NSString stringWithUTF8String:kPostProcessMSL],
                    @"metalrtx_corner",
                    @"metalrtx_copy",
                    dst0.pixelFormat,
                    MTLPixelFormatInvalid);
                if (copyPso) {
                    MTLRenderPassDescriptor* cpRpd = [MTLRenderPassDescriptor renderPassDescriptor];
                    cpRpd.colorAttachments[0].texture = dst0;
                    cpRpd.colorAttachments[0].loadAction = MTLLoadActionClear;
                    cpRpd.colorAttachments[0].clearColor = MTLClearColorMake(0.0, 0.0, 0.0, 1.0);
                    cpRpd.colorAttachments[0].storeAction = MTLStoreActionStore;
                    id<MTLRenderCommandEncoder> cpEnc = [command_buffer renderCommandEncoderWithDescriptor:cpRpd];
                    if (cpEnc) {
                        [cpEnc setRenderPipelineState:copyPso];
                        [cpEnc setFragmentTexture:drawable_texture atIndex:0];
                        [cpEnc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
                        [cpEnc endEncoding];
                    }
                }
            }

            // Dispatch compiled compute stages (e.g. shadowcomp.csh) when active and safe to bind.
            for (const auto& ckv : translated_compute_cache_) {
                if (!ckv.second.valid || ckv.second.fragment_msl.empty()) continue;
                // Skip 3D voxel-grid compute shaders until 3D voxel/lightmap textures are allocated.
                if (ckv.second.fragment_msl.find("texture3d<") != std::string::npos) continue;
                id<MTLComputePipelineState> cpso = compute_pipeline_for(
                    "comp_" + ckv.first,
                    [NSString stringWithUTF8String:ckv.second.fragment_msl.c_str()],
                    @"main0");
                if (!cpso) continue;
                id<MTLComputeCommandEncoder> cenc = [command_buffer computeCommandEncoder];
                if (!cenc) continue;
                [cenc setComputePipelineState:cpso];
                if (ubuf && ckv.second.iris_ubo_slot >= 0 && ckv.second.iris_ubo_slot < 31) {
                    [cenc setBuffer:ubuf offset:0 atIndex:static_cast<NSUInteger>(ckv.second.iris_ubo_slot)];
                }
                if (ckv.second.has_plain_uniforms && ckv.second.plain_ubo_slot >= 0 &&
                    ckv.second.plain_ubo_slot < 31 && ckv.second.plain_uniform_size <= 4096u) {
                    std::vector<uint8_t> cplain;
                    metalrtx_iris::fill_plain_uniform_buffer(
                        ckv.second.plain_uniform_fields, ckv.second.plain_uniform_size,
                        gles_.uniforms().all_values(), cplain);
                    if (!cplain.empty() && cplain.size() <= 4096u) {
                        [cenc setBytes:cplain.data() length:cplain.size()
                               atIndex:static_cast<NSUInteger>(ckv.second.plain_ubo_slot)];
                    }
                }
                NSUInteger tgX = std::min<NSUInteger>(8, std::max<NSUInteger>(1, cpso.threadExecutionWidth));
                NSUInteger tgY = std::min<NSUInteger>(8, std::max<NSUInteger>(1, cpso.maxTotalThreadsPerThreadgroup / tgX));
                NSUInteger gridX = std::max<NSUInteger>(1, (drawable_texture.width / 16 + tgX - 1) / tgX);
                NSUInteger gridY = std::max<NSUInteger>(1, (drawable_texture.height / 16 + tgY - 1) / tgY);
                [cenc dispatchThreadgroups:MTLSizeMake(gridX, gridY, 1)
                     threadsPerThreadgroup:MTLSizeMake(tgX, tgY, 1)];
                [cenc endEncoding];
            }

            for (const auto& pass : schedule) {
        if (pass.phase != metalrtx_iris::StagePhase::Deferred &&
            pass.phase != metalrtx_iris::StagePhase::Composite &&
            pass.phase != metalrtx_iris::StagePhase::Final) {
            continue;
        }
        const auto* spec = gles_.plan().find_stage(pass.stage_name);
        if (!spec || spec->fragment_source.empty()) continue;

        CachedIrisPassProgram prog;
        auto cached_it = translated_pass_cache_.find(spec->name);
        if (cached_it != translated_pass_cache_.end()) {
            prog = cached_it->second;
        } else {
            try {
                metalrtx_iris::GlslPreprocessor pp;
                if (has_pack_files_) {
                    metalrtx_iris::configure_iris_preprocessor(pp, pack_files_, option_overrides_);
                }
                metalrtx_iris::TranslatedShader frag;
                std::string err;
                if (metalrtx_iris::translate_iris_shader(
                        spec->fragment_source,
                        metalrtx_iris::ShaderStage::Fragment,
                        spec->name + ".fsh",
                        pp, frag, err) && frag.used_spirv_cross &&
                    !frag.metal_msl_source.empty() && !frag.fullscreen_vert_msl.empty()) {
                    prog.vertex_msl = std::move(frag.fullscreen_vert_msl);
                    prog.fragment_msl = metalrtx_iris::metal_share_samplers(frag.metal_msl_source, 16);
                    prog.sampler_bindings = std::move(frag.sampler_bindings);
                    prog.plain_uniform_fields = std::move(frag.plain_uniform_fields);
                    prog.plain_uniform_size = frag.plain_uniform_size;
                    prog.has_plain_uniforms = frag.has_plain_uniforms;
                    prog.iris_ubo_slot = metalrtx_iris::find_msl_uniform_buffer_slot(prog.fragment_msl, "MLIrisUniforms");
                    prog.plain_ubo_slot = metalrtx_iris::find_msl_uniform_buffer_slot(prog.fragment_msl, "MLPlainUniforms");
                    prog.valid = true;
                    autolog::log_line("IRIS_OK", spec->name + ".fsh -> " +
                                      std::to_string(prog.fragment_msl.size()) + "B MSL, " +
                                      std::to_string(prog.sampler_bindings.size()) + " samplers, " +
                                      std::to_string(prog.plain_uniform_fields.size()) + " plain uniforms");
                    // Temporary diagnostic mapping once per pass per pack load.
                    std::string outs_str;
                    for (size_t oi = 0; oi < pass.color_outputs.size(); ++oi) {
                        if (oi > 0) outs_str += ",";
                        outs_str += std::to_string(pass.color_outputs[oi]);
                    }
                    std::string smp_str;
                    for (size_t si = 0; si < prog.sampler_bindings.size(); ++si) {
                        if (si > 0) smp_str += ", ";
                        const auto& sb = prog.sampler_bindings[si];
                        smp_str += sb.name + "->tex(" + std::to_string(sb.binding) + ")";
                        if (sb.sampler_slot != 0xFFFFFFFFu) {
                            smp_str += "/smp(" + std::to_string(sb.sampler_slot) + ")";
                        }
                    }
                    autolog::log_line("IRIS_BIND", spec->name +
                                      " color_outputs=[" + outs_str + "]" +
                                      " iris_ubo=" + std::to_string(prog.iris_ubo_slot) +
                                      " plain_ubo=" + std::to_string(prog.plain_ubo_slot) +
                                      " samplers=[" + smp_str + "]");
                } else {
                    autolog::log_line("IRIS_ERR", spec->name + ".fsh: " +
                                      (err.empty() ? "no SPIRV-Cross output" : err));
                }
            } catch (const std::exception& ex) {
                autolog::log_line("IRIS_EXC", spec->name + ": " + ex.what());
            } catch (...) {
                autolog::log_line("IRIS_EXC", spec->name + ": unknown exception");
            }
            translated_pass_cache_[spec->name] = prog;
        }
        if (!prog.valid) continue;

        std::vector<id<MTLTexture>> targets;
        std::vector<MTLPixelFormat> formats;
        if (pass.phase == metalrtx_iris::StagePhase::Final || pass.color_outputs.empty()) {
            targets.push_back(drawable_texture);
            formats.push_back(drawable_texture.pixelFormat);
        } else {
            size_t count = std::min<size_t>(pass.color_outputs.size(), 8);
            for (size_t i = 0; i < count; ++i) {
                id<MTLTexture> t = colortex(pass.color_outputs[i], true);
                if (!t) break;
                targets.push_back(t);
                formats.push_back(t.pixelFormat);
            }
        }
        if (targets.empty()) continue;

        metalrtx_iris::CacheKeyBuilder ck;
        ck.update_string(spec->name);
        ck.update_string(prog.fragment_msl);
        for (MTLPixelFormat pf : formats) ck.update_u32(static_cast<uint32_t>(pf));

        id<MTLRenderPipelineState> pso = pipeline_for_pair(
            ck.hex(),
            [NSString stringWithUTF8String:prog.vertex_msl.c_str()],
            @"metalrtx_fs_vert",
            [NSString stringWithUTF8String:prog.fragment_msl.c_str()],
            @"main0",
            formats,
            MTLPixelFormatInvalid);
        if (!pso) continue;

        MTLRenderPassDescriptor* rpd = [MTLRenderPassDescriptor renderPassDescriptor];
        for (size_t i = 0; i < targets.size(); ++i) {
            rpd.colorAttachments[i].texture = targets[i];
            rpd.colorAttachments[i].loadAction = (pass.phase == metalrtx_iris::StagePhase::Final)
                ? MTLLoadActionLoad : MTLLoadActionDontCare;
            rpd.colorAttachments[i].storeAction = MTLStoreActionStore;
        }

        id<MTLRenderCommandEncoder> enc = [command_buffer renderCommandEncoderWithDescriptor:rpd];
        if (!enc) continue;
        [enc setRenderPipelineState:pso];
        if (ubuf && prog.iris_ubo_slot >= 0 && prog.iris_ubo_slot < 31) {
            [enc setFragmentBuffer:ubuf offset:0 atIndex:static_cast<NSUInteger>(prog.iris_ubo_slot)];
        }
        if (prog.has_plain_uniforms && prog.plain_ubo_slot >= 0 && prog.plain_ubo_slot < 31 &&
            prog.plain_uniform_size <= 4096u) {
            std::vector<uint8_t> plainBytes;
            metalrtx_iris::fill_plain_uniform_buffer(
                prog.plain_uniform_fields,
                prog.plain_uniform_size,
                gles_.uniforms().all_values(),
                plainBytes);
            if (!plainBytes.empty() && plainBytes.size() <= 4096u) {
                // Inline bytes snapshot avoids CPU/GPU overwrites across multiple passes per frame.
                [enc setFragmentBytes:plainBytes.data()
                               length:plainBytes.size()
                              atIndex:static_cast<NSUInteger>(prog.plain_ubo_slot)];
            }
        } else if (prog.has_plain_uniforms && pbuf && prog.plain_ubo_slot >= 0 && prog.plain_ubo_slot < 31 &&
                   prog.plain_uniform_size <= pbuf.length) {
            std::vector<uint8_t> plainBytes;
            metalrtx_iris::fill_plain_uniform_buffer(
                prog.plain_uniform_fields,
                prog.plain_uniform_size,
                gles_.uniforms().all_values(),
                plainBytes);
            if (plainBytes.size() <= pbuf.length) {
                std::memcpy(pbuf.contents, plainBytes.data(), plainBytes.size());
                [enc setFragmentBuffer:pbuf offset:0 atIndex:static_cast<NSUInteger>(prog.plain_ubo_slot)];
            }
        }
        if (linear_repeat_sampler_) {
            for (NSUInteger s = 0; s < 16; ++s) {
                [enc setFragmentSamplerState:linear_repeat_sampler_ atIndex:s];
            }
        }
        for (const auto& sb : prog.sampler_bindings) {
            if (sb.binding >= 31) continue;
            id<MTLTexture> tex = nil;
            switch (sb.semantic) {
                case metalrtx_iris::SamplerSemantic::Colortex:
                    tex = colortex(sb.index, false);
                    break;
                case metalrtx_iris::SamplerSemantic::Depthtex:
                    if (sb.index == 0 && last_scene_depth_ &&
                        last_scene_depth_.width == drawable_texture.width &&
                        last_scene_depth_.height == drawable_texture.height) {
                        tex = last_scene_depth_;
                    } else {
                        tex = depthtex(sb.index);
                    }
                    break;
                case metalrtx_iris::SamplerSemantic::Shadowtex:
                    tex = shadowtex(sb.index);
                    break;
                case metalrtx_iris::SamplerSemantic::Shadowcolor:
                    tex = (sb.index >= 0 && sb.index < 2) ? shadowcolor_[sb.index] : white_tex_;
                    break;
                case metalrtx_iris::SamplerSemantic::Noisetex:
                    tex = noisetex_;
                    break;
                case metalrtx_iris::SamplerSemantic::Lightmap:
                    tex = lightmap_tex_;
                    break;
                case metalrtx_iris::SamplerSemantic::Normals:
                    tex = flat_normal_tex_;
                    break;
                case metalrtx_iris::SamplerSemantic::Specular:
                    tex = default_spec_tex_;
                    break;
                default:
                    tex = colortex(0, false) ?: white_tex_;
                    break;
            }
            if (tex) [enc setFragmentTexture:tex atIndex:sb.binding];
            if (sb.is_shadow_sampler && shadow_compare_sampler_ && sb.sampler_slot < 16u) {
                [enc setFragmentSamplerState:shadow_compare_sampler_ atIndex:sb.sampler_slot];
            }
        }
        [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        [enc endEncoding];

        if (pass.phase == metalrtx_iris::StagePhase::Final) {
            irisFinalRan = true;
        } else {
            uint16_t flipped_mask = 0;
            for (int idx : pass.color_outputs) {
                if (idx < 0 || idx >= 16) continue;
                uint16_t bit = static_cast<uint16_t>(1u << idx);
                if (flipped_mask & bit) continue;
                flipped_mask |= bit;
                gles_.flip_color_target(idx);
                if (gles_.color_target(idx).mipmap) {
                    id<MTLTexture> written = colortex(idx, false);
                    if (written && written.mipmapLevelCount > 1) {
                        id<MTLBlitCommandEncoder> mipBlit = [command_buffer blitCommandEncoder];
                        if (mipBlit) {
                            [mipBlit generateMipmapsForTexture:written];
                            [mipBlit endEncoding];
                        }
                    }
                }
            }
        }
            }
        }
    }

    // Skip fallback postprocess.metal whenever the Iris pack's final pass ran
    // so frames are never double-tonemapped.
    if (!irisFinalRan) {
        run_postprocess(device_, command_buffer, drawable_texture);
    }
}

} // namespace metalrtx::renderer
