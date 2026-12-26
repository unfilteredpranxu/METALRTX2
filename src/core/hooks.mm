#include "metalrtx/auto_logger.hpp"
#include "metalrtx/hooks.hpp"
#include "metalrtx/metalrtx_encoder.hpp"
#include "metalrtx/metalrtx_renderer.hpp"
#include "metalrtx/modules.hpp"
#include "metalrtx/pack_math.hpp"
#include "metalrtx/shadow_and_world.hpp"
#import <os/log.h>
#include <cmath>
#include <cstring>

namespace metalrtx {

void Hooks::add(Class cls, SEL sel, IMP replacement) {
    if (!cls || !sel || !replacement) return;
    std::lock_guard<std::mutex> guard(mutex_);
    for (const auto& entry : entries_) {
        if (entry.first == cls) return;
    }
    Method method = class_getInstanceMethod(cls, sel);
    if (!method) return;
    IMP original = method_getImplementation(method);
    entries_.emplace_back(cls, original);

    const char* encoding = method_getTypeEncoding(method);
    if (!class_addMethod(cls, sel, replacement, encoding)) {
        method_setImplementation(method, replacement);
    }
}

IMP Hooks::original_for_class(Class cls) const {
    std::lock_guard<std::mutex> guard(mutex_);
    for (const auto& entry : entries_) {
        if (entry.first == cls) return entry.second;
    }
    return nullptr;
}

IMP Hooks::original_for(id obj) const {
    if (!obj) return nullptr;
    return original_for_class(object_getClass(obj));
}

namespace {

thread_local bool tInsideMetalRTX = false;

struct HookState {
    Hooks nextDrawable;
    Hooks commit;
    Hooks presentDrawable;
    Hooks presentDrawableAtTime;
    Hooks presentDrawableAfterMin;
    Hooks drawablePresent;
    Hooks drawablePresentAtTime;
    Hooks drawablePresentAfterMin;
    Hooks renderCommandEncoder;
    Hooks newPipelineState;
    Hooks newPipelineStateRefl;
    Hooks newPipelineStateAsync;
    Hooks newPipelineStateAsyncRefl;
    Hooks newDepthStencilState;
    Hooks newTexture;
};

HookState& state() {
    static HookState instance;
    return instance;
}

id hooked_render_command_encoder(id self, SEL _cmd, MTLRenderPassDescriptor* desc) {
    using Fn = id (*)(id, SEL, MTLRenderPassDescriptor*);
    auto orig = reinterpret_cast<Fn>(state().renderCommandEncoder.original_for(self));
    if (!orig) return nil;

    if (tInsideMetalRTX || !is_renderer_enabled() || !desc) {
        return orig(self, _cmd, desc);
    }

    // Preserve depth buffer so post-process / deferred / composite passes can sample real 3D depth.
    MTLRenderPassDescriptor* copy = [desc copy];
    if (copy.depthAttachment.texture && copy.depthAttachment.storeAction == MTLStoreActionDontCare) {
        copy.depthAttachment.storeAction = MTLStoreActionStore;
    }
    if (copy.depthAttachment.texture &&
        copy.depthAttachment.texture.width >= 256 &&
        copy.depthAttachment.texture.height >= 256) {
        renderer::MetalRenderer::shared().set_scene_depth(copy.depthAttachment.texture);
    }

    id<MTLRenderCommandEncoder> realEncoder = orig(self, _cmd, copy);
    if (!realEncoder) return nil;
    return [[MetalRTXEncoder alloc] initOn:self with:copy real:realEncoder];
}

id hooked_new_pipeline_state(id self, SEL _cmd, MTLRenderPipelineDescriptor* desc, NSError** error) {
    // Request argument + buffer-type reflection (options = 3) so _mtl_u camera offsets
    // are captured even when Bedrock calls the non-reflection overload (matches 0x0000efd4).
    if (!tInsideMetalRTX && desc &&
        [self respondsToSelector:@selector(newRenderPipelineStateWithDescriptor:options:reflection:error:)]) {
        auto reflOrig = reinterpret_cast<id (*)(id, SEL, MTLRenderPipelineDescriptor*, MTLPipelineOption, MTLRenderPipelineReflection* __autoreleasing *, NSError**)>(
            state().newPipelineStateRefl.original_for(self));
        if (reflOrig) {
            MTLRenderPipelineReflection* __autoreleasing localRefl = nil;
            id pso = reflOrig(self,
                              @selector(newRenderPipelineStateWithDescriptor:options:reflection:error:),
                              desc,
                              static_cast<MTLPipelineOption>(MTLPipelineOptionArgumentInfo | MTLPipelineOptionBufferTypeInfo),
                              &localRefl,
                              error);
            if (pso) {
                game::tag_pipeline_state(pso, desc, localRefl);
            }
            return pso;
        }
    }
    using Fn = id (*)(id, SEL, MTLRenderPipelineDescriptor*, NSError**);
    auto orig = reinterpret_cast<Fn>(state().newPipelineState.original_for(self));
    id pso = orig ? orig(self, _cmd, desc, error) : nil;
    if (pso && desc) {
        game::tag_pipeline_state(pso, desc, nil);
    }
    return pso;
}

id hooked_new_pipeline_state_refl(id self,
                                  SEL _cmd,
                                  MTLRenderPipelineDescriptor* desc,
                                  MTLPipelineOption options,
                                  MTLRenderPipelineReflection** reflection,
                                  NSError** error) {
    using Fn = id (*)(id, SEL, MTLRenderPipelineDescriptor*, MTLPipelineOption, MTLRenderPipelineReflection**, NSError**);
    auto orig = reinterpret_cast<Fn>(state().newPipelineStateRefl.original_for(self));
    MTLRenderPipelineReflection* __autoreleasing localRefl = nil;
    MTLPipelineOption wantOpts = tInsideMetalRTX
        ? options
        : static_cast<MTLPipelineOption>(options | MTLPipelineOptionArgumentInfo | MTLPipelineOptionBufferTypeInfo);
    id pso = orig ? orig(self, _cmd, desc, wantOpts, reflection ? reflection : &localRefl, error) : nil;
    if (pso && desc && !tInsideMetalRTX) {
        MTLRenderPipelineReflection* usedRefl = reflection ? *reflection : localRefl;
        game::tag_pipeline_state(pso, desc, usedRefl);
    }
    return pso;
}

void hooked_new_pipeline_state_async_refl(id self,
                                          SEL _cmd,
                                          MTLRenderPipelineDescriptor* desc,
                                          MTLPipelineOption options,
                                          MTLNewRenderPipelineStateWithReflectionCompletionHandler handler) {
    using Fn = void (*)(id, SEL, MTLRenderPipelineDescriptor*, MTLPipelineOption, MTLNewRenderPipelineStateWithReflectionCompletionHandler);
    auto orig = reinterpret_cast<Fn>(state().newPipelineStateAsyncRefl.original_for(self));
    if (!orig) return;
    MTLRenderPipelineDescriptor* descCopy = desc ? [desc copy] : nil;
    MTLPipelineOption wantOpts = tInsideMetalRTX
        ? options
        : static_cast<MTLPipelineOption>(options | MTLPipelineOptionArgumentInfo | MTLPipelineOptionBufferTypeInfo);
    orig(self, _cmd, desc, wantOpts, ^(id<MTLRenderPipelineState> pso, MTLRenderPipelineReflection* refl, NSError* err) {
        if (pso && descCopy) {
            game::tag_pipeline_state(pso, descCopy, refl);
        }
        if (handler) handler(pso, refl, err);
    });
}

void hooked_new_pipeline_state_async(id self,
                                     SEL _cmd,
                                     MTLRenderPipelineDescriptor* desc,
                                     MTLNewRenderPipelineStateCompletionHandler handler) {
    using Fn = void (*)(id, SEL, MTLRenderPipelineDescriptor*, MTLNewRenderPipelineStateCompletionHandler);
    auto orig = reinterpret_cast<Fn>(state().newPipelineStateAsync.original_for(self));
    if (!orig) return;
    MTLRenderPipelineDescriptor* descCopy = desc ? [desc copy] : nil;
    orig(self, _cmd, desc, ^(id<MTLRenderPipelineState> pso, NSError* err) {
        if (pso && descCopy) {
            game::tag_pipeline_state(pso, descCopy, nil);
        }
        if (handler) handler(pso, err);
    });
}

id hooked_new_depth_state(id self, SEL _cmd, MTLDepthStencilDescriptor* desc) {
    using Fn = id (*)(id, SEL, MTLDepthStencilDescriptor*);
    auto orig = reinterpret_cast<Fn>(state().newDepthStencilState.original_for(self));
    id dss = orig ? orig(self, _cmd, desc) : nil;
    if (dss && desc) {
        objc_setAssociatedObject(dss,
                                 &game::kDepthWriteKey,
                                 @(desc.depthWriteEnabled),
                                 OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    }
    return dss;
}

id hooked_new_texture(id self, SEL _cmd, MTLTextureDescriptor* desc) {
    using Fn = id (*)(id, SEL, MTLTextureDescriptor*);
    auto orig = reinterpret_cast<Fn>(state().newTexture.original_for(self));
    return orig ? orig(self, _cmd, desc) : nil;
}

id hooked_next_drawable(CAMetalLayer* self, SEL _cmd) {
    using Fn = id (*)(id, SEL);
    if (self && self.framebufferOnly && is_renderer_enabled()) {
        self.framebufferOnly = NO;
    }
    auto orig = reinterpret_cast<Fn>(state().nextDrawable.original_for(self));
    id drawable = orig ? orig(self, _cmd) : nil;
    if (drawable) {
        hook_classes(self.device, drawable);
    }
    return drawable;
}

void hooked_commit(id self, SEL _cmd) {
    using Fn = void (*)(id, SEL);
    auto orig = reinterpret_cast<Fn>(state().commit.original_for(self));
    if (orig) orig(self, _cmd);
}

void run_will_present(id cmdBuf, id<MTLDrawable> drawable) {
    if (!is_renderer_enabled() || !drawable) return;
    if (![drawable conformsToProtocol:@protocol(CAMetalDrawable)]) return;
    if (tInsideMetalRTX || ![cmdBuf conformsToProtocol:@protocol(MTLCommandBuffer)]) return;

    struct ReentryGuard {
        bool& flag;
        explicit ReentryGuard(bool& f) : flag(f) { flag = true; }
        ~ReentryGuard() { flag = false; }
    } guard(tInsideMetalRTX);

    id<CAMetalDrawable> metalDrawable = static_cast<id<CAMetalDrawable>>(drawable);
    id<MTLTexture> tex = metalDrawable.texture;
    if (!tex) return;

    try {
        static uint64_t sFrameIndex = 0;
        static metalrtx_iris::BedrockFrameTracker sCamTracker;
        ++sFrameIndex;
        auto stats = game::frame_draw_ledger().finish_frame();
        metalrtx_iris::FrameInputs inputs{};
        metalrtx_windows::mat4_identity(inputs.model_view);
        metalrtx_windows::mat4_identity(inputs.projection);
        metalrtx_windows::mat4_identity(inputs.shadow_model_view);
        metalrtx_windows::mat4_identity(inputs.shadow_projection);
        inputs.view_width = static_cast<float>(tex.width);
        inputs.view_height = static_cast<float>(tex.height);
        inputs.rain_strength = stats.saw_weather ? 1.0f : 0.0f;
        {
            const float aspect = (inputs.view_height > 1.0f) ? (inputs.view_width / inputs.view_height) : 1.0f;
            const float n = inputs.near_plane;
            const float f = inputs.far_plane;
            const float fy = 1.0f / std::tan(0.5f * 70.0f * 0.01745329251994329577f);
            std::memset(inputs.projection, 0, sizeof(inputs.projection));
            inputs.projection[0] = fy / aspect;
            inputs.projection[5] = fy;
            inputs.projection[10] = -(f + n) / (f - n);
            inputs.projection[11] = -1.0f;
            inputs.projection[14] = -(2.0f * f * n) / (f - n);
        }

        metalrtx_iris::BedrockCameraObservation obs{};
        bool hasLiveCam = game::get_live_camera(obs);
        int dim = 0;
        bool underwater = false;
        float sunDir[3] = { 0.35f, 0.85f, 0.38f };
        if (hasLiveCam) {
            obs.end_sky_drawn = stats.saw_end_sky;
            const auto& fst = sCamTracker.update(obs, inputs);
            dim = static_cast<int>(fst.dimension);
            underwater = fst.underwater;
            sunDir[0] = fst.sun_dir[0];
            sunDir[1] = fst.sun_dir[1];
            sunDir[2] = fst.sun_dir[2];
        }
        game::reset_live_camera_frame();

        // Populate texel-snapped orthographic shadow matrices & derived sky/fog colors.
        metalrtx_iris::ShadowCameraParams sp{};
        sp.sun_dir[0] = sunDir[0];
        sp.sun_dir[1] = sunDir[1];
        sp.sun_dir[2] = sunDir[2];
        sp.camera_pos[0] = inputs.camera_pos[0];
        sp.camera_pos[1] = inputs.camera_pos[1];
        sp.camera_pos[2] = inputs.camera_pos[2];
        sp.shadow_distance = 128.0f;
        sp.shadow_map_resolution = 2048.0f;
        auto sm = metalrtx_iris::compute_shadow_matrices(sp);
        std::memcpy(inputs.shadow_model_view, sm.shadow_model_view, sizeof(inputs.shadow_model_view));
        std::memcpy(inputs.shadow_projection, sm.shadow_projection, sizeof(inputs.shadow_projection));
        metalrtx_iris::estimate_sky_color(sunDir[1], inputs.rain_strength, inputs.sky_color);
        if (!hasLiveCam) {
            metalrtx_iris::estimate_fog_color(inputs.sky_color, dim, underwater, inputs.fog_color);
        }

        renderer::MetalRenderer::shared().set_dimension(dim);
        float lkExp = 1.0f, lkBloom = 0.35f, lkSat = 1.12f, lkCon = 1.06f, lkVig = 0.18f;
        renderer::MetalRenderer::shared().current_look_values(lkExp, lkBloom, lkSat, lkCon, lkVig);
        NSString* stStr = java_pack_status();
        autolog::maybe_dump_frame_stats(
            sFrameIndex,
            static_cast<uint32_t>(tex.width),
            static_cast<uint32_t>(tex.height),
            static_cast<uint32_t>(tex.pixelFormat),
            stats,
            stStr.UTF8String ? stStr.UTF8String : "",
            hasLiveCam,
            dim,
            underwater,
            inputs.camera_pos[0], inputs.camera_pos[1], inputs.camera_pos[2],
            inputs.fog_start, inputs.fog_end,
            lkExp, lkBloom, lkSat, lkCon, lkVig);
        renderer::MetalRenderer::shared().execute_frame_passes(
            static_cast<id<MTLCommandBuffer>>(cmdBuf), tex, inputs);
    } catch (...) {
        // Never allow C++ exceptions to unwind into Metal / UIKit frame hooks.
    }
    game::frame_draw_ledger().begin_frame();
}

void hooked_present_drawable(id self, SEL _cmd, id<MTLDrawable> drawable) {
    using Fn = void (*)(id, SEL, id<MTLDrawable>);
    run_will_present(self, drawable);
    auto orig = reinterpret_cast<Fn>(state().presentDrawable.original_for(self));
    if (orig) orig(self, _cmd, drawable);
}

void hooked_present_drawable_at(id self, SEL _cmd, id<MTLDrawable> drawable, CFTimeInterval time) {
    using Fn = void (*)(id, SEL, id<MTLDrawable>, CFTimeInterval);
    run_will_present(self, drawable);
    auto orig = reinterpret_cast<Fn>(state().presentDrawableAtTime.original_for(self));
    if (orig) orig(self, _cmd, drawable, time);
}

void hooked_present_drawable_after(id self, SEL _cmd, id<MTLDrawable> drawable, CFTimeInterval duration) {
    using Fn = void (*)(id, SEL, id<MTLDrawable>, CFTimeInterval);
    run_will_present(self, drawable);
    auto orig = reinterpret_cast<Fn>(state().presentDrawableAfterMin.original_for(self));
    if (orig) orig(self, _cmd, drawable, duration);
}

void hooked_present(id self, SEL _cmd) {
    using Fn = void (*)(id, SEL);
    auto orig = reinterpret_cast<Fn>(state().drawablePresent.original_for(self));
    if (orig) orig(self, _cmd);
}

void hooked_present_at(id self, SEL _cmd, CFTimeInterval time) {
    using Fn = void (*)(id, SEL, CFTimeInterval);
    auto orig = reinterpret_cast<Fn>(state().drawablePresentAtTime.original_for(self));
    if (orig) orig(self, _cmd, time);
}

void hooked_present_after(id self, SEL _cmd, CFTimeInterval duration) {
    using Fn = void (*)(id, SEL, CFTimeInterval);
    auto orig = reinterpret_cast<Fn>(state().drawablePresentAfterMin.original_for(self));
    if (orig) orig(self, _cmd, duration);
}

} // namespace

void game_draws_hook(id<MTLDevice> device, Class commandBufferClass) {
    if (!device || !commandBufferClass) return;
    renderer::MetalRenderer::shared().set_device(device);

    Class devClass = object_getClass(device);
    auto& s = state();
    s.newPipelineState.add(devClass,
                           @selector(newRenderPipelineStateWithDescriptor:error:),
                           reinterpret_cast<IMP>(hooked_new_pipeline_state));
    s.newPipelineStateRefl.add(devClass,
                               @selector(newRenderPipelineStateWithDescriptor:options:reflection:error:),
                               reinterpret_cast<IMP>(hooked_new_pipeline_state_refl));
    s.newPipelineStateAsyncRefl.add(devClass,
                                    @selector(newRenderPipelineStateWithDescriptor:options:completionHandler:),
                                    reinterpret_cast<IMP>(hooked_new_pipeline_state_async_refl));
    s.newPipelineStateAsync.add(devClass,
                                @selector(newRenderPipelineStateWithDescriptor:completionHandler:),
                                reinterpret_cast<IMP>(hooked_new_pipeline_state_async));
    s.newDepthStencilState.add(devClass,
                               @selector(newDepthStencilStateWithDescriptor:),
                               reinterpret_cast<IMP>(hooked_new_depth_state));
    s.newTexture.add(devClass,
                     @selector(newTextureWithDescriptor:),
                     reinterpret_cast<IMP>(hooked_new_texture));
    s.renderCommandEncoder.add(commandBufferClass,
                               @selector(renderCommandEncoderWithDescriptor:),
                               reinterpret_cast<IMP>(hooked_render_command_encoder));
    game::shader_texts_hook(device);
}

void hook_classes(id<MTLDevice> device, id<CAMetalDrawable> drawable) {
    static std::mutex hookMutex;
    static id<MTLDevice> hookedDevice = nil;
    static Class hookedDrawableClass = nil;

    std::lock_guard<std::mutex> guard(hookMutex);

    if (device && device != hookedDevice) {
        hookedDevice = device;
        id<MTLCommandQueue> queue = [device newCommandQueue];
        id<MTLCommandBuffer> cmd = [queue commandBuffer];
        Class cmdClass = object_getClass(cmd);
        if (cmdClass) {
#ifdef METALRTX_ENABLE_LOGGING
            os_log_info(metalrtx::log(), "command buffers are %{public}s", class_getName(cmdClass));
#endif
            auto& s = state();
            s.commit.add(cmdClass, @selector(commit), reinterpret_cast<IMP>(hooked_commit));
            s.presentDrawable.add(cmdClass, @selector(presentDrawable:), reinterpret_cast<IMP>(hooked_present_drawable));
            s.presentDrawableAtTime.add(cmdClass, @selector(presentDrawable:atTime:), reinterpret_cast<IMP>(hooked_present_drawable_at));
            s.presentDrawableAfterMin.add(cmdClass, @selector(presentDrawable:afterMinimumDuration:), reinterpret_cast<IMP>(hooked_present_drawable_after));
            game_draws_hook(device, cmdClass);
        }
    }

    if (drawable) {
        Class drawableClass = object_getClass(drawable);
        if (drawableClass && drawableClass != hookedDrawableClass) {
            hookedDrawableClass = drawableClass;
#ifdef METALRTX_ENABLE_LOGGING
            os_log_info(metalrtx::log(), "drawables are %{public}s", class_getName(drawableClass));
#endif
            auto& s = state();
            s.drawablePresent.add(drawableClass, @selector(present), reinterpret_cast<IMP>(hooked_present));
            s.drawablePresentAtTime.add(drawableClass, @selector(presentAtTime:), reinterpret_cast<IMP>(hooked_present_at));
            s.drawablePresentAfterMin.add(drawableClass, @selector(presentAfterMinimumDuration:), reinterpret_cast<IMP>(hooked_present_after));
        }
    }
}

void frame_hooks_install() {
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    if (device) {
        hook_classes(device, nil);
    }
    state().nextDrawable.add([CAMetalLayer class],
                             @selector(nextDrawable),
                             reinterpret_cast<IMP>(hooked_next_drawable));
}

} // namespace metalrtx
