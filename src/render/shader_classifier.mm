#include "metalrtx/hooks.hpp"
#include "metalrtx/metalrtx_encoder.hpp"
#include "metalrtx/modules.hpp"
#import <objc/runtime.h>
#import <os/log.h>
#include <mutex>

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
    if ([lower containsString:@"water"] || [lower containsString:@"portal"] || [lower containsString:@"translucent"]) {
        facts.isWater = YES;
    }
    if ([lower containsString:@"sky"] || [lower containsString:@"sun_moon"] || [lower containsString:@"cloud"]) {
        facts.isSky = YES;
    }
    if ([lower containsString:@"entity"] || [lower containsString:@"actor"] || [lower containsString:@"mob"]) {
        facts.isEntity = YES;
    }
    if ([lower containsString:@"firstperson"] || [lower containsString:@"held"] || [lower containsString:@"hand"]) {
        facts.isHand = YES;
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

void tag_pipeline_state(id<MTLRenderPipelineState> pso, MTLRenderPipelineDescriptor* desc) {
    if (!pso || !desc) return;
    MetalRTXFacts* facts = [[MetalRTXFacts alloc] init];
    facts.label = desc.label ?: desc.fragmentFunction.name ?: desc.vertexFunction.name;

    classify_text(desc.label, facts);
    classify_text(desc.vertexFunction.name, facts);
    classify_text(desc.fragmentFunction.name, facts);

    if (desc.fragmentFunction) {
        // Check captured library source attached by shader_texts_hook
        id<MTLLibrary> lib = nil;
        if ([desc.fragmentFunction respondsToSelector:@selector(label)]) {
            classify_text(desc.fragmentFunction.label, facts);
        }
        (void)lib;
    }
    objc_setAssociatedObject(pso, &kFactsKey, facts, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
}

} // namespace metalrtx::game
