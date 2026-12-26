#include "metalrtx/metal_translator.hpp"
#include "metalrtx/debug_save.hpp"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

namespace metalrtx_iris {

namespace {

constexpr uint32_t kCacheSignature = 0x5854524Du; // "MRTX"
constexpr uint32_t kCacheVersion = 1u;
constexpr uint32_t kMaxCachedStages = 16u;
constexpr uint32_t kMaxStringBytes = 4u * 1024u * 1024u; // 4 MiB safety cap

uint32_t fnv1a_32(const uint8_t* data, size_t len) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < len; ++i) {
        h ^= static_cast<uint32_t>(data[i]);
        h *= 16777619u;
    }
    return h;
}

bool is_ident_char(unsigned char c) {
    return std::isalnum(c) || c == '_';
}

size_t skip_ws(const std::string& s, size_t i) {
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    return i;
}

uint32_t align_up(uint32_t val, uint32_t align) {
    if (align == 0) return val;
    uint32_t rem = val % align;
    return rem == 0 ? val : (val + (align - rem));
}

bool std140_layout(const std::string& type, uint32_t array_len, uint32_t& out_align, uint32_t& out_size) {
    uint32_t base_align = 0;
    uint32_t base_size = 0;
    if (type == "float" || type == "int" || type == "uint" || type == "bool") {
        base_align = 4; base_size = 4;
    } else if (type == "vec2" || type == "ivec2" || type == "uvec2" || type == "bvec2") {
        base_align = 8; base_size = 8;
    } else if (type == "vec3" || type == "ivec3" || type == "uvec3" || type == "bvec3") {
        base_align = 16; base_size = 12;
    } else if (type == "vec4" || type == "ivec4" || type == "uvec4" || type == "bvec4") {
        base_align = 16; base_size = 16;
    } else if (type == "mat2") {
        base_align = 16; base_size = 32;
    } else if (type == "mat3") {
        base_align = 16; base_size = 48;
    } else if (type == "mat4") {
        base_align = 16; base_size = 64;
    } else {
        return false;
    }
    if (array_len > 1) {
        base_align = 16;
        uint32_t elem_stride = align_up(base_size, 16);
        out_align = base_align;
        out_size = elem_stride * array_len;
        return true;
    }
    out_align = base_align;
    out_size = base_size;
    return true;
}

bool parse_loose_uniform_line(const std::string& line,
                              std::string& out_type,
                              std::string& out_name,
                              uint32_t& out_array_len) {
    size_t i = skip_ws(line, 0);
    // Ignore layout(...) / block declarations / comments.
    if (i >= line.size() || line[i] == '#') return false;
    if (line.compare(i, 2, "//") == 0) return false;
    if (line.compare(i, 6, "layout") == 0) return false;

    auto take_word = [&]() -> std::string {
        i = skip_ws(line, i);
        size_t s = i;
        while (i < line.size() && is_ident_char(static_cast<unsigned char>(line[i]))) ++i;
        return line.substr(s, i - s);
    };

    if (take_word() != "uniform") return false;
    std::string type = take_word();
    if (type == "highp" || type == "mediump" || type == "lowp") {
        type = take_word();
    }
    uint32_t align = 0, sz = 0;
    if (!std140_layout(type, 1, align, sz)) return false;

    std::string name = take_word();
    if (name.empty()) return false;

    uint32_t arr_len = 1;
    i = skip_ws(line, i);
    if (i < line.size() && line[i] == '[') {
        i = skip_ws(line, i + 1);
        size_t d0 = i;
        while (i < line.size() && std::isdigit(static_cast<unsigned char>(line[i]))) ++i;
        if (i == d0) return false;
        long parsed = std::strtol(line.substr(d0, i - d0).c_str(), nullptr, 10);
        if (parsed <= 0 || parsed > 4096) return false;
        arr_len = static_cast<uint32_t>(parsed);
        i = skip_ws(line, i);
        if (i >= line.size() || line[i] != ']') return false;
        i = skip_ws(line, i + 1);
    }
    // Skip optional "= default" initializer since Vulkan GLSL 320 es forbids loose uniform defaults.
    if (i < line.size() && line[i] == '=') {
        while (i < line.size() && line[i] != ';') ++i;
    }
    if (i >= line.size() || line[i] != ';') return false;

    out_type = std::move(type);
    out_name = std::move(name);
    out_array_len = arr_len;
    return true;
}

std::string replace_ident_exact(const std::string& src, const std::string& from, const std::string& to) {
    if (from.empty()) return src;
    size_t pos = src.find(from);
    if (pos == std::string::npos) return src;
    std::string out;
    out.reserve(src.size() + 16);
    size_t prev = 0;
    while (pos != std::string::npos) {
        bool left_ok = (pos == 0) || !is_ident_char(static_cast<unsigned char>(src[pos - 1]));
        size_t after = pos + from.size();
        bool right_ok = (after == src.size()) || !is_ident_char(static_cast<unsigned char>(src[after]));
        // Avoid double-prefixing member accesses like foo.u_bar
        if (pos > 0 && src[pos - 1] == '.') left_ok = false;
        if (left_ok && right_ok) {
            out.append(src, prev, pos - prev);
            out.append(to);
            prev = after;
            pos = src.find(from, after);
        } else {
            out.append(src, prev, pos + 1 - prev);
            prev = pos + 1;
            pos = src.find(from, prev);
        }
    }
    out.append(src, prev, src.size() - prev);
    return out;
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
    uint32_t n = static_cast<uint32_t>(std::min<size_t>(s.size(), kMaxStringBytes));
    write_u32(buf, n);
    buf.insert(buf.end(), s.begin(), s.begin() + n);
}

bool read_str(const uint8_t* data, size_t size, size_t& pos, std::string& out) {
    uint32_t n = 0;
    if (!read_u32(data, size, pos, n)) return false;
    if (n > kMaxStringBytes || pos + n > size) return false;
    out.assign(reinterpret_cast<const char*>(data + pos), n);
    pos += n;
    return true;
}

} // namespace

PackedUniformBlock pack_loose_uniforms_to_std140(const std::string& glsl_source, uint32_t binding_index) {
    PackedUniformBlock res;
    res.binding_index = binding_index;

    std::istringstream iss(glsl_source);
    std::string line;
    std::vector<std::string> kept_lines;
    uint32_t running_offset = 0;
    int insert_after_idx = -1;

    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::string type, name;
        uint32_t arr_len = 1;
        if (parse_loose_uniform_line(line, type, name, arr_len)) {
            uint32_t align = 0, sz = 0;
            if (std140_layout(type, arr_len, align, sz)) {
                running_offset = align_up(running_offset, align);
                PlainUniformField f;
                f.type = type;
                f.name = name;
                f.offset = running_offset;
                f.size = sz;
                f.array_len = arr_len;
                running_offset += sz;
                res.fields.push_back(std::move(f));
                res.modified = true;
                continue;
            }
        }
        size_t ws = skip_ws(line, 0);
        if (insert_after_idx < 0 &&
            (line.compare(ws, 8, "#version") == 0 || line.compare(ws, 9, "precision") == 0)) {
            insert_after_idx = static_cast<int>(kept_lines.size());
        } else if (line.compare(ws, 9, "precision") == 0) {
            insert_after_idx = static_cast<int>(kept_lines.size());
        }
        kept_lines.push_back(std::move(line));
    }

    if (!res.modified) {
        res.rewritten_glsl = glsl_source;
        return res;
    }

    res.total_size = align_up(running_offset, 16);

    std::ostringstream ubo;
    ubo << "layout(std140, binding = " << binding_index << ") uniform MLPlainUniforms {\n";
    for (const auto& f : res.fields) {
        const bool is_bool = (f.type == "bool" || f.type == "bvec2" || f.type == "bvec3" || f.type == "bvec4");
        ubo << "    " << (is_bool ? "" : "highp ") << f.type << " " << f.name;
        if (f.array_len > 1) ubo << "[" << f.array_len << "]";
        ubo << ";\n";
    }
    ubo << "};";

    std::ostringstream out;
    for (size_t i = 0; i < kept_lines.size(); ++i) {
        out << kept_lines[i] << '\n';
        if (static_cast<int>(i) == insert_after_idx) {
            out << ubo.str() << '\n';
        }
    }
    if (insert_after_idx < 0) {
        std::string tail = out.str();
        return PackedUniformBlock{ ubo.str() + "\n" + tail, std::move(res.fields), res.total_size, binding_index, true };
    }
    res.rewritten_glsl = out.str();
    return res;
}

void fill_plain_uniform_buffer(const std::vector<PlainUniformField>& fields,
                               uint32_t total_size,
                               const std::map<std::string, float>& values,
                               std::vector<uint8_t>& out_bytes) {
    uint32_t alloc = align_up(std::max<uint32_t>(total_size, 16u), 16u);
    out_bytes.assign(alloc, 0u);

    auto get_val = [&values](const std::string& name, float fallback = 0.0f) -> float {
        auto it = values.find(name);
        return (it != values.end()) ? it->second : fallback;
    };

    for (const auto& f : fields) {
        if (f.offset + f.size > out_bytes.size()) continue;
        uint8_t* dst = out_bytes.data() + f.offset;
        if (f.type == "float") {
            float v = get_val(f.name, 0.0f);
            std::memcpy(dst, &v, 4);
        } else if (f.type == "int" || f.type == "bool") {
            int32_t iv = static_cast<int32_t>(get_val(f.name, 0.0f));
            std::memcpy(dst, &iv, 4);
        } else if (f.type == "uint") {
            float fv = get_val(f.name, 0.0f);
            uint32_t uv = (fv > 0.0f) ? static_cast<uint32_t>(fv) : 0u;
            std::memcpy(dst, &uv, 4);
        } else if (f.type == "vec2") {
            float v[2] = { get_val(f.name + "X", get_val(f.name, 0.0f)), get_val(f.name + "Y", 0.0f) };
            std::memcpy(dst, v, 8);
        } else if (f.type == "ivec2") {
            int32_t v[2] = {
                static_cast<int32_t>(get_val(f.name + "X", get_val(f.name, 0.0f))),
                static_cast<int32_t>(get_val(f.name + "Y", 0.0f))
            };
            std::memcpy(dst, v, 8);
        } else if (f.type == "mat4") {
            float id[16]{};
            id[0] = 1.0f; id[5] = 1.0f; id[10] = 1.0f; id[15] = 1.0f;
            if (f.size >= 64) std::memcpy(dst, id, 64);
        } else if (f.type == "mat3") {
            // std140 mat3 has 3 columns padded to 16 bytes each
            float col0[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
            float col1[4] = { 0.0f, 1.0f, 0.0f, 0.0f };
            float col2[4] = { 0.0f, 0.0f, 1.0f, 0.0f };
            if (f.size >= 48) {
                std::memcpy(dst + 0, col0, 16);
                std::memcpy(dst + 16, col1, 16);
                std::memcpy(dst + 32, col2, 16);
            }
        }
    }
}

int find_msl_uniform_buffer_slot(const std::string& msl_source, const std::string& block_name) {
    if (msl_source.empty() || block_name.empty()) return -1;
    // Match SPIRV-Cross parameter declarations like: "constant MLIrisUniforms& _12 [[buffer(0)]]"
    size_t pos = 0;
    while ((pos = msl_source.find(block_name, pos)) != std::string::npos) {
        size_t after = pos + block_name.size();
        if (after < msl_source.size() && msl_source[after] == '&') {
            size_t bpos = msl_source.find("[[buffer(", after);
            size_t comma = msl_source.find(',', after);
            size_t close_p = msl_source.find(')', after);
            if (bpos != std::string::npos &&
                (comma == std::string::npos || bpos < comma) &&
                (close_p == std::string::npos || bpos < close_p)) {
                size_t d0 = bpos + 9;
                size_t d1 = msl_source.find(")]]", d0);
                if (d1 != std::string::npos && d1 > d0) {
                    return static_cast<int>(std::strtol(msl_source.substr(d0, d1 - d0).c_str(), nullptr, 10));
                }
            }
        }
        pos = after;
    }
    return -1;
}

std::string metal_share_samplers(const std::string& msl_source,
                                 uint32_t max_samplers,
                                 uint32_t* out_original_count,
                                 uint32_t* out_shared_count) {
    if (max_samplers == 0) max_samplers = 16;

    // Collect distinct sampler parameter declarations: "sampler <name> [[sampler(N)]]"
    struct SamplerDecl {
        std::string name;
        uint32_t slot = 0;
        size_t start = 0;
        size_t end = 0;
    };
    std::vector<SamplerDecl> decls;
    const std::string needle = "[[sampler(";
    size_t pos = 0;
    while ((pos = msl_source.find(needle, pos)) != std::string::npos) {
        size_t d0 = pos + needle.size();
        size_t d1 = msl_source.find(")]]", d0);
        if (d1 == std::string::npos) break;
        uint32_t slot = static_cast<uint32_t>(std::strtoul(msl_source.substr(d0, d1 - d0).c_str(), nullptr, 10));

        // Walk backward to locate sampler name and optional leading "sampler "
        size_t name_end = pos;
        while (name_end > 0 && std::isspace(static_cast<unsigned char>(msl_source[name_end - 1]))) --name_end;
        size_t name_start = name_end;
        while (name_start > 0 && is_ident_char(static_cast<unsigned char>(msl_source[name_start - 1]))) --name_start;
        std::string name = msl_source.substr(name_start, name_end - name_start);

        if (!name.empty()) {
            size_t decl_start = name_start;
            while (decl_start > 0 && std::isspace(static_cast<unsigned char>(msl_source[decl_start - 1]))) --decl_start;
            if (decl_start >= 7 && msl_source.compare(decl_start - 7, 7, "sampler") == 0) {
                decls.push_back(SamplerDecl{ std::move(name), slot, decl_start - 7, d1 + 3 });
            }
        }
        pos = d1 + 3;
    }

    if (out_original_count) *out_original_count = static_cast<uint32_t>(decls.size());
    if (decls.size() <= max_samplers) {
        if (out_shared_count) *out_shared_count = static_cast<uint32_t>(decls.size());
        return msl_source;
    }

    // Share extra samplers (>= max_samplers) back into slot 0..max_samplers-1 (round-robin).
    // Remove excess parameter declarations safely and rewrite references to the kept alias.
    std::string result = msl_source;
    std::vector<std::pair<std::string, std::string>> rewrites;
    // Erase back-to-front so earlier indices stay valid.
    for (size_t idx = decls.size(); idx > max_samplers; --idx) {
        const auto& d = decls[idx - 1];
        const auto& target = decls[(idx - 1) % max_samplers];
        rewrites.emplace_back(d.name, target.name);

        size_t rm_start = d.start;
        size_t rm_end = d.end;
        // Trim preceding comma + whitespace cleanly when removing a parameter.
        size_t back = rm_start;
        while (back > 0 && std::isspace(static_cast<unsigned char>(result[back - 1]))) --back;
        if (back > 0 && result[back - 1] == ',') {
            rm_start = back - 1;
        } else {
            size_t fwd = skip_ws(result, rm_end);
            if (fwd < result.size() && result[fwd] == ',') rm_end = fwd + 1;
        }
        if (rm_end <= result.size() && rm_start < rm_end) {
            result.erase(rm_start, rm_end - rm_start);
        }
    }

    for (const auto& rw : rewrites) {
        result = replace_ident_exact(result, rw.first, rw.second);
    }
    if (out_shared_count) *out_shared_count = max_samplers;
    return result;
}

std::vector<uint8_t> serialize_metal_program(const CachedMetalProgram& prog) {
    std::vector<uint8_t> buf;
    buf.reserve(256);
    write_u32(buf, kCacheSignature);
    write_u32(buf, kCacheVersion);
    write_u32(buf, 0u); // checksum placeholder at offset 8
    write_str(buf, prog.key);

    uint32_t stage_count = static_cast<uint32_t>(std::min<size_t>(prog.stages.size(), kMaxCachedStages));
    write_u32(buf, stage_count);
    for (uint32_t i = 0; i < stage_count; ++i) {
        const auto& st = prog.stages[i];
        write_str(buf, st.entry_point);
        write_str(buf, st.msl_source);
        uint32_t remap_n = static_cast<uint32_t>(std::min<size_t>(st.sampler_remap.size(), 128u));
        write_u32(buf, remap_n);
        for (uint32_t r = 0; r < remap_n; ++r) {
            write_u32(buf, st.sampler_remap[r]);
        }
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

bool deserialize_metal_program(const uint8_t* data, size_t size, CachedMetalProgram& out_prog) {
    out_prog = CachedMetalProgram{};
    if (!data || size < 16) return false;

    size_t pos = 0;
    uint32_t sig = 0, version = 0, stored_crc = 0;
    if (!read_u32(data, size, pos, sig) || sig != kCacheSignature) return false;
    if (!read_u32(data, size, pos, version) || version != kCacheVersion) return false;
    if (!read_u32(data, size, pos, stored_crc)) return false;

    uint32_t calc_crc = fnv1a_32(data + 12, size - 12);
    if (calc_crc != stored_crc) return false;

    if (!read_str(data, size, pos, out_prog.key)) return false;
    uint32_t stage_count = 0;
    if (!read_u32(data, size, pos, stage_count) || stage_count > kMaxCachedStages) return false;

    out_prog.stages.reserve(stage_count);
    for (uint32_t i = 0; i < stage_count; ++i) {
        CachedMetalStage st;
        if (!read_str(data, size, pos, st.entry_point)) return false;
        if (!read_str(data, size, pos, st.msl_source)) return false;
        uint32_t remap_n = 0;
        if (!read_u32(data, size, pos, remap_n) || remap_n > 128u) return false;
        st.sampler_remap.reserve(remap_n);
        for (uint32_t r = 0; r < remap_n; ++r) {
            uint32_t v = 0;
            if (!read_u32(data, size, pos, v)) return false;
            st.sampler_remap.push_back(v);
        }
        out_prog.stages.push_back(std::move(st));
    }
    return pos == size;
}

bool metal_save_program(const std::string& cache_dir, const CachedMetalProgram& prog, std::string& err_out) {
    if (cache_dir.empty() || prog.key.empty()) {
        err_out = "invalid cache path or key";
        return false;
    }
    std::vector<uint8_t> bytes = serialize_metal_program(prog);
    std::string payload(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    metalrtx_renderer::DebugSaver saver(cache_dir);
    return saver.save_text(prog.key + ".mprog", payload, err_out);
}

bool metal_restore_program(const std::string& cache_dir, const std::string& key, CachedMetalProgram& out_prog) {
    if (cache_dir.empty() || key.empty()) return false;
    std::string path = cache_dir + "/" + key + ".mprog";
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs.is_open()) return false;
    std::streamsize sz = ifs.tellg();
    if (sz <= 0 || sz > static_cast<std::streamsize>(16u * 1024u * 1024u)) return false;
    ifs.seekg(0, std::ios::beg);
    std::vector<uint8_t> buf(static_cast<size_t>(sz));
    if (!ifs.read(reinterpret_cast<char*>(buf.data()), sz)) return false;
    return deserialize_metal_program(buf.data(), buf.size(), out_prog) && out_prog.key == key;
}

} // namespace metalrtx_iris
