#include "metalrtx/auto_logger.hpp"
#include "metalrtx/bedrock_frame.hpp"
#include "metalrtx/hooks.hpp"
#include "metalrtx/metalrtx_encoder.hpp"
#include "metalrtx/modules.hpp"
#import <objc/runtime.h>
#import <os/log.h>
#include <atomic>
#include <cstdio>

namespace metalrtx::game {

namespace {

const char kLibrarySourceKey = 0;

struct LibraryHooks {
    Hooks syncLib;
    Hooks asyncLib;
};

LibraryHooks& lib_hooks() {
    static LibraryHooks instance;
    return instance;
}

id hooked_library_sync(id self,
                       SEL _cmd,
                       NSString* source,
                       MTLCompileOptions* options,
                       NSError** error) {
    using Fn = id (*)(id, SEL, NSString*, MTLCompileOptions*, NSError**);
    auto orig = reinterpret_cast<Fn>(lib_hooks().syncLib.original_for(self));
    id lib = orig ? orig(self, _cmd, source, options, error) : nil;
    if (lib && source) {
        objc_setAssociatedObject(lib, &kLibrarySourceKey, [source copy], OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    }
    return lib;
}

void hooked_library_async(id self,
                          SEL _cmd,
                          NSString* source,
                          MTLCompileOptions* options,
                          void (^handler)(id<MTLLibrary>, NSError*)) {
    using Fn = void (*)(id, SEL, NSString*, MTLCompileOptions*, void (^)(id<MTLLibrary>, NSError*));
    auto orig = reinterpret_cast<Fn>(lib_hooks().asyncLib.original_for(self));
    if (!orig) return;
    NSString* saved = source ? [source copy] : nil;
    orig(self, _cmd, source, options, ^(id<MTLLibrary> lib, NSError* err) {
        if (lib && saved) {
            objc_setAssociatedObject(lib, &kLibrarySourceKey, saved, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
        }
        if (handler) handler(lib, err);
    });
}

void classify_text(NSString* text, MetalRTXFacts* facts) {
    if (!text || text.length == 0) return;
    NSString* lower = [text lowercaseString];
    if ([lower containsString:@"terrain"] || [lower containsString:@"renderchunk"] || [lower containsString:@"chunk"]) {
        facts.isTerrain = YES;
    }
    if ([lower containsString:@"cutout"] || [lower containsString:@"alpha_test"] ||
        [lower containsString:@"alphatest"] || [lower containsString:@"alphacut"] ||
        [lower containsString:@"foliage"] || [lower containsString:@"leaves"]) {
        facts.isCutout = YES;
    }
    if ([lower containsString:@"water"] || [lower containsString:@"portal"] ||
        [lower containsString:@"translucent"] || [lower containsString:@"glass"] ||
        [lower containsString:@"ice"]) {
        facts.isWater = YES;
    }
    if ([lower containsString:@"weather"] || [lower containsString:@"rain"] || [lower containsString:@"snow"]) {
        facts.isWeather = YES;
    }
    if ([lower containsString:@"sky"] || [lower containsString:@"sun_moon"] ||
        [lower containsString:@"cloud"] || [lower containsString:@"stars"]) {
        facts.isSky = YES;
    }
    if ([lower containsString:@"entity"] || [lower containsString:@"actor"] ||
        [lower containsString:@"mob"] || [lower containsString:@"player"] ||
        [lower containsString:@"armor"] || [lower containsString:@"banner"] ||
        [lower containsString:@"chest"] || [lower containsString:@"sign"] ||
        [lower containsString:@"skull"] || [lower containsString:@"bed"]) {
        facts.isEntity = YES;
    }
    if ([lower containsString:@"firstperson"] || [lower containsString:@"held"] ||
        [lower containsString:@"hand"] || [lower containsString:@"item_in_hand"]) {
        facts.isHand = YES;
    }
}

NSInteger struct_member_offset(MTLStructType* st, NSString* name) {
    if (!st || !name) return -1;
    MTLStructMember* m = [st memberByName:name];
    if (!m) return -1;
    return static_cast<NSInteger>(m.offset);
}

void extract_mtl_u_layout(MTLStructType* st, NSUInteger slot, MetalRTXFacts* facts) {
    if (!st || !facts) return;
    NSInteger vOff = struct_member_offset(st, @"u_view");
    NSInteger pOff = struct_member_offset(st, @"u_proj");
    NSInteger mOff = struct_member_offset(st, @"u_model");
    NSInteger fcOff = struct_member_offset(st, @"FogColor");
    NSInteger fctrlOff = struct_member_offset(st, @"FogAndDistanceControl");
    NSInteger vpOff = struct_member_offset(st, @"ViewPositionAndTime");

    if (vOff >= 0 && pOff >= 0) {
        facts.hasLiveCameraLayout = YES;
        facts.mtlUniformSlot = static_cast<NSInteger>(slot);
        facts.uModelOffset = mOff;
        facts.uViewOffset = vOff;
        facts.uProjOffset = pOff;
        facts.fogColorOffset = fcOff;
        facts.fogControlOffset = fctrlOff;
        facts.viewPosTimeOffset = vpOff;
        // Do NOT force isTerrain = YES unconditionally; entities, water, cutout,
        // and hand pipelines also bind _mtl_u!

        static std::atomic<int> sLoggedLayouts{0};
        if (sLoggedLayouts.fetch_add(1) < 6) {
            char buf[256];
            std::snprintf(buf, sizeof(buf),
                          "Found _mtl_u slot=%ld u_model=%ld u_view=%ld u_proj=%ld FogColor=%ld FogCtrl=%ld ViewPosTime=%ld label=%s",
                          static_cast<long>(slot),
                          static_cast<long>(mOff),
                          static_cast<long>(vOff),
                          static_cast<long>(pOff),
                          static_cast<long>(fcOff),
                          static_cast<long>(fctrlOff),
                          static_cast<long>(vpOff),
                          (facts.label && facts.label.UTF8String) ? facts.label.UTF8String : "?");
            autolog::log_line("REFL", buf);
        }
    }
}

void classify_reflection(MTLRenderPipelineReflection* reflection, MetalRTXFacts* facts) {
    if (!reflection) return;
    auto check_binding = [&](NSString* name, NSUInteger index, BOOL isTexture) {
        if (!name) return;
        const char* utf8 = name.UTF8String;
        if (!utf8) return;
        std::string sym(utf8);
        uint32_t flags = metalrtx_iris::classify_bedrock_symbol(sym);
        facts.bedrockFlags |= flags;
        if (flags & metalrtx_iris::BedrockFlagWeather) facts.isWeather = YES;
        if (flags & metalrtx_iris::BedrockFlagSky) facts.isSky = YES;
        if (flags & metalrtx_iris::BedrockFlagEntity) facts.isEntity = YES;
        if (flags & metalrtx_iris::BedrockFlagTerrainLike) facts.isTerrain = YES;
        if (isTexture && metalrtx_iris::is_bedrock_primary_sampler(sym)) {
            facts.primaryTextureIndex = static_cast<NSInteger>(index);
        }
    };

    if (@available(iOS 16.0, *)) {
        for (id<MTLBinding> binding in reflection.fragmentBindings) {
            if (binding.type == MTLBindingTypeTexture) {
                check_binding(binding.name, binding.index, YES);
            } else if (binding.type == MTLBindingTypeBuffer) {
                check_binding(binding.name, binding.index, NO);
            }
        }
        for (id<MTLBinding> binding in reflection.vertexBindings) {
            if (binding.type == MTLBindingTypeBuffer) {
                check_binding(binding.name, binding.index, NO);
                if ([binding.name isEqualToString:@"_mtl_u"] &&
                    [binding conformsToProtocol:@protocol(MTLBufferBinding)]) {
                    id<MTLBufferBinding> bb = static_cast<id<MTLBufferBinding>>(binding);
                    if (bb.bufferDataType == MTLDataTypeStruct) {
                        extract_mtl_u_layout(bb.bufferStructType, bb.index, facts);
                    }
                }
            }
        }
    } else {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        for (MTLArgument* arg in reflection.fragmentArguments) {
            if (arg.type == MTLArgumentTypeTexture) {
                check_binding(arg.name, arg.index, YES);
            } else if (arg.type == MTLArgumentTypeBuffer) {
                check_binding(arg.name, arg.index, NO);
            }
        }
        for (MTLArgument* arg in reflection.vertexArguments) {
            if (arg.type == MTLArgumentTypeBuffer) {
                check_binding(arg.name, arg.index, NO);
                if ([arg.name isEqualToString:@"_mtl_u"] && arg.bufferDataType == MTLDataTypeStruct) {
                    extract_mtl_u_layout(arg.bufferStructType, arg.index, facts);
                }
            }
        }
#pragma clang diagnostic pop
    }
}

} // namespace

void shader_texts_hook(id<MTLDevice> device) {
    if (!device) return;
    Class devClass = object_getClass(device);
    if (!devClass) return;

    auto& h = lib_hooks();
    h.syncLib.add(devClass,
                  @selector(newLibraryWithSource:options:error:),
                  reinterpret_cast<IMP>(hooked_library_sync));
    h.asyncLib.add(devClass,
                   @selector(newLibraryWithSource:options:completionHandler:),
                   reinterpret_cast<IMP>(hooked_library_async));
#ifdef METALRTX_ENABLE_LOGGING
    os_log_info(metalrtx::log(), "shader_texts_hook installed on %{public}s", class_getName(devClass));
#endif
}

void tag_pipeline_state(id<MTLRenderPipelineState> pso,
                        MTLRenderPipelineDescriptor* desc,
                        MTLRenderPipelineReflection* reflection) {
    if (!pso || !desc) return;
    MetalRTXFacts* facts = [[MetalRTXFacts alloc] init];
    facts.label = desc.label ?: desc.fragmentFunction.name ?: desc.vertexFunction.name;
    facts.primaryTextureIndex = -1;
    facts.mtlUniformSlot = -1;
    facts.uModelOffset = -1;
    facts.uViewOffset = -1;
    facts.uProjOffset = -1;
    facts.fogColorOffset = -1;
    facts.fogControlOffset = -1;
    facts.viewPosTimeOffset = -1;

    classify_text(desc.label, facts);
    classify_text(desc.vertexFunction.name, facts);
    classify_text(desc.fragmentFunction.name, facts);
    MTLRenderPipelineColorAttachmentDescriptor* att0 = desc.colorAttachments[0];
    const BOOL isTrivialOverwrite =
        (att0.sourceRGBBlendFactor == MTLBlendFactorOne &&
         att0.destinationRGBBlendFactor == MTLBlendFactorZero &&
         att0.rgbBlendOperation == MTLBlendOperationAdd);
    facts.isBlended = (att0.isBlendingEnabled && !isTrivialOverwrite);
    classify_reflection(reflection, facts);

    // Do NOT force facts.isWater = YES purely from isBlendingEnabled: Bedrock enables
    // blending on opaque/End terrain passes too. Only explicit labels mark water;
    // draw-time classification separates cutout/water using depthWrite + non-trivial blend.
    if (!facts.isEntity && !facts.isSky && !facts.isWeather && !facts.isHand && !facts.isWater &&
        !(facts.bedrockFlags & (metalrtx_iris::BedrockFlagUiOrGlyph | metalrtx_iris::BedrockFlagGlint))) {
        if (facts.hasLiveCameraLayout) {
            facts.isTerrain = YES;
        }
    }

    static std::atomic<int> sLoggedTags{0};
    if (facts.hasLiveCameraLayout && sLoggedTags.fetch_add(1) < 8) {
        char tbuf[256];
        std::snprintf(tbuf, sizeof(tbuf),
                      "label=%s blend=%d(src=%lu dst=%lu op=%lu) effBlend=%d terrain=%d cutout=%d water=%d entity=%d sky=%d hand=%d",
                      (facts.label && facts.label.UTF8String) ? facts.label.UTF8String : "?",
                      att0.isBlendingEnabled ? 1 : 0,
                      static_cast<unsigned long>(att0.sourceRGBBlendFactor),
                      static_cast<unsigned long>(att0.destinationRGBBlendFactor),
                      static_cast<unsigned long>(att0.rgbBlendOperation),
                      facts.isBlended ? 1 : 0,
                      facts.isTerrain ? 1 : 0,
                      facts.isCutout ? 1 : 0,
                      facts.isWater ? 1 : 0,
                      facts.isEntity ? 1 : 0,
                      facts.isSky ? 1 : 0,
                      facts.isHand ? 1 : 0);
        autolog::log_line("PSO_TAG", tbuf);
    }

    objc_setAssociatedObject(pso, &kFactsKey, facts, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
}

} // namespace metalrtx::game
