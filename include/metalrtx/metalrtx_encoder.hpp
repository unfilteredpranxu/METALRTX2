#pragma once
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include "metalrtx/bedrock_frame.hpp"
#include "metalrtx/draw_capture.hpp"
#include <array>
#include <cstdint>

NS_ASSUME_NONNULL_BEGIN

namespace metalrtx::game {

struct GameDraw {
    MTLPrimitiveType primitiveType = MTLPrimitiveTypeTriangle;
    NSUInteger count = 0;               // indexCount (indexed) or vertexCount (non-indexed)
    __unsafe_unretained id<MTLBuffer> _Nullable indexBuffer = nil;
    bool indexIsUInt32 = false;         // MTLIndexTypeUInt32 == 1
    NSUInteger indexBufferOffset = 0;
    NSUInteger instanceCount = 1;
    NSInteger baseVertexOrStart = 0;    // baseVertex (indexed) or vertexStart (non-indexed)
    NSUInteger baseInstance = 0;
};

struct BufferSlot {
    __strong id<MTLBuffer> _Nullable buffer = nil;
    NSUInteger offset = 0;
    bool isInlineBytes = false;
};

/// Associated-object key used by setRenderPipelineState: to retrieve MetalRTXFacts.
extern const char kFactsKey;
/// Associated-object key storing NSNumber(BOOL) depthWriteEnabled on MTLDepthStencilState.
extern const char kDepthWriteKey;

/// Shared bounded per-frame draw ledger populated by MetalRTXEncoder.
FrameDrawLedger& frame_draw_ledger();

/// Consumes the latest live Bedrock _mtl_u camera/fog/time snapshot captured from terrain draws.
bool get_live_camera(metalrtx_iris::BedrockCameraObservation& out_obs);
void reset_live_camera_frame();

/// Swizzles MTLDevice newLibraryWithSource:* to capture shader sources for classification.
void shader_texts_hook(id<MTLDevice> device);

/// Attaches a MetalRTXFacts instance to a compiled pipeline state descriptor
/// (optionally inspecting fragment sampler bindings via MTLRenderPipelineReflection).
void tag_pipeline_state(id<MTLRenderPipelineState> pso,
                        MTLRenderPipelineDescriptor* desc,
                        MTLRenderPipelineReflection* _Nullable reflection);

} // namespace metalrtx::game

@interface MetalRTXFacts : NSObject
@property (nonatomic, copy, nullable) NSString* label;
@property (nonatomic, assign) BOOL isTerrain;
@property (nonatomic, assign) BOOL isCutout;
@property (nonatomic, assign) BOOL isSky;
@property (nonatomic, assign) BOOL isWater;
@property (nonatomic, assign) BOOL isWeather;
@property (nonatomic, assign) BOOL isHand;
@property (nonatomic, assign) BOOL isEntity;
@property (nonatomic, assign) BOOL isBlended;
@property (nonatomic, assign) uint32_t bedrockFlags;
@property (nonatomic, assign) NSInteger primaryTextureIndex;
// Exact Bedrock _mtl_u vertex uniform layout recovered via MTLRenderPipelineReflection
@property (nonatomic, assign) BOOL hasLiveCameraLayout;
@property (nonatomic, assign) NSInteger mtlUniformSlot;
@property (nonatomic, assign) NSInteger uModelOffset;
@property (nonatomic, assign) NSInteger uViewOffset;
@property (nonatomic, assign) NSInteger uProjOffset;
@property (nonatomic, assign) NSInteger fogColorOffset;
@property (nonatomic, assign) NSInteger fogControlOffset;
@property (nonatomic, assign) NSInteger viewPosTimeOffset;
@end

@interface MetalRTXDepthRule : NSObject
@property (nonatomic, assign) MTLCompareFunction compareFunction;
@property (nonatomic, assign) BOOL depthWriteEnabled;
@end

/// MetalRTXEncoder.
/// Intercepts pipeline, depth/stencil, viewport, scissor, rasterizer, blend,
/// stencil, vertex/fragment buffer/texture/sampler slots, and all draw calls.
@interface MetalRTXEncoder : NSObject <MTLRenderCommandEncoder>

@property (nonatomic, strong, readonly) id context;
@property (nonatomic, strong, readonly) id state;
@property (nonatomic, strong, readonly, nullable) id<MTLRenderCommandEncoder> realEncoder;
@property (nonatomic, strong, readonly, nullable) MetalRTXFacts* currentFacts;

- (instancetype)initOn:(id)context
                  with:(id)state
                  real:(nullable id<MTLRenderCommandEncoder>)realEncoder;

- (BOOL)terrain:(id)arg;
- (BOOL)sky:(id)arg in:(id)pass;
- (BOOL)inWorld:(id)arg;
- (BOOL)behindWorld:(id)arg;
- (BOOL)theirs:(id)arg;
- (BOOL)clearsDepth;
- (void)keepBack:(id)arg hand:(BOOL)hand;
- (void)settle:(BOOL)finalPass;
- (void)draw:(const metalrtx::game::GameDraw&)draw;

@end

NS_ASSUME_NONNULL_END
