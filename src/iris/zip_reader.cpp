#include "metalrtx/zip_reader.hpp"
#include <cstdint>
#include <fstream>
#include <vector>
#include <zlib.h>

namespace metalrtx_pack {

namespace {

uint16_t read_u16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

uint32_t read_u32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

bool inflate_deflate(const uint8_t* src, size_t src_len, size_t expected_len, std::string& out) {
    out.assign(expected_len, '\0');
    z_stream zs{};
    zs.next_in = const_cast<Bytef*>(reinterpret_cast<const Bytef*>(src));
    zs.avail_in = static_cast<uInt>(src_len);
    if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) {
        return false;
    }
    zs.next_out = reinterpret_cast<Bytef*>(&out[0]);
    zs.avail_out = static_cast<uInt>(expected_len);

    int ret = inflate(&zs, Z_FINISH);
    bool ok = (ret == Z_STREAM_END) || (ret == Z_OK && zs.total_out == expected_len);
    if (ret != Z_STREAM_END && zs.avail_out == 0 && ok) {
        // Output filled cleanly; accept exact match.
    }
    size_t produced = zs.total_out;
    inflateEnd(&zs);
    if (!ok) return false;
    out.resize(produced);
    return true;
}

} // namespace

bool read_zip_entries(const std::string& zip_path,
                      std::map<std::string, std::string>& out_entries,
                      std::string& error_out) {
    out_entries.clear();
    error_out.clear();

    std::ifstream ifs(zip_path, std::ios::binary | std::ios::ate);
    if (!ifs) {
        error_out = "Failed opening zip file: " + zip_path;
        return false;
    }
    std::streamsize file_size = ifs.tellg();
    if (file_size < 22) {
        error_out = "Zip file too small: " + zip_path;
        return false;
    }
    ifs.seekg(0, std::ios::beg);
    std::vector<uint8_t> buf(static_cast<size_t>(file_size));
    if (!ifs.read(reinterpret_cast<char*>(buf.data()), file_size)) {
        error_out = "Failed reading zip bytes: " + zip_path;
        return false;
    }

    // Locate End of Central Directory (EOCD) signature 0x06054b50 within trailing 64KB + 22B
    size_t search_start = (buf.size() > 65557) ? (buf.size() - 65557) : 0;
    size_t eocd = std::string::npos;
    for (size_t i = buf.size() - 22;; --i) {
        if (buf[i] == 0x50 && buf[i + 1] == 0x4b && buf[i + 2] == 0x05 && buf[i + 3] == 0x06) {
            eocd = i;
            break;
        }
        if (i == search_start) break;
    }
    if (eocd == std::string::npos) {
        error_out = "Missing EOCD record in zip: " + zip_path;
        return false;
    }

    uint16_t entry_count = read_u16(&buf[eocd + 10]);
    uint32_t cd_offset = read_u32(&buf[eocd + 16]);
    if (cd_offset == 0xFFFFFFFFu || entry_count == 0xFFFFu) {
        error_out = "Zip64 archives are not supported: " + zip_path;
        return false;
    }
    if (static_cast<size_t>(cd_offset) >= buf.size()) {
        error_out = "Invalid central directory offset in zip: " + zip_path;
        return false;
    }
    size_t pos = cd_offset;

    for (uint16_t idx = 0; idx < entry_count; ++idx) {
        if (pos + 46 > buf.size()) {
            error_out = "Truncated central directory entry";
            return false;
        }
        if (read_u32(&buf[pos]) != 0x02014b50u) {
            error_out = "Invalid central directory signature";
            return false;
        }
        uint16_t method = read_u16(&buf[pos + 10]);
        uint32_t comp_size = read_u32(&buf[pos + 20]);
        uint32_t uncomp_size = read_u32(&buf[pos + 24]);
        uint16_t name_len = read_u16(&buf[pos + 28]);
        uint16_t extra_len = read_u16(&buf[pos + 30]);
        uint16_t comment_len = read_u16(&buf[pos + 32]);
        uint32_t lfh_offset = read_u32(&buf[pos + 42]);

        if (pos + 46 + name_len > buf.size()) {
            error_out = "Truncated entry filename";
            return false;
        }
        std::string name(reinterpret_cast<const char*>(&buf[pos + 46]), name_len);
        pos += 46 + name_len + extra_len + comment_len;

        if (name.empty() || name.back() == '/') continue; // directory entry
        if (name.rfind("__MACOSX/", 0) == 0 || name.find("/__MACOSX/") != std::string::npos ||
            name == ".DS_Store" ||
            (name.size() >= 10 && name.compare(name.size() - 10, 10, "/.DS_Store") == 0)) {
            continue; // skip macOS finder metadata
        }
        if (lfh_offset + 30 > buf.size() || read_u32(&buf[lfh_offset]) != 0x04034b50u) {
            error_out = "Invalid local file header for: " + name;
            return false;
        }
        uint16_t lfh_name_len = read_u16(&buf[lfh_offset + 26]);
        uint16_t lfh_extra_len = read_u16(&buf[lfh_offset + 28]);
        size_t data_off = static_cast<size_t>(lfh_offset) + 30 + lfh_name_len + lfh_extra_len;
        if (data_off + comp_size > buf.size()) {
            error_out = "Truncated entry payload for: " + name;
            return false;
        }

        // Guard against malformed zip bombs (64 MB per single shader/text entry max)
        if (uncomp_size > 64u * 1024u * 1024u) {
            error_out = "Zip entry exceeds 64 MB safety limit: " + name;
            return false;
        }

        std::string content;
        if (method == 0) {
            content.assign(reinterpret_cast<const char*>(&buf[data_off]), comp_size);
        } else if (method == 8) {
            if (comp_size == 0 && uncomp_size == 0) {
                content.clear();
            } else if (!inflate_deflate(&buf[data_off], comp_size, uncomp_size, content)) {
                error_out = "Failed inflating zip entry: " + name;
                return false;
            }
        } else {
            continue; // skip unsupported compression method cleanly
        }
        out_entries[name] = std::move(content);
    }

    return true;
}

} // namespace metalrtx_pack
