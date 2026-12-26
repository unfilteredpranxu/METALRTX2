#include "metalrtx/auto_logger.hpp"
#include "metalrtx/modules.hpp"
#import <os/log.h>
#include <chrono>
#include <cstdio>
#include <mutex>

namespace metalrtx::autolog {

namespace {

std::mutex& log_mutex() {
    static std::mutex m;
    return m;
}

std::string log_file_path() {
    NSString* dir = logs_directory();
    if (!dir) return "";
    NSString* path = [dir stringByAppendingPathComponent:@"metalrtx_latest.log"];
    return path.UTF8String ? path.UTF8String : "";
}

std::string frame_dump_path() {
    NSString* dir = logs_directory();
    if (!dir) return "";
    NSString* path = [dir stringByAppendingPathComponent:@"frame_dump.txt"];
    return path.UTF8String ? path.UTF8String : "";
}

std::string now_string() {
    auto now = std::chrono::system_clock::now();
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;
    std::time_t t = std::chrono::system_clock::to_time_t(now);
    struct tm tm_buf{};
    localtime_r(&t, &tm_buf);
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d:%02d.%03lld",
                  tm_buf.tm_year + 1900, tm_buf.tm_mon + 1, tm_buf.tm_mday,
                  tm_buf.tm_hour, tm_buf.tm_min, tm_buf.tm_sec,
                  static_cast<long long>(ms.count()));
    return buf;
}

} // namespace

NSString* logs_directory() {
    static NSString* cachedDir = nil;
    static dispatch_once_t onceToken;
    dispatch_once(&onceToken, ^{
        NSArray<NSString*>* docs = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES);
        if (docs.count > 0) {
            NSString* dir = [[docs.firstObject stringByAppendingPathComponent:@"MetalRTX"]
                             stringByAppendingPathComponent:@"logs"];
            [[NSFileManager defaultManager] createDirectoryAtPath:dir
                                      withIntermediateDirectories:YES
                                                       attributes:nil
                                                            error:nil];
            cachedDir = dir;
        }
    });
    return cachedDir;
}

void log_line(const char* category, const std::string& message) {
    std::lock_guard<std::mutex> lock(log_mutex());
    std::string path = log_file_path();
    std::string line = "[" + now_string() + "] [" + (category ? category : "INFO") + "] " + message + "\n";

    if (!path.empty()) {
        // Rotate gently if log exceeds 2 MB so storage never bloats.
        FILE* f = std::fopen(path.c_str(), "ab");
        if (f) {
            std::fseek(f, 0, SEEK_END);
            long sz = std::ftell(f);
            if (sz > 2 * 1024 * 1024) {
                std::fclose(f);
                f = std::fopen(path.c_str(), "wb");
            }
            if (f) {
                std::fwrite(line.data(), 1, line.size(), f);
                std::fclose(f);
            }
        }
    }

#ifdef METALRTX_ENABLE_LOGGING
    os_log_info(metalrtx::log(), "[%{public}s] %{public}s",
                category ? category : "INFO",
                message.c_str());
#endif
}

void maybe_dump_frame_stats(uint64_t frame_index,
                            uint32_t width,
                            uint32_t height,
                            uint32_t pixel_format,
                            const game::FrameDrawStats& stats,
                            const std::string& pack_status,
                            bool live_camera,
                            int dimension,
                            bool underwater,
                            float cam_x,
                            float cam_y,
                            float cam_z,
                            float fog_start,
                            float fog_end,
                            float exposure,
                            float bloom,
                            float saturation,
                            float contrast,
                            float vignette) {
    static auto last_dump = std::chrono::steady_clock::now() - std::chrono::seconds(10);
    auto now = std::chrono::steady_clock::now();
    if (std::chrono::duration_cast<std::chrono::milliseconds>(now - last_dump).count() < 2000) {
        return;
    }
    last_dump = now;

    std::lock_guard<std::mutex> lock(log_mutex());
    std::string path = frame_dump_path();
    if (path.empty()) return;

    char buf[1280];
    std::snprintf(
        buf, sizeof(buf),
        "timestamp=%s\n"
        "frame=%llu\n"
        "drawable=%ux%u format=%u\n"
        "pack_status=%s\n"
        "live_camera=%d dim=%d underwater=%d cam=(%.2f,%.2f,%.2f) fog=(%.1f..%.1f)\n"
        "look=exposure:%.2f bloom:%.2f sat:%.2f contrast:%.2f vignette:%.2f\n"
        "draws_total=%u rejected=%u dropped=%u\n"
        "saw_terrain=%d saw_weather=%d saw_end_sky=%d\n"
        "buckets: opaque=%u cutout=%u water=%u entity=%u skinned=%u banner=%u sky=%u weather=%u hand=%u glint=%u ui=%u ignored=%u\n",
        now_string().c_str(),
        static_cast<unsigned long long>(frame_index),
        width, height, pixel_format,
        pack_status.c_str(),
        live_camera ? 1 : 0, dimension, underwater ? 1 : 0,
        cam_x, cam_y, cam_z, fog_start, fog_end,
        exposure, bloom, saturation, contrast, vignette,
        stats.total_draws, stats.rejected_draws, stats.dropped_over_cap,
        stats.saw_terrain ? 1 : 0, stats.saw_weather ? 1 : 0, stats.saw_end_sky ? 1 : 0,
        stats.per_bucket[static_cast<size_t>(game::DrawBucket::OpaqueTerrain)],
        stats.per_bucket[static_cast<size_t>(game::DrawBucket::CutoutTerrain)],
        stats.per_bucket[static_cast<size_t>(game::DrawBucket::TranslucentWater)],
        stats.per_bucket[static_cast<size_t>(game::DrawBucket::Entity)],
        stats.per_bucket[static_cast<size_t>(game::DrawBucket::SkinnedEntity)],
        stats.per_bucket[static_cast<size_t>(game::DrawBucket::Banner)],
        stats.per_bucket[static_cast<size_t>(game::DrawBucket::Sky)],
        stats.per_bucket[static_cast<size_t>(game::DrawBucket::Weather)],
        stats.per_bucket[static_cast<size_t>(game::DrawBucket::Hand)],
        stats.per_bucket[static_cast<size_t>(game::DrawBucket::Glint)],
        stats.per_bucket[static_cast<size_t>(game::DrawBucket::UI)],
        stats.per_bucket[static_cast<size_t>(game::DrawBucket::Ignored)]);

    FILE* f = std::fopen(path.c_str(), "wb");
    if (f) {
        std::fputs(buf, f);
        std::fclose(f);
    }
}

} // namespace metalrtx::autolog
