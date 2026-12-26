#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace metalrtx_iris {

enum class SpirvResourceKind : uint8_t {
    UniformBuffer = 0,
    StorageBuffer = 1,
    SampledImage  = 2,
    StorageImage  = 3,
    Sampler       = 4,
};

struct SpirvBindingInfo {
    uint32_t id = 0;
    uint32_t set = 0;
    uint32_t binding = 0;
    SpirvResourceKind kind = SpirvResourceKind::UniformBuffer;
    uint32_t image_dim = 0;     // SPIR-V Dim (1=2D, 2=3D, 3=Cube)
    bool is_depth = false;
    bool is_array = false;
    std::string debug_name;
};

struct SpirvReflectionReport {
    bool valid = false;
    uint32_t version = 0;
    uint32_t id_bound = 0;
    std::vector<SpirvBindingInfo> bindings;
    std::vector<uint32_t> ubo_bindings;
    std::vector<uint32_t> ssbo_bindings;
    std::vector<uint32_t> sampled_image_bindings;
    std::vector<uint32_t> storage_image_bindings;
    bool has_read_write_hazard = false;
};

/// Inspects a raw SPIR-V binary word stream (no external libraries required)
/// and extracts descriptor set/binding numbers, storage classes, image kinds,
/// and debug names for safe Metal resource binding and barrier planning.
SpirvReflectionReport inspect_spirv_bindings(const uint32_t* words, size_t word_count);

/// Convenience wrapper for std::vector<uint32_t>.
SpirvReflectionReport inspect_spirv_bindings(const std::vector<uint32_t>& words);

/// Detects binding overlaps or storage-image aliasing across vertex/fragment/compute stages.
bool detect_resource_hazards(const std::vector<SpirvBindingInfo>& bindings,
                             std::vector<std::string>& out_warnings);

/// Rewrites GLSL texture()/textureLod() calls on samplers listed in `linear_samplers`
/// to use an explicit bilinear filtering helper (`ml_sample_linear`), preventing
/// pixelated shadows and blocky noise textures when hardware linear filtering is unavailable.
std::string apply_linear_filter_rewrite(const std::string& glsl_source,
                                        const std::map<std::string, int>& sampler_filter_modes);

/// Collects sorted unique storage buffer (SSBO) binding indices from reflection output.
std::vector<uint32_t> collect_storage_buffer_indices(const SpirvReflectionReport& report);

} // namespace metalrtx_iris
