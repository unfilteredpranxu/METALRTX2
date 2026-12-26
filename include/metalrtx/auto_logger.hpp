#pragma once
#import <Foundation/Foundation.h>
#include "metalrtx/draw_capture.hpp"
#include <cstdint>
#include <string>

namespace metalrtx::autolog {

/// Returns the Documents/MetalRTX/logs/ directory (created on first call).
NSString* logs_directory();

/// Appends a timestamped line to Documents/MetalRTX/logs/metalrtx_latest.log
/// and mirrors it to os_log. Safe to call from any thread.
void log_line(const char* category, const std::string& message);

/// Writes a throttled (~once per 2 seconds) snapshot of draw-ledger stats,
/// drawable format, active pack, and post-process state to frame_dump.txt.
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
                            float vignette);

} // namespace metalrtx::autolog
