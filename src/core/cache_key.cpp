#include "metalrtx/cache_key.hpp"
#include <cstdio>

namespace metalrtx_iris {

namespace {
constexpr uint64_t kFnvOffsetBasis = 14695981039346656037ULL;
constexpr uint64_t kFnvPrime = 1099511628211ULL;
} // namespace

CacheKeyBuilder::CacheKeyBuilder() : hash_(kFnvOffsetBasis) {}

void CacheKeyBuilder::update(const void* data, size_t size) {
    const auto* bytes = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < size; ++i) {
        hash_ ^= static_cast<uint64_t>(bytes[i]);
        hash_ *= kFnvPrime;
    }
}

void CacheKeyBuilder::update_string(const std::string& s) {
    update_u32(static_cast<uint32_t>(s.size()));
    if (!s.empty()) {
        update(s.data(), s.size());
    }
}

void CacheKeyBuilder::update_u32(uint32_t v) {
    update(&v, sizeof(v));
}

std::string CacheKeyBuilder::hex() const {
    char buf[17];
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(hash_));
    return std::string(buf);
}

} // namespace metalrtx_iris
