#import <Foundation/Foundation.h>
#include "metalrtx/auto_logger.hpp"
#include "metalrtx/modules.hpp"
#include "metalrtx/iris_pipeline.hpp"
#include "metalrtx/iris_gles.hpp"
#include "metalrtx/metalrtx_renderer.hpp"
#include "metalrtx/pack_options_ui.hpp"
#include <atomic>
#include <mutex>
#include <os/log.h>
#include <string>

namespace metalrtx {

namespace {
std::mutex gPackMutex;
std::string gActivePackPath;
std::string gPackStatus = "No pack selected (postprocess active)";
std::atomic<uint64_t> gLoadGen{0};
metalrtx_iris::IrisGles& runtime() {
    static metalrtx_iris::IrisGles instance;
    return instance;
}
metalrtx_pack::PackOptionsModel& options_model() {
    static metalrtx_pack::PackOptionsModel instance;
    return instance;
}
NSString* const kJavaPackKey = @"metalrtx_java_pack";

dispatch_queue_t pack_loader_queue() {
    static dispatch_queue_t q = dispatch_queue_create("dev.metalrtx.packloader", DISPATCH_QUEUE_SERIAL);
    return q;
}

void set_status(const std::string& s) {
    std::lock_guard<std::mutex> lock(gPackMutex);
    gPackStatus = s;
}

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

NSString* java_pack_status() {
    std::string base;
    {
        std::lock_guard<std::mutex> lock(gPackMutex);
        base = gPackStatus;
    }
    int ok = 0, total = 0;
    renderer::MetalRenderer::shared().get_iris_compile_counts(ok, total);
    if (total > 0) {
        size_t colon = base.find(':');
        std::string prefix = (colon != std::string::npos) ? base.substr(0, colon) : base;
        std::string msg = prefix + ": compiled " + std::to_string(ok) + "/" + std::to_string(total);
        return [NSString stringWithUTF8String:msg.c_str()] ?: @"Idle";
    }
    return [NSString stringWithUTF8String:base.c_str()] ?: @"Idle";
}

NSArray<NSString*>* java_pack_option_lines() {
    std::lock_guard<std::mutex> lock(gPackMutex);
    auto lines = options_model().schema_lines();
    NSMutableArray<NSString*>* arr = [NSMutableArray arrayWithCapacity:lines.size()];
    for (const auto& line : lines) {
        NSString* s = [NSString stringWithUTF8String:line.c_str()];
        if (s) [arr addObject:s];
    }
    return arr;
}

BOOL java_pack_set_option(NSString* optionId, float value) {
    if (!optionId) return NO;
    const char* utf8 = optionId.UTF8String;
    if (!utf8) return NO;
    bool ok = false;
    bool shouldReload = false;
    {
        std::lock_guard<std::mutex> lock(gPackMutex);
        ok = options_model().set_by_id(utf8, value);
        if (ok && options_model().consume_apply_request()) {
            shouldReload = true;
        }
    }
    if (shouldReload) {
        java_packs_install();
    }
    return ok ? YES : NO;
}

/// Loads saved shader pack selection asynchronously and crash-safely.
/// Relative filenames (stored by the pack browser UI) are resolved against
/// Documents/MetalRTX/packs/.
void java_packs_install() {
    NSUserDefaults* defaults = [NSUserDefaults standardUserDefaults];
    NSString* saved = [defaults stringForKey:kJavaPackKey];
    const uint64_t myGen = ++gLoadGen;

    if (saved.length == 0) {
        std::lock_guard<std::mutex> lock(gPackMutex);
        gActivePackPath.clear();
        options_model().clear();
        gPackStatus = "No pack selected (postprocess active)";
        metalrtx_iris::IrisPipelinePlan empty_plan;
        runtime().configure(empty_plan);
        renderer::MetalRenderer::shared().configure_plan(empty_plan);
        return;
    }

    NSString* displayName = [saved lastPathComponent] ?: saved;
    NSString* resolved = saved;
    if (![saved isAbsolutePath]) {
        NSArray<NSString*>* docs = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES);
        if (docs.count > 0) {
            NSString* packDir = [[docs.firstObject stringByAppendingPathComponent:@"MetalRTX"]
                                 stringByAppendingPathComponent:@"packs"];
            resolved = [packDir stringByAppendingPathComponent:saved];
        }
    }

    std::string pathStr = resolved.UTF8String ? resolved.UTF8String : "";
    std::string nameStr = displayName.UTF8String ? displayName.UTF8String : "pack";
    if (pathStr.empty()) {
        set_status(nameStr + ": invalid path");
        return;
    }

    set_status(nameStr + ": loading...");

    dispatch_async(pack_loader_queue(), ^{
        @autoreleasepool {
            if (gLoadGen.load() != myGen) return;
            try {
                metalrtx_iris::IrisFiles files;
                std::string err;
                bool isZip = (pathStr.size() >= 4 &&
                              (pathStr.compare(pathStr.size() - 4, 4, ".zip") == 0 ||
                               pathStr.compare(pathStr.size() - 4, 4, ".ZIP") == 0));
                bool loaded = isZip
                    ? metalrtx_iris::load_iris_pack_zip(pathStr, files, err)
                    : metalrtx_iris::load_iris_pack_directory(pathStr, files, err);
                if (gLoadGen.load() != myGen) return;

                if (!loaded) {
                    set_status(nameStr + ": failed (" + (err.empty() ? "unreadable" : err) + ")");
                    autolog::log_line("PACK", "FAIL " + nameStr + ": " + err);
#ifdef METALRTX_ENABLE_LOGGING
                    os_log_error(metalrtx::log(), "Failed loading Iris pack: %{public}s (%{public}s)",
                                 pathStr.c_str(), err.c_str());
#endif
                    return;
                }

                std::map<std::string, std::string> overridesCopy;
                std::map<std::string, std::string> prevOverrides;
                {
                    std::lock_guard<std::mutex> lock(gPackMutex);
                    const bool samePack = (gActivePackPath == pathStr);
                    if (samePack) {
                        prevOverrides = options_model().overrides();
                    }
                    options_model().load_from_properties(files.shaders_properties);
                    if (samePack) {
                        for (const auto& kv : prevOverrides) {
                            if (kv.first.empty() || kv.first[0] == '#') continue;
                            float v = (kv.second == "true" || kv.second == "1") ? 1.0f : 0.0f;
                            options_model().set_by_id(kv.first, v);
                        }
                    }
                    overridesCopy = options_model().overrides();
                }

                auto plan = metalrtx_iris::plan_pipeline(files, 0, overridesCopy);
                if (gLoadGen.load() != myGen) return;

                autolog::log_line("PACK", "OK " + nameStr +
                                  " entries=" + std::to_string(files.files.size()) +
                                  " props=" + std::to_string(files.shaders_properties.entries().size()) +
                                  " stages=" + std::to_string(plan.stages.size()));
                for (const auto& st : plan.stages) {
                    autolog::log_line("STAGE", "planned: " + st.name + (st.enabled ? " (enabled)" : " (disabled)"));
                }

                {
                    std::lock_guard<std::mutex> lock(gPackMutex);
                    gActivePackPath = pathStr;
                    runtime().uniforms().set_properties(files.shaders_properties);
                    runtime().configure(plan);
                    gPackStatus = nameStr + ": running (" + std::to_string(plan.stages.size()) + " stages)";
                }
                renderer::MetalRenderer::shared().configure_plan(plan, files, overridesCopy);
#ifdef METALRTX_ENABLE_LOGGING
                os_log_info(metalrtx::log(), "Loaded Iris pack: %{public}s (%zu stages)",
                            pathStr.c_str(), plan.stages.size());
#endif
            } catch (const std::exception& ex) {
                set_status(nameStr + ": error (" + ex.what() + ")");
            } catch (...) {
                set_status(nameStr + ": unknown load error");
            }
        }
    });
}

} // namespace metalrtx
