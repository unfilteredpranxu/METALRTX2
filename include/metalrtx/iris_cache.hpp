#pragma once
#include "metalrtx/iris_pipeline.hpp"
#include "metalrtx/metal_translator.hpp"
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace metalrtx_iris {

struct IrisCacheEntry {
    std::string pack_path;
    std::string pack_fingerprint; // computed from file count + size + stage names
    std::string options_digest;   // deterministic FNV-1a over sorted option overrides
    int dimension = 0;
    uint32_t format_version = 1u;
    std::vector<CachedMetalProgram> programs;
};

/// Computes a deterministic hex cache key from pack files, dimension, target,
/// and active option overrides (safe across platforms, zero randomness).
std::string make_pack_cache_key(const IrisFiles& files,
                                int dimension,
                                const std::map<std::string, std::string>& option_overrides);

/// Serializes a complete IrisCacheEntry (header, checksum, metadata, all translated
/// Metal programs) into a self-validating binary blob.
std::vector<uint8_t> serialize_iris_cache(const IrisCacheEntry& entry);

/// Deserializes and validates header signature, version, bounds, and FNV-1a checksum.
bool deserialize_iris_cache(const uint8_t* data, size_t size, IrisCacheEntry& out_entry);

/// Atomic disk save/load helpers backed by DebugSaver.
bool iris_cache_save(const std::string& cache_dir,
                     const IrisCacheEntry& entry,
                     std::string& error_out);

bool iris_cache_load(const std::string& cache_dir,
                     const std::string& key,
                     IrisCacheEntry& out_entry);

} // namespace metalrtx_iris
