#include "metalrtx/metalrtx_renderer.hpp"
#include "metalrtx/cache_key.hpp"
#include "metalrtx/glsl_preprocessor.hpp"
#include "metalrtx/iris_translate.hpp"
#include "metalrtx/modules.hpp"
#import <os/log.h>
#include <cstring>

namespace metalrtx::renderer {

MTLPixelFormat to_mtl_pixel_format(metalrtx_iris::ColortexFormat fmt) {
    using F = metalrtx_iris::ColortexFormat;
    switch (fmt) {
        case F::RGBA16F:    return MTLPixelFormatRGBA16Float;
        case F::RGBA32F:    return MTLPixelFormatRGBA32Float;
        case F::R11G11B10F: return MTLPixelFormatRG11B10Float;
        case F::RGB16F:     return MTLPixelFormatRGBA16Float; // iOS Metal has no 3-channel float RT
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
    for (int i = 0; i < 3; ++i) {
        uniform_ring_[i] = [device_ newBufferWithLength:sizeof(metalrtx_iris::IrisFrameUniforms)
                                                options:MTLResourceStorageModeShared];
    }
}

void MetalRenderer::configure_plan(const metalrtx_iris::IrisPipelinePlan& plan) {
    gles_.configure(plan);
    shadow_res_ = plan.directives.shadow_map_resolution;
    width_ = 0;
    height_ = 0;
    if (pipeline_cache_) {
        [pipeline_cache_ removeAllObjects];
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

    id<MTLRenderPipelineState> pso = [device_ newRenderPipelineStateWithDescriptor:pso_desc error:&err];
    if (!pso) {
#ifdef METALRTX_ENABLE_LOGGING
        os_log_error(metalrtx::log(), "PSO link failed (%{public}@): %{public}@", key, err);
#endif
        return nil;
    }
    pipeline_cache_[key] = pso;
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
    ensure_targets(drawable_texture.width, drawable_texture.height);

    // Upload live per-frame std140 uniform block into triple-buffered ring
    gles_.uniforms().update_frame(inputs);
    id<MTLBuffer> ubuf = uniform_ring_[frame_slot_];
    frame_slot_ = (frame_slot_ + 1) % 3;
    if (ubuf) {
        std::memcpy(ubuf.contents, &gles_.uniforms().gpu_uniforms(), sizeof(metalrtx_iris::IrisFrameUniforms));
    }

    auto schedule = gles_.build_frame_schedule();
    for (const auto& pass : schedule) {
        if (pass.phase != metalrtx_iris::StagePhase::Deferred &&
            pass.phase != metalrtx_iris::StagePhase::Composite &&
            pass.phase != metalrtx_iris::StagePhase::Final) {
            continue;
        }
        const auto* spec = gles_.plan().find_stage(pass.stage_name);
        if (!spec || spec->fragment_source.empty()) continue;

        metalrtx_iris::GlslPreprocessor pp;
        metalrtx_iris::TranslatedShader frag;
        std::string err;
        if (!metalrtx_iris::translate_iris_shader(
                spec->fragment_source,
                metalrtx_iris::ShaderStage::Fragment,
                spec->name + ".fsh",
                pp, frag, err) || !frag.used_spirv_cross) {
            continue;
        }

        metalrtx_iris::CacheKeyBuilder ck;
        ck.update_string(spec->name);
        ck.update_string(frag.metal_msl_source);
        id<MTLTexture> target = (pass.phase == metalrtx_iris::StagePhase::Final)
            ? drawable_texture
            : colortex(pass.color_outputs[0], true);
        if (!target) continue;

        id<MTLRenderPipelineState> pso = pipeline_for(
            ck.hex(),
            [NSString stringWithUTF8String:frag.metal_msl_source.c_str()],
            @"main0",
            @"main0",
            target.pixelFormat,
            MTLPixelFormatInvalid);
        if (!pso) continue;

        MTLRenderPassDescriptor* rpd = [MTLRenderPassDescriptor renderPassDescriptor];
        rpd.colorAttachments[0].texture = target;
        rpd.colorAttachments[0].loadAction = MTLLoadActionLoad;
        rpd.colorAttachments[0].storeAction = MTLStoreActionStore;

        id<MTLRenderCommandEncoder> enc = [command_buffer renderCommandEncoderWithDescriptor:rpd];
        if (!enc) continue;
        [enc setRenderPipelineState:pso];
        if (ubuf) [enc setFragmentBuffer:ubuf offset:0 atIndex:0];
        for (int t = 0; t < 8; ++t) {
            id<MTLTexture> src_tex = colortex(t, false);
            if (src_tex) [enc setFragmentTexture:src_tex atIndex:static_cast<NSUInteger>(t)];
        }
        [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        [enc endEncoding];

        if (pass.phase != metalrtx_iris::StagePhase::Final) {
            for (int idx : pass.color_outputs) {
                gles_.flip_color_target(idx);
            }
        }
    }
}

} // namespace metalrtx::renderer
