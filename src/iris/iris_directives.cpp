#include "metalrtx/iris_directives.hpp"
#include <algorithm>
#include <cctype>
#include <cstdlib>

namespace metalrtx_iris {

namespace {

bool is_ident_start(unsigned char c) {
    return std::isalpha(c) || c == '_';
}

bool is_ident_char(unsigned char c) {
    return std::isalnum(c) || c == '_';
}

size_t skip_ws(const std::string& s, size_t i) {
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    return i;
}

bool find_comment_directive(const std::string& src, const char* key, std::string& out_payload) {
    const size_t key_len = std::char_traits<char>::length(key);
    size_t pos = 0;
    bool found = false;
    while ((pos = src.find("/*", pos)) != std::string::npos) {
        size_t i = skip_ws(src, pos + 2);
        if (i + key_len <= src.size() && src.compare(i, key_len, key) == 0) {
            i = skip_ws(src, i + key_len);
            if (i < src.size() && src[i] == ':') {
                size_t start = skip_ws(src, i + 1);
                size_t end = src.find("*/", start);
                if (end != std::string::npos) {
                    out_payload = src.substr(start, end - start);
                    found = true;
                }
            }
        }
        pos += 2;
    }
    return found;
}

// Parses "const <type> <name> = <value>;" with zero std::regex overhead.
bool parse_const_stmt(const std::string& src,
                      size_t& cursor,
                      std::string& out_type,
                      std::string& out_name,
                      std::string& out_val) {
    while (cursor < src.size()) {
        size_t pos = src.find("const", cursor);
        if (pos == std::string::npos) {
            cursor = src.size();
            return false;
        }
        if (pos > 0 && is_ident_char(static_cast<unsigned char>(src[pos - 1]))) {
            cursor = pos + 5;
            continue;
        }
        size_t i = pos + 5;
        if (i >= src.size() || !std::isspace(static_cast<unsigned char>(src[i]))) {
            cursor = i;
            continue;
        }
        i = skip_ws(src, i);
        size_t t0 = i;
        while (i < src.size() && is_ident_char(static_cast<unsigned char>(src[i]))) ++i;
        std::string type = src.substr(t0, i - t0);
        if (type != "int" && type != "float" && type != "bool") {
            cursor = i;
            continue;
        }
        i = skip_ws(src, i);
        if (i >= src.size() || !is_ident_start(static_cast<unsigned char>(src[i]))) {
            cursor = i;
            continue;
        }
        size_t n0 = i;
        while (i < src.size() && is_ident_char(static_cast<unsigned char>(src[i]))) ++i;
        std::string name = src.substr(n0, i - n0);
        i = skip_ws(src, i);
        if (i >= src.size() || src[i] != '=') {
            cursor = i;
            continue;
        }
        i = skip_ws(src, i + 1);
        size_t v0 = i;
        while (i < src.size() && src[i] != ';' && !std::isspace(static_cast<unsigned char>(src[i]))) ++i;
        std::string val = src.substr(v0, i - v0);
        i = skip_ws(src, i);
        if (i >= src.size() || src[i] != ';' || val.empty()) {
            cursor = i;
            continue;
        }
        cursor = i + 1;
        out_type = std::move(type);
        out_name = std::move(name);
        out_val = std::move(val);
        return true;
    }
    return false;
}

} // namespace

PackDirectives::PackDirectives() {
    colortex_formats.fill(ColortexFormat::RGBA8);
    colortex_clear.fill(true);
    colortex_mipmap.fill(false);
}

ColortexFormat parse_colortex_format(const std::string& token, bool* recognized) {
    std::string up = token;
    std::transform(up.begin(), up.end(), up.begin(), [](unsigned char c) {
        return static_cast<char>(std::toupper(c));
    });
    if (recognized) *recognized = true;
    if (up == "RGBA16F" || up == "RGBA16") return ColortexFormat::RGBA16F;
    if (up == "RGBA32F") return ColortexFormat::RGBA32F;
    if (up == "R11G11B10F" || up == "R11F_G11F_B10F") return ColortexFormat::R11G11B10F;
    if (up == "RGB16F" || up == "RGB16") return ColortexFormat::RGB16F;
    if (up == "RG16F" || up == "RG16") return ColortexFormat::RG16F;
    if (up == "RG32F") return ColortexFormat::RG32F;
    if (up == "R16F" || up == "R16") return ColortexFormat::R16F;
    if (up == "R32F" || up == "R32I" || up == "R32UI") return ColortexFormat::R32F;
    if (up == "RGB8" || up == "R8" || up == "RG8") return ColortexFormat::RGB8;
    if (up == "RGBA8" || up == "RGBA" || up == "RGBA8_SNORM" || up == "RGB10_A2") return ColortexFormat::RGBA8;
    if (up == "RGBA16_SNORM") return ColortexFormat::RGBA16F;
    if (up == "RG32UI") return ColortexFormat::RG32F;
    if (up == "RGBA32UI") return ColortexFormat::RGBA32F;
    if (recognized) *recognized = false;
    return ColortexFormat::RGBA8;
}

StageDirectives parse_stage_directives(const std::string& source) {
    StageDirectives d;
    std::string payload;

    // /* RENDERTARGETS:0,1,2,4 */ takes precedence when present.
    if (find_comment_directive(source, "RENDERTARGETS", payload)) {
        d.has_draw_buffers = true;
        size_t i = 0;
        while (i < payload.size()) {
            while (i < payload.size() && (payload[i] == ',' || std::isspace(static_cast<unsigned char>(payload[i])))) ++i;
            size_t start = i;
            while (i < payload.size() && std::isdigit(static_cast<unsigned char>(payload[i]))) ++i;
            if (i > start) {
                int idx = std::atoi(payload.substr(start, i - start).c_str());
                if (idx >= 0 && idx < 16) d.draw_buffers.push_back(idx);
            } else if (i < payload.size()) {
                return StageDirectives{}; // invalid character in RENDERTARGETS list
            }
        }
        return d;
    }

    // /* DRAWBUFFERS:0123 */
    if (find_comment_directive(source, "DRAWBUFFERS", payload)) {
        d.has_draw_buffers = true;
        for (char c : payload) {
            if (c >= '0' && c <= '9') {
                d.draw_buffers.push_back(c - '0');
            } else if (c >= 'a' && c <= 'f') {
                d.draw_buffers.push_back(10 + (c - 'a'));
            } else if (c >= 'A' && c <= 'F') {
                d.draw_buffers.push_back(10 + (c - 'A'));
            } else if (!std::isspace(static_cast<unsigned char>(c))) {
                return StageDirectives{};
            }
        }
    }
    return d;
}

void parse_pack_const_directives(const std::string& source, PackDirectives& out) {
    size_t cursor = 0;
    std::string type, name, val;
    while (parse_const_stmt(source, cursor, type, name, val)) {
        if (type == "int") {
            if (name == "shadowMapResolution") {
                int r = std::atoi(val.c_str());
                if (r >= 64 && r <= 8192) out.shadow_map_resolution = r;
            } else if (name == "noiseTextureResolution") {
                int r = std::atoi(val.c_str());
                if (r >= 16 && r <= 2048) out.noise_texture_resolution = r;
            } else if (name.compare(0, 8, "colortex") == 0 && name.size() > 14 &&
                       name.compare(name.size() - 6, 6, "Format") == 0) {
                std::string num_str = name.substr(8, name.size() - 14);
                int idx = std::atoi(num_str.c_str());
                bool ok = false;
                ColortexFormat fmt = parse_colortex_format(val, &ok);
                if (ok && idx >= 0 && idx < 16) out.colortex_formats[static_cast<size_t>(idx)] = fmt;
            }
        } else if (type == "float") {
            char* end_ptr = nullptr;
            float v = std::strtof(val.c_str(), &end_ptr);
            if (end_ptr == val.c_str()) continue;
            if (name == "shadowDistance") out.shadow_distance = v;
            else if (name == "sunPathRotation") out.sun_path_rotation = v;
            else if (name == "eyeBrightnessHalflife") out.eye_brightness_halflife = v;
            else if (name == "centerDepthHalflife") out.center_depth_halflife = v;
            else if (name == "wetnessHalflife") out.wetness_halflife = v;
            else if (name == "drynessHalflife") out.dryness_halflife = v;
            else if (name == "ambientOcclusionLevel") out.ambient_occlusion_level = v;
        } else if (type == "bool") {
            if (val != "true" && val != "false") continue;
            bool b = (val == "true");
            if (name == "shadowHardwareFiltering") {
                out.shadow_hardware_filtering = b;
            } else if (name == "generateShadowMipmap") {
                out.generate_shadow_mipmap = b;
            } else if (name == "shadowtex0Mipmap") {
                out.shadowtex0_mipmap = b;
            } else if (name == "shadowtex1Mipmap") {
                out.shadowtex1_mipmap = b;
            } else if (name.compare(0, 8, "colortex") == 0) {
                size_t pos = 8;
                while (pos < name.size() && std::isdigit(static_cast<unsigned char>(name[pos]))) ++pos;
                int idx = std::atoi(name.substr(8, pos - 8).c_str());
                std::string suffix = name.substr(pos);
                if (idx >= 0 && idx < 16) {
                    if (suffix == "Clear") out.colortex_clear[static_cast<size_t>(idx)] = b;
                    else if (suffix == "MipmapEnabled") out.colortex_mipmap[static_cast<size_t>(idx)] = b;
                }
            }
        }
    }
}

} // namespace metalrtx_iris
