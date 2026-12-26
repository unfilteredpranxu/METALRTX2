#include "metalrtx/iris_directives.hpp"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <regex>

namespace metalrtx_iris {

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
    if (up == "R11G11B10F") return ColortexFormat::R11G11B10F;
    if (up == "RGB16F" || up == "RGB16") return ColortexFormat::RGB16F;
    if (up == "RG16F" || up == "RG16") return ColortexFormat::RG16F;
    if (up == "RG32F") return ColortexFormat::RG32F;
    if (up == "R16F" || up == "R16") return ColortexFormat::R16F;
    if (up == "R32F") return ColortexFormat::R32F;
    if (up == "RGB8") return ColortexFormat::RGB8;
    if (up == "RGBA8" || up == "RGBA") return ColortexFormat::RGBA8;
    if (recognized) *recognized = false;
    return ColortexFormat::RGBA8;
}

StageDirectives parse_stage_directives(const std::string& source) {
    StageDirectives d;

    // /* RENDERTARGETS:0,1,2,4 */ takes precedence when present.
    std::regex rt_re(R"(/\*\s*RENDERTARGETS\s*:\s*([0-9,\s]+)\*/)");
    std::smatch m;
    if (std::regex_search(source, m, rt_re)) {
        d.has_draw_buffers = true;
        std::string list = m[1].str();
        size_t i = 0;
        while (i < list.size()) {
            while (i < list.size() && (list[i] == ',' || std::isspace(static_cast<unsigned char>(list[i])))) ++i;
            size_t start = i;
            while (i < list.size() && std::isdigit(static_cast<unsigned char>(list[i]))) ++i;
            if (i > start) {
                int idx = std::atoi(list.substr(start, i - start).c_str());
                if (idx >= 0 && idx < 16) d.draw_buffers.push_back(idx);
            }
        }
        return d;
    }

    // /* DRAWBUFFERS:0123 */
    std::regex db_re(R"(/\*\s*DRAWBUFFERS\s*:\s*([0-9A-Fa-f]+)\s*\*/)");
    if (std::regex_search(source, m, db_re)) {
        d.has_draw_buffers = true;
        std::string digits = m[1].str();
        for (char c : digits) {
            if (c >= '0' && c <= '9') {
                int idx = c - '0';
                d.draw_buffers.push_back(idx);
            } else if (c >= 'a' && c <= 'f') {
                d.draw_buffers.push_back(10 + (c - 'a'));
            } else if (c >= 'A' && c <= 'F') {
                d.draw_buffers.push_back(10 + (c - 'A'));
            }
        }
    }
    return d;
}

void parse_pack_const_directives(const std::string& source, PackDirectives& out) {
    std::smatch m;

    // const int NAME = VALUE;
    std::regex int_re(R"(\bconst\s+int\s+([A-Za-z_][A-Za-z0-9_]*)\s*=\s*([A-Za-z0-9_+-]+)\s*;)");
    for (auto it = std::sregex_iterator(source.begin(), source.end(), int_re);
         it != std::sregex_iterator(); ++it) {
        std::string name = (*it)[1].str();
        std::string val = (*it)[2].str();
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
    }

    // const float NAME = VALUE;
    std::regex flt_re(R"(\bconst\s+float\s+([A-Za-z_][A-Za-z0-9_]*)\s*=\s*([+-]?[0-9]*\.?[0-9]+)\s*;)");
    for (auto it = std::sregex_iterator(source.begin(), source.end(), flt_re);
         it != std::sregex_iterator(); ++it) {
        std::string name = (*it)[1].str();
        float v = std::strtof((*it)[2].str().c_str(), nullptr);
        if (name == "shadowDistance") out.shadow_distance = v;
        else if (name == "sunPathRotation") out.sun_path_rotation = v;
        else if (name == "eyeBrightnessHalflife") out.eye_brightness_halflife = v;
        else if (name == "centerDepthHalflife") out.center_depth_halflife = v;
    }

    // const bool NAME = true|false;
    std::regex bool_re(R"(\bconst\s+bool\s+([A-Za-z_][A-Za-z0-9_]*)\s*=\s*(true|false)\s*;)");
    for (auto it = std::sregex_iterator(source.begin(), source.end(), bool_re);
         it != std::sregex_iterator(); ++it) {
        std::string name = (*it)[1].str();
        bool b = ((*it)[2].str() == "true");
        if (name == "shadowHardwareFiltering") {
            out.shadow_hardware_filtering = b;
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

} // namespace metalrtx_iris
