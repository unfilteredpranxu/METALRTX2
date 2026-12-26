#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace metalrtx_iris {

struct PlainUniformField {
    std::string type;
    std::string name;
    uint32_t offset = 0;   // std140 byte offset inside MLPlainUniforms
    uint32_t size = 0;     // byte size
    uint32_t array_len = 1;
};

struct PackedUniformBlock {
    std::string rewritten_glsl;
    std::vector<PlainUniformField> fields;
    uint32_t total_size = 0; // 16-byte aligned std140 size
    uint32_t binding_index = 1;
    bool modified = false;
};

/// Packs loose GLSL scalar/vector/matrix uniforms into a single std140 block
/// named MLPlainUniforms so glslang (Vulkan/SPIR-V rules) accepts them cleanly.
PackedUniformBlock pack_loose_uniforms_to_std140(const std::string& glsl_source,
                                                 uint32_t binding_index = 1);

/// Populates a zero-initialized std140 byte buffer matching MLPlainUniforms layout
/// from Iris scalar uniform values (safe identity defaults for missing matrices).
void fill_plain_uniform_buffer(const std::vector<PlainUniformField>& fields,
                               uint32_t total_size,
                               const std::map<std::string, float>& values,
                               std::vector<uint8_t>& out_bytes);

/// Scans SPIRV-Cross generated MSL for the exact [[buffer(N)]] slot assigned to
/// a named uniform struct (e.g. "MLIrisUniforms" or "MLPlainUniforms"), returning
/// -1 if the shader does not reference that block.
int find_msl_uniform_buffer_slot(const std::string& msl_source, const std::string& block_name);

/// Deduplicates/shares MSL sampler parameters so iOS Metal never exceeds its
/// 16-sampler hardware limit per shader stage.
std::string metal_share_samplers(const std::string& msl_source,
                                 uint32_t max_samplers = 16,
                                 uint32_t* out_original_count = nullptr,
                                 uint32_t* out_shared_count = nullptr);

struct CachedMetalStage {
    std::string entry_point;
    std::string msl_source;
    std::vector<uint32_t> sampler_remap;
};

struct CachedMetalProgram {
    std::string key;
    std::vector<CachedMetalStage> stages;
};

/// Serializes a translated Metal program into a checksummed binary blob.
std::vector<uint8_t> serialize_metal_program(const CachedMetalProgram& prog);

/// Deserializes and validates header signature, version, bounds, and FNV-1a checksum.
/// Returns false safely on any truncated or corrupted input (never throws).
bool deserialize_metal_program(const uint8_t* data, size_t size, CachedMetalProgram& out_prog);

/// Atomic disk persistence helpers using DebugSaver.
bool metal_save_program(const std::string& cache_dir, const CachedMetalProgram& prog, std::string& err_out);
bool metal_restore_program(const std::string& cache_dir, const std::string& key, CachedMetalProgram& out_prog);

} // namespace metalrtx_iris
