#pragma once
#import <Metal/Metal.h>
#include "metalrtx/iris_gles.hpp"
#include "metalrtx/iris_pipeline.hpp"
#include <string>
#include <unordered_map>

namespace metalrtx::renderer {

/// Maps ColortexFormat from parsed Iris directives to Metal pixel formats.
MTLPixelFormat to_mtl_pixel_format(metalrtx_iris::ColortexFormat fmt);

/// Manages live GPU G-buffer textures (colortex0..15 ping-pong pairs, depthtex0..2,
/// shadowtex0..1), triple-buffered IrisFrameUniforms, compiled MSL pipelines cached
/// by CacheKeyBuilder key, and multi-pass render-graph execution.
class MetalRenderer {
public:
    static MetalRenderer& shared();

    void set_device(id<MTLDevice> device);
    void configure_plan(const metalrtx_iris::IrisPipelinePlan& plan);
    void ensure_targets(NSUInteger width, NSUInteger height);

    /// Compiles and caches vertex+fragment MSL into an MTLRenderPipelineState.
    id<MTLRenderPipelineState> pipeline_for(const std::string& cache_key,
                                            NSString* msl_source,
                                            NSString* vertex_entry,
                                            NSString* fragment_entry,
                                            MTLPixelFormat color_format,
                                            MTLPixelFormat depth_format);

    /// Uploads current IrisFrameUniforms and executes enabled composite/deferred/final passes.
    void execute_frame_passes(id<MTLCommandBuffer> command_buffer,
                              id<MTLTexture> drawable_texture,
                              const metalrtx_iris::FrameInputs& inputs);

    id<MTLTexture> colortex(int index, bool read_alt = false) const;
    id<MTLTexture> depthtex(int index) const;
    id<MTLTexture> shadowtex(int index) const;

private:
    MetalRenderer() = default;

    id<MTLDevice> device_ = nil;
    metalrtx_iris::IrisGles gles_;
    NSUInteger width_ = 0;
    NSUInteger height_ = 0;
    int shadow_res_ = 2048;

    id<MTLTexture> colortex_a_[16]{};
    id<MTLTexture> colortex_b_[16]{};
    id<MTLTexture> depthtex_[3]{};
    id<MTLTexture> shadowtex_[2]{};
    id<MTLBuffer> uniform_ring_[3]{};
    NSUInteger frame_slot_ = 0;

    NSMutableDictionary<NSString*, id<MTLRenderPipelineState>>* pipeline_cache_ = nil;
    std::unordered_map<std::string, std::string> translated_msl_cache_;
};

} // namespace metalrtx::renderer
