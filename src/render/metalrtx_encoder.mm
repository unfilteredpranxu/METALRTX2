#include "metalrtx/auto_logger.hpp"
#include "metalrtx/metalrtx_encoder.hpp"
#import <objc/runtime.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

namespace metalrtx::game {
const char kFactsKey = 0;
const char kDepthWriteKey = 0;

FrameDrawLedger& frame_draw_ledger() {
    static FrameDrawLedger instance;
    return instance;
}

namespace {
std::mutex& live_cam_mutex() {
    static std::mutex m;
    return m;
}
metalrtx_iris::BedrockCameraObservation gLiveCam{};
bool gHasLiveCam = false;
} // namespace

void reset_live_camera_frame() {
    std::lock_guard<std::mutex> lock(live_cam_mutex());
    gHasLiveCam = false;
}

bool get_live_camera(metalrtx_iris::BedrockCameraObservation& out_obs) {
    std::lock_guard<std::mutex> lock(live_cam_mutex());
    if (!gHasLiveCam) return false;
    out_obs = gLiveCam;
    return true;
}

static void extract_live_camera(const uint8_t* base, size_t len, MetalRTXFacts* facts) {
    if (!base || !facts || !facts.hasLiveCameraLayout) return;
    if (facts.uViewOffset < 0 || facts.uProjOffset < 0) return;
    size_t vOff = static_cast<size_t>(facts.uViewOffset);
    size_t pOff = static_cast<size_t>(facts.uProjOffset);
    if (vOff + 64 > len || pOff + 64 > len) return;

    metalrtx_iris::BedrockCameraObservation obs{};
    std::memcpy(obs.model_view, base + vOff, 64);
    std::memcpy(obs.projection, base + pOff, 64);
    // Filter out orthographic/HUD/inventory draws so they never overwrite the live
    // 3D world perspective camera matrices.
    if (!metalrtx_iris::is_perspective_projection(obs.projection)) {
        static int sSkipProjLogs = 0;
        if (sSkipProjLogs < 6) {
            ++sSkipProjLogs;
            char cbuf[256];
            std::snprintf(cbuf, sizeof(cbuf),
                          "non-persp proj[0=%.3f 5=%.3f 10=%.3f 11=%.3f 14=%.3f 15=%.3f] label=%s",
                          obs.projection[0], obs.projection[5], obs.projection[10],
                          obs.projection[11], obs.projection[14], obs.projection[15],
                          (facts.label && facts.label.UTF8String) ? facts.label.UTF8String : "?");
            autolog::log_line("CAM_SKIP", cbuf);
        }
        return;
    }
    if (facts.fogColorOffset >= 0 && static_cast<size_t>(facts.fogColorOffset) + 16 <= len) {
        float fc[4]{};
        std::memcpy(fc, base + facts.fogColorOffset, 16);
        obs.fog_rgb[0] = fc[0];
        obs.fog_rgb[1] = fc[1];
        obs.fog_rgb[2] = fc[2];
    }
    if (facts.fogControlOffset >= 0 && static_cast<size_t>(facts.fogControlOffset) + 16 <= len) {
        float fctrl[4]{};
        std::memcpy(fctrl, base + facts.fogControlOffset, 16);
        obs.fog_start_norm = fctrl[0];
        obs.fog_end_norm = fctrl[1];
        obs.fog_far_blocks = (fctrl[2] > 1.0f) ? fctrl[2] : 192.0f;
    }
    if (facts.viewPosTimeOffset >= 0 && static_cast<size_t>(facts.viewPosTimeOffset) + 16 <= len) {
        float vp[4]{};
        std::memcpy(vp, base + facts.viewPosTimeOffset, 16);
        obs.inv_translation_hint[0] = -vp[0];
        obs.inv_translation_hint[1] = -vp[1];
        obs.inv_translation_hint[2] = -vp[2];
    } else {
        // Derive camera position directly from column-major rigid view matrix (R^T * t)
        // when ViewPositionAndTime is absent from _mtl_u (ViewPosTime=-1).
        const float* mv = obs.model_view;
        const float tx = mv[12], ty = mv[13], tz = mv[14];
        obs.inv_translation_hint[0] = mv[0] * tx + mv[1] * ty + mv[2] * tz;
        obs.inv_translation_hint[1] = mv[4] * tx + mv[5] * ty + mv[6] * tz;
        obs.inv_translation_hint[2] = mv[8] * tx + mv[9] * ty + mv[10] * tz;
    }

    std::lock_guard<std::mutex> lock(live_cam_mutex());
    gLiveCam = obs;
    gHasLiveCam = true;
}

} // namespace metalrtx::game

@implementation MetalRTXFacts
@end

@implementation MetalRTXDepthRule
@end

namespace {
constexpr NSUInteger kMaxBufferSlots  = 31;
constexpr NSUInteger kMaxTextureSlots = 31;
constexpr NSUInteger kMaxSamplerSlots = 16;
} // namespace

/// Tracks complete Metal render-pass state across all slots, retrieves per-pipeline
/// MetalRTXFacts via objc_getAssociatedObject(pipeline, &kFactsKey), classifies draws,
/// and forwards cleanly to _realEncoder.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wprotocol"
@implementation MetalRTXEncoder {
    id _context;
    id _state;
    id<MTLRenderCommandEncoder> _realEncoder;
    MetalRTXFacts* _currentFacts;
    id<MTLRenderPipelineState> _pipelineState;
    id<MTLDepthStencilState> _depthStencilState;
    BOOL _depthWriteEnabled;

    std::vector<MTLViewport> _viewports;
    std::vector<MTLScissorRect> _scissors;

    MTLCullMode _cullMode;
    MTLWinding _winding;
    MTLDepthClipMode _depthClipMode;
    MTLTriangleFillMode _fillMode;
    float _depthBias;
    float _depthSlopeScale;
    float _depthClamp;
    float _blendRed, _blendGreen, _blendBlue, _blendAlpha;
    uint32_t _frontStencilRef;
    uint32_t _backStencilRef;

    std::array<id<MTLBuffer>, kMaxBufferSlots> _vertexBuffers;
    std::array<NSUInteger, kMaxBufferSlots> _vertexOffsets;
    std::array<std::vector<uint8_t>, kMaxBufferSlots> _vertexInlineBytes;
    std::array<id<MTLTexture>, kMaxTextureSlots> _vertexTextures;
    std::array<id<MTLSamplerState>, kMaxSamplerSlots> _vertexSamplers;

    std::array<id<MTLBuffer>, kMaxBufferSlots> _fragmentBuffers;
    std::array<NSUInteger, kMaxBufferSlots> _fragmentOffsets;
    std::array<id<MTLTexture>, kMaxTextureSlots> _fragmentTextures;
    std::array<id<MTLSamplerState>, kMaxSamplerSlots> _fragmentSamplers;

    BOOL _virtualPass;
}

- (instancetype)initOn:(id)context
                  with:(id)state
                  real:(id<MTLRenderCommandEncoder>)realEncoder {
    self = [super init];
    if (self) {
        _context = context;
        _state = state;
        _realEncoder = realEncoder;
        _virtualPass = (realEncoder == nil);
        _cullMode = MTLCullModeNone;
        _winding = MTLWindingClockwise;
        _depthClipMode = MTLDepthClipModeClip;
        _fillMode = MTLTriangleFillModeFill;
        _vertexBuffers.fill(nil);
        _vertexOffsets.fill(0);
        _vertexTextures.fill(nil);
        _vertexSamplers.fill(nil);
        _fragmentBuffers.fill(nil);
        _fragmentOffsets.fill(0);
        _fragmentTextures.fill(nil);
        _fragmentSamplers.fill(nil);
    }
    return self;
}

- (id)forwardingTargetForSelector:(SEL)aSelector {
    if ([_realEncoder respondsToSelector:aSelector]) {
        return _realEncoder;
    }
    return [super forwardingTargetForSelector:aSelector];
}

- (BOOL)respondsToSelector:(SEL)aSelector {
    return [super respondsToSelector:aSelector] ||
           [_realEncoder respondsToSelector:aSelector];
}

- (BOOL)conformsToProtocol:(Protocol*)aProtocol {
    return [super conformsToProtocol:aProtocol] ||
           [_realEncoder conformsToProtocol:aProtocol];
}

// --- Debug / Labeling ---
- (id<MTLDevice>)device { return _realEncoder.device; }
- (NSString*)label { return _realEncoder.label; }
- (void)setLabel:(NSString*)label { _realEncoder.label = label; }
- (void)pushDebugGroup:(NSString*)string { [_realEncoder pushDebugGroup:string]; }
- (void)popDebugGroup { [_realEncoder popDebugGroup]; }
- (void)insertDebugSignpost:(NSString*)string { [_realEncoder insertDebugSignpost:string]; }

// --- Pipeline & Rasterizer State (matches 0x0000a9ac - 0x0000af58) ---
- (void)setRenderPipelineState:(id<MTLRenderPipelineState>)pipelineState {
    if (pipelineState != _pipelineState) {
        _currentFacts = pipelineState
            ? objc_getAssociatedObject(pipelineState, &metalrtx::game::kFactsKey)
            : nil;
    }
    _pipelineState = pipelineState;
    [_realEncoder setRenderPipelineState:pipelineState];
}

- (void)setDepthStencilState:(id<MTLDepthStencilState>)depthStencilState {
    _depthStencilState = depthStencilState;
    NSNumber* dw = depthStencilState
        ? objc_getAssociatedObject(depthStencilState, &metalrtx::game::kDepthWriteKey)
        : nil;
    _depthWriteEnabled = dw ? [dw boolValue] : YES;
    [_realEncoder setDepthStencilState:depthStencilState];
}

- (void)setViewport:(MTLViewport)viewport {
    _viewports.assign(1, viewport);
    [_realEncoder setViewport:viewport];
}

- (void)setViewports:(const MTLViewport*)viewports count:(NSUInteger)count {
    _viewports.assign(viewports, viewports + count);
    [_realEncoder setViewports:viewports count:count];
}

- (void)setScissorRect:(MTLScissorRect)rect {
    _scissors.assign(1, rect);
    [_realEncoder setScissorRect:rect];
}

- (void)setScissorRects:(const MTLScissorRect*)rects count:(NSUInteger)count {
    _scissors.assign(rects, rects + count);
    [_realEncoder setScissorRects:rects count:count];
}

- (void)setCullMode:(MTLCullMode)cullMode {
    _cullMode = cullMode;
    [_realEncoder setCullMode:cullMode];
}

- (void)setFrontFacingWinding:(MTLWinding)frontFacingWinding {
    _winding = frontFacingWinding;
    [_realEncoder setFrontFacingWinding:frontFacingWinding];
}

- (void)setDepthClipMode:(MTLDepthClipMode)depthClipMode {
    _depthClipMode = depthClipMode;
    [_realEncoder setDepthClipMode:depthClipMode];
}

- (void)setTriangleFillMode:(MTLTriangleFillMode)fillMode {
    _fillMode = fillMode;
    [_realEncoder setTriangleFillMode:fillMode];
}

- (void)setDepthBias:(float)depthBias slopeScale:(float)slopeScale clamp:(float)clamp {
    _depthBias = depthBias;
    _depthSlopeScale = slopeScale;
    _depthClamp = clamp;
    [_realEncoder setDepthBias:depthBias slopeScale:slopeScale clamp:clamp];
}

- (void)setBlendColorRed:(float)red green:(float)green blue:(float)blue alpha:(float)alpha {
    _blendRed = red;
    _blendGreen = green;
    _blendBlue = blue;
    _blendAlpha = alpha;
    [_realEncoder setBlendColorRed:red green:green blue:blue alpha:alpha];
}

- (void)setStencilReferenceValue:(uint32_t)referenceValue {
    _frontStencilRef = referenceValue;
    _backStencilRef = referenceValue;
    [_realEncoder setStencilReferenceValue:referenceValue];
}

- (void)setStencilFrontReferenceValue:(uint32_t)frontRef backReferenceValue:(uint32_t)backRef {
    _frontStencilRef = frontRef;
    _backStencilRef = backRef;
    [_realEncoder setStencilFrontReferenceValue:frontRef backReferenceValue:backRef];
}

// --- Vertex Resource Slots (matches 0x0000af74 - 0x0000b3ec) ---
- (void)setVertexBuffer:(id<MTLBuffer>)buffer offset:(NSUInteger)offset atIndex:(NSUInteger)index {
    if (index < kMaxBufferSlots) {
        _vertexBuffers[index] = buffer;
        _vertexOffsets[index] = offset;
        _vertexInlineBytes[index].clear();
    }
    [_realEncoder setVertexBuffer:buffer offset:offset atIndex:index];
}

- (void)setVertexBufferOffset:(NSUInteger)offset atIndex:(NSUInteger)index {
    if (index < kMaxBufferSlots) _vertexOffsets[index] = offset;
    [_realEncoder setVertexBufferOffset:offset atIndex:index];
}

- (void)setVertexBuffers:(const id<MTLBuffer>*)buffers offsets:(const NSUInteger*)offsets withRange:(NSRange)range {
    for (NSUInteger i = 0; i < range.length; ++i) {
        NSUInteger idx = range.location + i;
        if (idx < kMaxBufferSlots) {
            _vertexBuffers[idx] = buffers[i];
            _vertexOffsets[idx] = offsets[i];
            _vertexInlineBytes[idx].clear();
        }
    }
    [_realEncoder setVertexBuffers:buffers offsets:offsets withRange:range];
}

- (void)setVertexBytes:(const void*)bytes length:(NSUInteger)length atIndex:(NSUInteger)index {
    if (index < kMaxBufferSlots) {
        _vertexBuffers[index] = nil;
        _vertexOffsets[index] = 0;
        if (bytes && length > 0 && length <= 4096) {
            const uint8_t* ptr = static_cast<const uint8_t*>(bytes);
            _vertexInlineBytes[index].assign(ptr, ptr + length);
        } else {
            _vertexInlineBytes[index].clear();
        }
    }
    [_realEncoder setVertexBytes:bytes length:length atIndex:index];
}

- (void)setVertexTexture:(id<MTLTexture>)texture atIndex:(NSUInteger)index {
    if (index < kMaxTextureSlots) _vertexTextures[index] = texture;
    [_realEncoder setVertexTexture:texture atIndex:index];
}

- (void)setVertexTextures:(const id<MTLTexture>*)textures withRange:(NSRange)range {
    for (NSUInteger i = 0; i < range.length; ++i) {
        NSUInteger idx = range.location + i;
        if (idx < kMaxTextureSlots) _vertexTextures[idx] = textures[i];
    }
    [_realEncoder setVertexTextures:textures withRange:range];
}

- (void)setVertexSamplerState:(id<MTLSamplerState>)sampler atIndex:(NSUInteger)index {
    if (index < kMaxSamplerSlots) _vertexSamplers[index] = sampler;
    [_realEncoder setVertexSamplerState:sampler atIndex:index];
}

- (void)setVertexSamplerStates:(const id<MTLSamplerState>*)samplers withRange:(NSRange)range {
    for (NSUInteger i = 0; i < range.length; ++i) {
        NSUInteger idx = range.location + i;
        if (idx < kMaxSamplerSlots) _vertexSamplers[idx] = samplers[i];
    }
    [_realEncoder setVertexSamplerStates:samplers withRange:range];
}

// --- Fragment Resource Slots (matches 0x0000b48c - 0x0000b8e0) ---
- (void)setFragmentBuffer:(id<MTLBuffer>)buffer offset:(NSUInteger)offset atIndex:(NSUInteger)index {
    if (index < kMaxBufferSlots) {
        _fragmentBuffers[index] = buffer;
        _fragmentOffsets[index] = offset;
    }
    [_realEncoder setFragmentBuffer:buffer offset:offset atIndex:index];
}

- (void)setFragmentBufferOffset:(NSUInteger)offset atIndex:(NSUInteger)index {
    if (index < kMaxBufferSlots) _fragmentOffsets[index] = offset;
    [_realEncoder setFragmentBufferOffset:offset atIndex:index];
}

- (void)setFragmentBuffers:(const id<MTLBuffer>*)buffers offsets:(const NSUInteger*)offsets withRange:(NSRange)range {
    for (NSUInteger i = 0; i < range.length; ++i) {
        NSUInteger idx = range.location + i;
        if (idx < kMaxBufferSlots) {
            _fragmentBuffers[idx] = buffers[i];
            _fragmentOffsets[idx] = offsets[i];
        }
    }
    [_realEncoder setFragmentBuffers:buffers offsets:offsets withRange:range];
}

- (void)setFragmentBytes:(const void*)bytes length:(NSUInteger)length atIndex:(NSUInteger)index {
    if (index < kMaxBufferSlots) {
        _fragmentBuffers[index] = nil;
        _fragmentOffsets[index] = 0;
    }
    [_realEncoder setFragmentBytes:bytes length:length atIndex:index];
}

- (void)setFragmentTexture:(id<MTLTexture>)texture atIndex:(NSUInteger)index {
    if (index < kMaxTextureSlots) _fragmentTextures[index] = texture;
    [_realEncoder setFragmentTexture:texture atIndex:index];
}

- (void)setFragmentTextures:(const id<MTLTexture>*)textures withRange:(NSRange)range {
    for (NSUInteger i = 0; i < range.length; ++i) {
        NSUInteger idx = range.location + i;
        if (idx < kMaxTextureSlots) _fragmentTextures[idx] = textures[i];
    }
    [_realEncoder setFragmentTextures:textures withRange:range];
}

- (void)setFragmentSamplerState:(id<MTLSamplerState>)sampler atIndex:(NSUInteger)index {
    if (index < kMaxSamplerSlots) _fragmentSamplers[index] = sampler;
    [_realEncoder setFragmentSamplerState:sampler atIndex:index];
}

- (void)setFragmentSamplerStates:(const id<MTLSamplerState>*)samplers withRange:(NSRange)range {
    for (NSUInteger i = 0; i < range.length; ++i) {
        NSUInteger idx = range.location + i;
        if (idx < kMaxSamplerSlots) _fragmentSamplers[idx] = samplers[i];
    }
    [_realEncoder setFragmentSamplerStates:samplers withRange:range];
}

// --- Classification & Draw Routing (matches 0x0000b984 - 0x0000e75c) ---
- (BOOL)terrain:(id)arg { (void)arg; return _currentFacts && _currentFacts.isTerrain; }
- (BOOL)sky:(id)arg in:(id)pass { (void)arg; (void)pass; return _currentFacts && _currentFacts.isSky; }
- (BOOL)inWorld:(id)arg { (void)arg; return _currentFacts != nil; }
- (BOOL)behindWorld:(id)arg { (void)arg; return _currentFacts && _currentFacts.isSky; }
- (BOOL)theirs:(id)arg { (void)arg; return _currentFacts == nil; }
- (BOOL)clearsDepth { return NO; }
- (void)keepBack:(id)arg hand:(BOOL)hand { (void)arg; (void)hand; }
- (void)settle:(BOOL)finalPass { (void)finalPass; }

- (void)draw:(const metalrtx::game::GameDraw&)draw {
    if (!_realEncoder) return;

    metalrtx::game::DrawValidationInput vi{};
    vi.count = static_cast<uint64_t>(draw.count);
    vi.instance_count = static_cast<uint64_t>(draw.instanceCount);
    vi.indexed = (draw.indexBuffer != nil);
    vi.has_index_buffer = (draw.indexBuffer != nil);
    vi.index_buffer_length = draw.indexBuffer ? static_cast<uint64_t>(draw.indexBuffer.length) : 0;
    vi.index_buffer_offset = static_cast<uint64_t>(draw.indexBufferOffset);
    vi.index_stride = draw.indexIsUInt32 ? 4u : 2u;
    vi.has_vertex_buffer0 = YES; // inline vertexBytes or bound slot may carry vertex stream

    if (metalrtx::game::validate_draw_call(vi) != metalrtx::game::DrawValidationStatus::Ok) {
        metalrtx::game::CapturedDrawMeta rejected{};
        rejected.vertex_or_index_count = 0;
        metalrtx::game::frame_draw_ledger().record(rejected, false);
        return;
    }

    if (_currentFacts) {
        if (_currentFacts.hasLiveCameraLayout &&
            _currentFacts.mtlUniformSlot >= 0 &&
            static_cast<NSUInteger>(_currentFacts.mtlUniformSlot) < kMaxBufferSlots) {
            NSUInteger slot = static_cast<NSUInteger>(_currentFacts.mtlUniformSlot);
            if (!_vertexInlineBytes[slot].empty()) {
                metalrtx::game::extract_live_camera(
                    _vertexInlineBytes[slot].data(),
                    _vertexInlineBytes[slot].size(),
                    _currentFacts);
            } else {
                id<MTLBuffer> ubuf = _vertexBuffers[slot];
                NSUInteger uoff = _vertexOffsets[slot];
                if (ubuf && ubuf.storageMode != MTLStorageModePrivate && uoff < ubuf.length) {
                    const uint8_t* raw = static_cast<const uint8_t*>(ubuf.contents);
                    if (raw) {
                        metalrtx::game::extract_live_camera(raw + uoff, ubuf.length - uoff, _currentFacts);
                    }
                } else if (ubuf && ubuf.storageMode == MTLStorageModePrivate) {
                    static int sPrivLogs = 0;
                    if (sPrivLogs < 4) {
                        ++sPrivLogs;
                        metalrtx::autolog::log_line("CAM_SKIP", "vertex _mtl_u buffer uses MTLStorageModePrivate");
                    }
                }
            }
        }
        const bool depthWrite = (_depthWriteEnabled == YES);
        const bool blended = (_currentFacts.isBlended == YES) || (_currentFacts.isWater == YES);
        auto bucket = metalrtx::game::classify_draw_bucket(
            _currentFacts.isTerrain == YES,
            _currentFacts.isWater == YES,
            _currentFacts.isWeather == YES,
            _currentFacts.isSky == YES,
            _currentFacts.isHand == YES,
            _currentFacts.isEntity == YES,
            _currentFacts.bedrockFlags,
            depthWrite,
            blended);
        if (_currentFacts.isCutout && bucket == metalrtx::game::DrawBucket::OpaqueTerrain) {
            bucket = metalrtx::game::DrawBucket::CutoutTerrain;
        }
        metalrtx::game::CapturedDrawMeta meta{};
        meta.bucket = bucket;
        meta.vertex_or_index_count = static_cast<uint32_t>(std::min<NSUInteger>(draw.count, UINT32_MAX));
        meta.instance_count = static_cast<uint32_t>(std::min<NSUInteger>(draw.instanceCount, UINT32_MAX));
        meta.indexed = (draw.indexBuffer != nil);
        meta.primary_texture_slot = static_cast<int32_t>(_currentFacts.primaryTextureIndex);
        NSString* lbl = _currentFacts.label;
        bool isEndSky = (bucket == metalrtx::game::DrawBucket::Sky) && lbl &&
                        [[lbl lowercaseString] containsString:@"end_sky"];
        metalrtx::game::frame_draw_ledger().record(meta, isEndSky);
    }

    if (draw.indexBuffer) {
        MTLIndexType idxType = draw.indexIsUInt32 ? MTLIndexTypeUInt32 : MTLIndexTypeUInt16;
        [_realEncoder drawIndexedPrimitives:draw.primitiveType
                                 indexCount:draw.count
                                  indexType:idxType
                                indexBuffer:draw.indexBuffer
                          indexBufferOffset:draw.indexBufferOffset
                              instanceCount:draw.instanceCount
                                 baseVertex:draw.baseVertexOrStart
                               baseInstance:draw.baseInstance];
    } else {
        NSUInteger start = (draw.baseVertexOrStart >= 0)
            ? static_cast<NSUInteger>(draw.baseVertexOrStart) : 0;
        [_realEncoder drawPrimitives:draw.primitiveType
                         vertexStart:start
                         vertexCount:draw.count
                       instanceCount:draw.instanceCount
                        baseInstance:draw.baseInstance];
    }
}

- (void)drawIndexedPrimitives:(MTLPrimitiveType)primitiveType
                   indexCount:(NSUInteger)indexCount
                    indexType:(MTLIndexType)indexType
                  indexBuffer:(id<MTLBuffer>)indexBuffer
            indexBufferOffset:(NSUInteger)indexBufferOffset {
    metalrtx::game::GameDraw d{};
    d.primitiveType = primitiveType;
    d.count = indexCount;
    d.indexBuffer = indexBuffer;
    d.indexIsUInt32 = (indexType == MTLIndexTypeUInt32);
    d.indexBufferOffset = indexBufferOffset;
    d.instanceCount = 1;
    [self draw:d];
}

- (void)drawIndexedPrimitives:(MTLPrimitiveType)primitiveType
                   indexCount:(NSUInteger)indexCount
                    indexType:(MTLIndexType)indexType
                  indexBuffer:(id<MTLBuffer>)indexBuffer
            indexBufferOffset:(NSUInteger)indexBufferOffset
                instanceCount:(NSUInteger)instanceCount {
    metalrtx::game::GameDraw d{};
    d.primitiveType = primitiveType;
    d.count = indexCount;
    d.indexBuffer = indexBuffer;
    d.indexIsUInt32 = (indexType == MTLIndexTypeUInt32);
    d.indexBufferOffset = indexBufferOffset;
    d.instanceCount = instanceCount;
    [self draw:d];
}

- (void)drawIndexedPrimitives:(MTLPrimitiveType)primitiveType
                   indexCount:(NSUInteger)indexCount
                    indexType:(MTLIndexType)indexType
                  indexBuffer:(id<MTLBuffer>)indexBuffer
            indexBufferOffset:(NSUInteger)indexBufferOffset
                instanceCount:(NSUInteger)instanceCount
                   baseVertex:(NSInteger)baseVertex
                 baseInstance:(NSUInteger)baseInstance {
    metalrtx::game::GameDraw d{};
    d.primitiveType = primitiveType;
    d.count = indexCount;
    d.indexBuffer = indexBuffer;
    d.indexIsUInt32 = (indexType == MTLIndexTypeUInt32);
    d.indexBufferOffset = indexBufferOffset;
    d.instanceCount = instanceCount;
    d.baseVertexOrStart = baseVertex;
    d.baseInstance = baseInstance;
    [self draw:d];
}

- (void)drawPrimitives:(MTLPrimitiveType)primitiveType
           vertexStart:(NSUInteger)vertexStart
           vertexCount:(NSUInteger)vertexCount {
    metalrtx::game::GameDraw d{};
    d.primitiveType = primitiveType;
    d.count = vertexCount;
    d.instanceCount = 1;
    d.baseVertexOrStart = static_cast<NSInteger>(vertexStart);
    [self draw:d];
}

- (void)drawPrimitives:(MTLPrimitiveType)primitiveType
           vertexStart:(NSUInteger)vertexStart
           vertexCount:(NSUInteger)vertexCount
         instanceCount:(NSUInteger)instanceCount {
    metalrtx::game::GameDraw d{};
    d.primitiveType = primitiveType;
    d.count = vertexCount;
    d.instanceCount = instanceCount;
    d.baseVertexOrStart = static_cast<NSInteger>(vertexStart);
    [self draw:d];
}

- (void)drawPrimitives:(MTLPrimitiveType)primitiveType
           vertexStart:(NSUInteger)vertexStart
           vertexCount:(NSUInteger)vertexCount
         instanceCount:(NSUInteger)instanceCount
          baseInstance:(NSUInteger)baseInstance {
    metalrtx::game::GameDraw d{};
    d.primitiveType = primitiveType;
    d.count = vertexCount;
    d.instanceCount = instanceCount;
    d.baseVertexOrStart = static_cast<NSInteger>(vertexStart);
    d.baseInstance = baseInstance;
    [self draw:d];
}

- (void)endEncoding {
    if (_virtualPass) {
        [self settle:YES];
    }
    [_realEncoder endEncoding];
}

@end
#pragma clang diagnostic pop
