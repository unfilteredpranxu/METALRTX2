#import <Foundation/Foundation.h>
#include "metalrtx/modules.hpp"
#include "metalrtx/iris_pipeline.hpp"
#include "metalrtx/iris_gles.hpp"
#include "metalrtx/metalrtx_renderer.hpp"
#include <os/log.h>
#include <string>

namespace metalrtx {

namespace {
std::string gActivePackPath;
metalrtx_iris::IrisGles gRuntime;
NSString* const kJavaPackKey = @"metalrtx_java_pack";
} // namespace

/// Scans Documents/MetalRTX/packs/ for available shader packs (directories or .zip).
NSArray<NSString*>* list_installed_packs() {
    NSArray<NSString*>* docs = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES);
    if (docs.count == 0) return @[];
    NSString* packDir = [[docs.firstObject stringByAppendingPathComponent:@"MetalRTX"]
                         stringByAppendingPathComponent:@"packs"];
    NSFileManager* fm = [NSFileManager defaultManager];
    [fm createDirectoryAtPath:packDir withIntermediateDirectories:YES attributes:nil error:nil];

    NSArray<NSString*>* items = [fm contentsOfDirectoryAtPath:packDir error:nil] ?: @[];
    NSMutableArray<NSString*>* out = [NSMutableArray array];
    for (NSString* name in items) {
        if ([name hasPrefix:@"."]) continue;
        NSString* full = [packDir stringByAppendingPathComponent:name];
        BOOL isDir = NO;
        if ([fm fileExistsAtPath:full isDirectory:&isDir]) {
            if (isDir || [[name lowercaseString] hasSuffix:@".zip"]) {
                [out addObject:name];
            }
        }
    }
    return [out sortedArrayUsingSelector:@selector(localizedCaseInsensitiveCompare:)];
}

/// Loads saved shader pack selection from NSUserDefaults key "metalrtx_java_pack".
/// Relative filenames (stored by the pack browser UI) are resolved against
/// Documents/MetalRTX/packs/.
void java_packs_install() {
    NSUserDefaults* defaults = [NSUserDefaults standardUserDefaults];
    NSString* saved = [defaults stringForKey:kJavaPackKey];
    if (saved.length == 0) {
        gActivePackPath.clear();
        metalrtx_iris::IrisPipelinePlan empty_plan;
        gRuntime.configure(empty_plan);
        renderer::MetalRenderer::shared().configure_plan(empty_plan);
        return;
    }

    NSString* resolved = saved;
    if (![saved isAbsolutePath]) {
        NSArray<NSString*>* docs = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES);
        if (docs.count > 0) {
            NSString* packDir = [[docs.firstObject stringByAppendingPathComponent:@"MetalRTX"]
                                 stringByAppendingPathComponent:@"packs"];
            resolved = [packDir stringByAppendingPathComponent:saved];
        }
    }
    gActivePackPath = resolved.UTF8String;

    metalrtx_iris::IrisFiles files;
    std::string err;
    bool loaded = false;
    NSString* lower = [resolved lowercaseString];
    if ([lower hasSuffix:@".zip"]) {
        loaded = metalrtx_iris::load_iris_pack_zip(gActivePackPath, files, err);
    } else {
        loaded = metalrtx_iris::load_iris_pack_directory(gActivePackPath, files, err);
    }
    if (loaded) {
        auto plan = metalrtx_iris::plan_pipeline(files);
        gRuntime.uniforms().set_properties(files.shaders_properties);
        gRuntime.configure(plan);
        renderer::MetalRenderer::shared().configure_plan(plan);
#ifdef METALRTX_ENABLE_LOGGING
        os_log_info(metalrtx::log(), "Loaded Iris pack: %{public}s (%zu stages)",
                    gActivePackPath.c_str(), plan.stages.size());
#endif
    } else {
#ifdef METALRTX_ENABLE_LOGGING
        os_log_error(metalrtx::log(), "Failed loading Iris pack: %{public}s (%{public}s)",
                     gActivePackPath.c_str(), err.c_str());
#endif
    }
}

} // namespace metalrtx
