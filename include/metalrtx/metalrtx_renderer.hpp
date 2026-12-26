#pragma once
#import <Metal/Metal.h>
#include "metalrtx/iris_gles.hpp"
#include "metalrtx/iris_pipeline.hpp"
#include "metalrtx/iris_translate.hpp"
#include "metalrtx/metal_translator.hpp"
#include <mutex>
#include <string>
#include <unordered_map>

namespace metalrtx::renderer {

/// Maps ColortexFormat from parsed Iris directives to Metal pixel formats.
MTLPixelFormat to_mtl_pixel_format(metalrtx_iris::ColortexFormat fmt);

struct CachedIrisPassProgram {
    std::string vertex_msl;
    std::string fragment_msl;
    std::vector<metalrtx_iris::SamplerBinding> sampler_bindings;
    std::vector<metalrtx_iris::PlainUniformField> plain_uniform_fields;
    uint32_t plain_uniform_size = 0;
    int iris_ubo_slot = -1;
    int plain_ubo_slot = -1;
    bool has_plain_uniforms = false;
    bool valid = false;
};

/// Manages live GPU G-buffer textures (colortex0..15 ping-pong pairs, depthtex0..2,
/// shadowtex0..1, procedural 256x256 noisetex), captured live scene depth,
/// triple-buffered IrisFrameUniforms, compiled MSL pipelines cached by CacheKeyBuilder
/// + MTLBinaryArchive, and multi-pass render-graph execution.
class MetalRenderer {
public:
    static MetalRenderer& shared();

    void set_device(id<MTLDevice> device);
    void configure_plan(const metalrtx_iris::IrisPipelinePlan& plan);
    void configure_plan(const metalrtx_iris::IrisPipelinePlan& plan,
                        const metalrtx_iris::IrisFiles& files,
                        const std::map<std::string, std::string>& option_overrides = {});
    void set_scene_depth(id<MTLTexture> depth_tex);
    /// Re-plans active shader stages when player switches dimension (0=Overworld, 1=Nether, 2=End).
    void set_dimension(int dimension);
    /// Reads the cached postprocess look values (never queries CFPrefs per frame).
    void current_look_values(float& exposure, float& bloom, float& saturation,
                             float& contrast, float& vignette) const;
    /// Returns counts of Iris passes successfully compiled to MSL vs total attempted.
    void get_iris_compile_counts(int& out_ok, int& out_total) const;
    void ensure_targets(NSUInteger width, NSUInteger height);

    /// Compiles and caches vertex+fragment MSL (single source) into an MTLRenderPipelineState.
    id<MTLRenderPipelineState> pipeline_for(const std::string& cache_key,
                                            NSString* msl_source,
                                            NSString* vertex_entry,
                                            NSString* fragment_entry,
                                            MTLPixelFormat color_format,
                                            MTLPixelFormat depth_format);

    /// Compiles and caches separate vertex + fragment MSL libraries into an MTLRenderPipelineState
    /// supporting multiple render targets (color_formats 1..8).
    id<MTLRenderPipelineState> pipeline_for_pair(const std::string& cache_key,
                                                 NSString* vert_msl,
                                                 NSString* vert_entry,
                                                 NSString* frag_msl,
                                                 NSString* frag_entry,
                                                 const std::vector<MTLPixelFormat>& color_formats,
                                                 MTLPixelFormat depth_format);

    /// Compiles and caches a compute kernel MSL shader (shadowcomp / prepare*.csh).
    id<MTLComputePipelineState> compute_pipeline_for(const std::string& cache_key,
                                                     NSString* comp_msl,
                                                     NSString* comp_entry);

    /// Uploads current IrisFrameUniforms, seeds colortex0, and executes enabled deferred/composite/final passes.
    void execute_frame_passes(id<MTLCommandBuffer> command_buffer,
                              id<MTLTexture> drawable_texture,
                              const metalrtx_iris::FrameInputs& inputs);

    id<MTLTexture> colortex(int index, bool read_alt = false) const;
    id<MTLTexture> depthtex(int index) const;
    id<MTLTexture> shadowtex(int index) const;
    id<MTLTexture> noisetex() const { return noisetex_; }

private:
    MetalRenderer() = default;
    void ensure_noise_and_sampler();
    void prewarm_world_stage_diagnostics_locked();

    id<MTLDevice> device_ = nil;
    metalrtx_iris::IrisGles gles_;
    metalrtx_iris::IrisFiles pack_files_;
    std::map<std::string, std::string> option_overrides_;
    bool has_pack_files_ = false;
    bool world_diagnostics_logged_ = false;
    NSUInteger width_ = 0;
    NSUInteger height_ = 0;
    int shadow_res_ = 2048;
    int current_dimension_ = 0;

    id<MTLTexture> colortex_a_[16]{};
    id<MTLTexture> colortex_b_[16]{};
    id<MTLTexture> depthtex_[3]{};
    id<MTLTexture> shadowtex_[2]{};
    id<MTLTexture> shadowcolor_[2]{};
    id<MTLTexture> noisetex_ = nil;
    id<MTLTexture> flat_normal_tex_ = nil;
    id<MTLTexture> default_spec_tex_ = nil;
    id<MTLTexture> lightmap_tex_ = nil;
    id<MTLTexture> white_tex_ = nil;
    id<MTLTexture> last_scene_depth_ = nil;
    id<MTLSamplerState> linear_repeat_sampler_ = nil;
    id<MTLSamplerState> shadow_compare_sampler_ = nil;
    id<MTLBuffer> uniform_ring_[3]{};
    id<MTLBuffer> plain_uniform_ring_[3]{};
    NSUInteger frame_slot_ = 0;

    bool needs_initial_clear_ = true;
    mutable std::mutex state_mutex_;
    NSMutableDictionary<NSString*, id<MTLRenderPipelineState>>* pipeline_cache_ = nil;
    NSMutableDictionary<NSString*, id<MTLComputePipelineState>>* compute_cache_ = nil;
    std::unordered_map<std::string, CachedIrisPassProgram> translated_pass_cache_;
    std::unordered_map<std::string, CachedIrisPassProgram> translated_world_cache_;
    std::unordered_map<std::string, CachedIrisPassProgram> translated_compute_cache_;
};

} // namespace metalrtx::renderer
