#pragma once
#include <cstdint>
#include <string>

namespace metalrtx_iris {

/// Deterministic cross-platform 64-bit FNV-1a cache key builder for shader pack
/// options, stages, and target pipeline variants (hex-encoded 16 chars).
class CacheKeyBuilder {
public:
    CacheKeyBuilder();
    void update(const void* data, size_t size);
    void update_string(const std::string& s);
    void update_u32(uint32_t v);
    uint64_t digest() const { return hash_; }
    std::string hex() const;

private:
    uint64_t hash_;
};

} // namespace metalrtx_iris
