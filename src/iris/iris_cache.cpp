#include "metalrtx/iris_cache.hpp"
#include "metalrtx/cache_key.hpp"
#include "metalrtx/debug_save.hpp"
#include <algorithm>
#include <fstream>

namespace metalrtx_iris {

namespace {

constexpr uint32_t kCacheSig = 0x4843524Du; // "MRCH"
constexpr uint32_t kCacheVer = 1u;
constexpr uint32_t kMaxPrograms = 256u;
constexpr uint32_t kMaxBlobBytes = 16u * 1024u * 1024u;

uint32_t fnv1a_32(const uint8_t* data, size_t len) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < len; ++i) {
        h ^= static_cast<uint32_t>(data[i]);
        h *= 16777619u;
    }
    return h;
}

void write_u32(std::vector<uint8_t>& buf, uint32_t v) {
    buf.push_back(static_cast<uint8_t>(v & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
}

bool read_u32(const uint8_t* data, size_t size, size_t& pos, uint32_t& out) {
    if (pos + 4 > size) return false;
    out = static_cast<uint32_t>(data[pos]) |
          (static_cast<uint32_t>(data[pos + 1]) << 8) |
          (static_cast<uint32_t>(data[pos + 2]) << 16) |
          (static_cast<uint32_t>(data[pos + 3]) << 24);
    pos += 4;
    return true;
}

void write_str(std::vector<uint8_t>& buf, const std::string& s) {
    uint32_t n = static_cast<uint32_t>(std::min<size_t>(s.size(), kMaxBlobBytes));
    write_u32(buf, n);
    buf.insert(buf.end(), s.begin(), s.begin() + n);
}

bool read_str(const uint8_t* data, size_t size, size_t& pos, std::string& out) {
    uint32_t n = 0;
    if (!read_u32(data, size, pos, n) || n > kMaxBlobBytes || pos + n > size) return false;
    out.assign(reinterpret_cast<const char*>(data + pos), n);
    pos += n;
    return true;
}

} // namespace

std::string make_pack_cache_key(const IrisFiles& files,
                                int dimension,
                                const std::map<std::string, std::string>& option_overrides) {
    CacheKeyBuilder kb;
    kb.update_string("metalrtx-iris-cache-v1");
    kb.update_u32(static_cast<uint32_t>(dimension));
    kb.update_u32(static_cast<uint32_t>(files.files.size()));
    for (const auto& kv : files.files) {
        kb.update_string(kv.first);
        kb.update_u32(static_cast<uint32_t>(kv.second.size()));
        if (!kv.second.empty()) {
            kb.update_u32(fnv1a_32(reinterpret_cast<const uint8_t*>(kv.second.data()),
                                   std::min<size_t>(kv.second.size(), 4096u)));
        }
    }
    for (const auto& kv : option_overrides) {
        kb.update_string(kv.first);
        kb.update_string(kv.second);
    }
    return kb.hex();
}

std::vector<uint8_t> serialize_iris_cache(const IrisCacheEntry& entry) {
    std::vector<uint8_t> buf;
    buf.reserve(512);
    write_u32(buf, kCacheSig);
    write_u32(buf, kCacheVer);
    write_u32(buf, 0u); // checksum placeholder at byte 8
    write_str(buf, entry.pack_path);
    write_str(buf, entry.pack_fingerprint);
    write_str(buf, entry.options_digest);
    write_u32(buf, static_cast<uint32_t>(entry.dimension));

    uint32_t count = static_cast<uint32_t>(std::min<size_t>(entry.programs.size(), kMaxPrograms));
    write_u32(buf, count);
    for (uint32_t i = 0; i < count; ++i) {
        auto pbytes = serialize_metal_program(entry.programs[i]);
        write_u32(buf, static_cast<uint32_t>(pbytes.size()));
        buf.insert(buf.end(), pbytes.begin(), pbytes.end());
    }

    if (buf.size() >= 12) {
        uint32_t crc = fnv1a_32(buf.data() + 12, buf.size() - 12);
        buf[8]  = static_cast<uint8_t>(crc & 0xFFu);
        buf[9]  = static_cast<uint8_t>((crc >> 8) & 0xFFu);
        buf[10] = static_cast<uint8_t>((crc >> 16) & 0xFFu);
        buf[11] = static_cast<uint8_t>((crc >> 24) & 0xFFu);
    }
    return buf;
}

bool deserialize_iris_cache(const uint8_t* data, size_t size, IrisCacheEntry& out_entry) {
    out_entry = IrisCacheEntry{};
    if (!data || size < 16) return false;
    size_t pos = 0;
    uint32_t sig = 0, ver = 0, stored_crc = 0;
    if (!read_u32(data, size, pos, sig) || sig != kCacheSig) return false;
    if (!read_u32(data, size, pos, ver) || ver != kCacheVer) return false;
    if (!read_u32(data, size, pos, stored_crc)) return false;
    if (fnv1a_32(data + 12, size - 12) != stored_crc) return false;

    if (!read_str(data, size, pos, out_entry.pack_path)) return false;
    if (!read_str(data, size, pos, out_entry.pack_fingerprint)) return false;
    if (!read_str(data, size, pos, out_entry.options_digest)) return false;
    uint32_t dim = 0, count = 0;
    if (!read_u32(data, size, pos, dim)) return false;
    if (!read_u32(data, size, pos, count) || count > kMaxPrograms) return false;
    out_entry.dimension = static_cast<int>(dim);
    out_entry.format_version = ver;

    out_entry.programs.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t plen = 0;
        if (!read_u32(data, size, pos, plen) || plen > kMaxBlobBytes || pos + plen > size) {
            return false;
        }
        CachedMetalProgram prog;
        if (!deserialize_metal_program(data + pos, plen, prog)) return false;
        pos += plen;
        out_entry.programs.push_back(std::move(prog));
    }
    return pos == size;
}

bool iris_cache_save(const std::string& cache_dir,
                     const IrisCacheEntry& entry,
                     std::string& error_out) {
    if (cache_dir.empty() || entry.pack_fingerprint.empty()) {
        error_out = "invalid cache directory or fingerprint";
        return false;
    }
    auto bytes = serialize_iris_cache(entry);
    std::string payload(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    metalrtx_renderer::DebugSaver saver(cache_dir);
    return saver.save_text(entry.pack_fingerprint + ".icache", payload, error_out);
}

bool iris_cache_load(const std::string& cache_dir,
                     const std::string& key,
                     IrisCacheEntry& out_entry) {
    if (cache_dir.empty() || key.empty()) return false;
    std::string path = cache_dir + "/" + key + ".icache";
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs.is_open()) return false;
    std::streamsize sz = ifs.tellg();
    if (sz <= 0 || sz > static_cast<std::streamsize>(kMaxBlobBytes)) return false;
    ifs.seekg(0, std::ios::beg);
    std::vector<uint8_t> buf(static_cast<size_t>(sz));
    if (!ifs.read(reinterpret_cast<char*>(buf.data()), sz)) return false;
    return deserialize_iris_cache(buf.data(), buf.size(), out_entry) &&
           out_entry.pack_fingerprint == key;
}

} // namespace metalrtx_iris
