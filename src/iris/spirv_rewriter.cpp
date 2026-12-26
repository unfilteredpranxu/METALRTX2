#include "metalrtx/spirv_rewriter.hpp"
#include <algorithm>
#include <cctype>
#include <cstring>
#include <set>
#include <sstream>
#include <unordered_map>

namespace metalrtx_iris {

namespace {

constexpr uint32_t kSpirvHeaderId = 0x07230203u;
constexpr uint16_t kOpName = 5u;
constexpr uint16_t kOpTypePointer = 32u;
constexpr uint16_t kOpTypeImage = 25u;
constexpr uint16_t kOpTypeSampledImage = 27u;
constexpr uint16_t kOpTypeSampler = 26u;
constexpr uint16_t kOpVariable = 59u;
constexpr uint16_t kOpDecorate = 71u;

constexpr uint32_t kDecBlock = 2u;
constexpr uint32_t kDecBufferBlock = 3u;
constexpr uint32_t kDecBinding = 33u;
constexpr uint32_t kDecDescriptorSet = 34u;

constexpr uint32_t kStorageUniformConstant = 0u;
constexpr uint32_t kStorageUniform = 2u;
constexpr uint32_t kStorageStorageBuffer = 12u;

std::string decode_spirv_string(const uint32_t* words, size_t count) {
    if (!words || count == 0) return "";
    std::string out;
    out.reserve(count * 4);
    for (size_t i = 0; i < count; ++i) {
        uint32_t w = words[i];
        for (int b = 0; b < 4; ++b) {
            char ch = static_cast<char>((w >> (b * 8)) & 0xFFu);
            if (ch == '\0') return out;
            out.push_back(ch);
        }
    }
    return out;
}

bool is_ident_char(unsigned char c) {
    return std::isalnum(c) || c == '_';
}

size_t skip_ws(const std::string& s, size_t i) {
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    return i;
}

const char* kLinearFilterHelper =
    "vec4 ml_sample_linear(sampler2D ml_tex, vec2 ml_uv) {\n"
    "    vec2 ml_sz = vec2(textureSize(ml_tex, 0));\n"
    "    vec2 ml_px = ml_uv * ml_sz - 0.5;\n"
    "    vec2 ml_f = fract(ml_px);\n"
    "    ivec2 ml_i0 = ivec2(floor(ml_px));\n"
    "    ivec2 ml_hi = max(ivec2(ml_sz) - ivec2(1), ivec2(0));\n"
    "    ivec2 ml_p00 = clamp(ml_i0, ivec2(0), ml_hi);\n"
    "    ivec2 ml_p10 = clamp(ml_i0 + ivec2(1, 0), ivec2(0), ml_hi);\n"
    "    ivec2 ml_p01 = clamp(ml_i0 + ivec2(0, 1), ivec2(0), ml_hi);\n"
    "    ivec2 ml_p11 = clamp(ml_i0 + ivec2(1, 1), ivec2(0), ml_hi);\n"
    "    vec4 ml_c0 = mix(texelFetch(ml_tex, ml_p00, 0), texelFetch(ml_tex, ml_p10, 0), ml_f.x);\n"
    "    vec4 ml_c1 = mix(texelFetch(ml_tex, ml_p01, 0), texelFetch(ml_tex, ml_p11, 0), ml_f.x);\n"
    "    return mix(ml_c0, ml_c1, ml_f.y);\n"
    "}\n";

} // namespace

SpirvReflectionReport inspect_spirv_bindings(const uint32_t* words, size_t word_count) {
    SpirvReflectionReport report;
    if (!words || word_count < 5 || words[0] != kSpirvHeaderId) {
        return report;
    }

    report.valid = true;
    report.version = words[1];
    report.id_bound = words[3];

    struct ImageType {
        uint32_t dim = 0;
        uint32_t depth = 0;
        uint32_t arrayed = 0;
        uint32_t sampled = 0; // 1=sampled, 2=storage
    };
    struct PointerType {
        uint32_t storage_class = 0;
        uint32_t pointee = 0;
    };
    struct VarInfo {
        uint32_t id = 0;
        uint32_t type_id = 0;
        uint32_t storage_class = 0;
    };

    std::unordered_map<uint32_t, std::string> names;
    std::unordered_map<uint32_t, uint32_t> binding_dec;
    std::unordered_map<uint32_t, uint32_t> set_dec;
    std::set<uint32_t> buffer_block_structs;
    std::set<uint32_t> uniform_block_structs;
    std::unordered_map<uint32_t, ImageType> image_types;
    std::unordered_map<uint32_t, uint32_t> sampled_image_to_image;
    std::set<uint32_t> sampler_types;
    std::unordered_map<uint32_t, PointerType> ptr_types;
    std::vector<VarInfo> vars;

    size_t pos = 5;
    while (pos < word_count) {
        uint32_t header = words[pos];
        uint16_t op_words = static_cast<uint16_t>(header >> 16);
        uint16_t opcode = static_cast<uint16_t>(header & 0xFFFFu);
        if (op_words == 0 || pos + op_words > word_count) {
            report.valid = false;
            return report;
        }
        const uint32_t* ops = words + pos + 1;
        size_t n = static_cast<size_t>(op_words - 1);

        switch (opcode) {
            case kOpName:
                if (n >= 2) {
                    names[ops[0]] = decode_spirv_string(ops + 1, n - 1);
                }
                break;
            case kOpDecorate:
                if (n >= 2) {
                    uint32_t target = ops[0];
                    uint32_t dec = ops[1];
                    if (dec == kDecBinding && n >= 3) binding_dec[target] = ops[2];
                    else if (dec == kDecDescriptorSet && n >= 3) set_dec[target] = ops[2];
                    else if (dec == kDecBufferBlock) buffer_block_structs.insert(target);
                    else if (dec == kDecBlock) uniform_block_structs.insert(target);
                }
                break;
            case kOpTypeImage:
                if (n >= 7) {
                    image_types[ops[0]] = ImageType{ ops[2], ops[3], ops[4], ops[6] };
                }
                break;
            case kOpTypeSampledImage:
                if (n >= 2) {
                    sampled_image_to_image[ops[0]] = ops[1];
                }
                break;
            case kOpTypeSampler:
                if (n >= 1) {
                    sampler_types.insert(ops[0]);
                }
                break;
            case kOpTypePointer:
                if (n >= 3) {
                    ptr_types[ops[0]] = PointerType{ ops[1], ops[2] };
                }
                break;
            case kOpVariable:
                if (n >= 3) {
                    vars.push_back(VarInfo{ ops[1], ops[0], ops[2] });
                }
                break;
            default:
                break;
        }
        pos += op_words;
    }

    (void)uniform_block_structs;
    for (const auto& v : vars) {
        auto bit = binding_dec.find(v.id);
        if (bit == binding_dec.end()) continue;

        auto pit = ptr_types.find(v.type_id);
        if (pit == ptr_types.end()) continue;

        SpirvBindingInfo info;
        info.id = v.id;
        info.binding = bit->second;
        auto sit = set_dec.find(v.id);
        info.set = (sit != set_dec.end()) ? sit->second : 0u;
        auto nit = names.find(v.id);
        if (nit != names.end()) info.debug_name = nit->second;

        uint32_t pointee = pit->second.pointee;
        if (v.storage_class == kStorageStorageBuffer ||
            buffer_block_structs.count(pointee) != 0) {
            info.kind = SpirvResourceKind::StorageBuffer;
            report.ssbo_bindings.push_back(info.binding);
        } else if (v.storage_class == kStorageUniform) {
            info.kind = SpirvResourceKind::UniformBuffer;
            report.ubo_bindings.push_back(info.binding);
        } else if (v.storage_class == kStorageUniformConstant) {
            if (sampler_types.count(pointee) != 0) {
                info.kind = SpirvResourceKind::Sampler;
            } else {
                uint32_t img_type_id = pointee;
                auto siit = sampled_image_to_image.find(pointee);
                if (siit != sampled_image_to_image.end()) {
                    img_type_id = siit->second;
                }
                auto iit = image_types.find(img_type_id);
                if (iit != image_types.end()) {
                    info.image_dim = iit->second.dim;
                    info.is_depth = (iit->second.depth == 1u);
                    info.is_array = (iit->second.arrayed == 1u);
                    if (iit->second.sampled == 2u) {
                        info.kind = SpirvResourceKind::StorageImage;
                        report.storage_image_bindings.push_back(info.binding);
                    } else {
                        info.kind = SpirvResourceKind::SampledImage;
                        report.sampled_image_bindings.push_back(info.binding);
                    }
                } else {
                    info.kind = SpirvResourceKind::SampledImage;
                    report.sampled_image_bindings.push_back(info.binding);
                }
            }
        } else {
            continue;
        }
        report.bindings.push_back(std::move(info));
    }

    auto dedup_sort = [](std::vector<uint32_t>& vec) {
        std::sort(vec.begin(), vec.end());
        vec.erase(std::unique(vec.begin(), vec.end()), vec.end());
    };
    dedup_sort(report.ubo_bindings);
    dedup_sort(report.ssbo_bindings);
    dedup_sort(report.sampled_image_bindings);
    dedup_sort(report.storage_image_bindings);

    std::vector<std::string> warnings;
    report.has_read_write_hazard = detect_resource_hazards(report.bindings, warnings);
    return report;
}

SpirvReflectionReport inspect_spirv_bindings(const std::vector<uint32_t>& words) {
    return inspect_spirv_bindings(words.data(), words.size());
}

bool detect_resource_hazards(const std::vector<SpirvBindingInfo>& bindings,
                             std::vector<std::string>& out_warnings) {
    out_warnings.clear();
    std::set<uint64_t> sampled_slots;
    std::set<uint64_t> storage_slots;
    std::set<uint64_t> seen_any;
    bool hazard = false;

    for (const auto& b : bindings) {
        uint64_t key = (static_cast<uint64_t>(b.set) << 32) | static_cast<uint64_t>(b.binding);
        if (!seen_any.insert(key).second) {
            out_warnings.push_back("duplicate binding slot set=" + std::to_string(b.set) +
                                   " binding=" + std::to_string(b.binding));
            hazard = true;
        }
        if (b.kind == SpirvResourceKind::SampledImage) sampled_slots.insert(key);
        if (b.kind == SpirvResourceKind::StorageImage) storage_slots.insert(key);
    }

    for (uint64_t slot : storage_slots) {
        if (sampled_slots.count(slot) != 0) {
            uint32_t set = static_cast<uint32_t>(slot >> 32);
            uint32_t bind = static_cast<uint32_t>(slot & 0xFFFFFFFFu);
            out_warnings.push_back("image read/write hazard at set=" + std::to_string(set) +
                                   " binding=" + std::to_string(bind));
            hazard = true;
        }
    }
    return hazard;
}

std::string apply_linear_filter_rewrite(const std::string& glsl_source,
                                        const std::map<std::string, int>& sampler_filter_modes) {
    if (glsl_source.empty() || sampler_filter_modes.empty()) return glsl_source;

    // Only rewrite samplers flagged for forced software bilinear filtering (mode != 0).
    std::vector<std::string> targets;
    for (const auto& kv : sampler_filter_modes) {
        if (!kv.first.empty() && kv.second != 0) {
            targets.push_back(kv.first);
        }
    }
    if (targets.empty()) return glsl_source;

    std::string out = glsl_source;
    bool modified = false;

    auto rewrite_calls = [&](const std::string& call_name, const std::string& sampler_name) {
        size_t pos = 0;
        while ((pos = out.find(call_name, pos)) != std::string::npos) {
            bool left_ok = (pos == 0) || !is_ident_char(static_cast<unsigned char>(out[pos - 1]));
            size_t lp = skip_ws(out, pos + call_name.size());
            if (!left_ok || lp >= out.size() || out[lp] != '(') {
                pos += call_name.size();
                continue;
            }
            size_t arg0_start = skip_ws(out, lp + 1);
            if (out.compare(arg0_start, sampler_name.size(), sampler_name) != 0) {
                pos = lp + 1;
                continue;
            }
            size_t after_name = skip_ws(out, arg0_start + sampler_name.size());
            if (after_name >= out.size() || out[after_name] != ',') {
                pos = lp + 1;
                continue;
            }
            // Locate matching ')' tracking nested parentheses.
            int depth = 1;
            size_t cur = after_name + 1;
            while (cur < out.size() && depth > 0) {
                if (out[cur] == '(') ++depth;
                else if (out[cur] == ')') --depth;
                ++cur;
            }
            if (depth != 0) {
                pos = lp + 1;
                continue;
            }
            std::string args = out.substr(arg0_start, (cur - 1) - arg0_start);
            // Replace only 2-argument texture(sampler, uv) calls cleanly.
            int nested = 0;
            int commas = 0;
            for (char c : args) {
                if (c == '(') ++nested;
                else if (c == ')') --nested;
                else if (c == ',' && nested == 0) ++commas;
            }
            if (commas == 1) {
                std::string rep = "ml_sample_linear(" + args + ")";
                out.replace(pos, cur - pos, rep);
                pos += rep.size();
                modified = true;
            } else {
                pos = cur;
            }
        }
    };

    for (const auto& sname : targets) {
        rewrite_calls("texture", sname);
    }

    if (!modified) return glsl_source;
    if (out.find("ml_sample_linear(") != std::string::npos &&
        out.find("vec4 ml_sample_linear(") == std::string::npos) {
        // Inject helper right after #version / precision preamble lines.
        size_t insert_at = 0;
        size_t line_start = 0;
        while (line_start < out.size()) {
            size_t nl = out.find('\n', line_start);
            size_t line_end = (nl == std::string::npos) ? out.size() : (nl + 1);
            size_t ws = skip_ws(out, line_start);
            if (out.compare(ws, 8, "#version") == 0 ||
                out.compare(ws, 9, "precision") == 0 ||
                out.compare(ws, 10, "#extension") == 0) {
                insert_at = line_end;
                line_start = line_end;
            } else {
                break;
            }
        }
        out.insert(insert_at, kLinearFilterHelper);
    }
    return out;
}

std::vector<uint32_t> collect_storage_buffer_indices(const SpirvReflectionReport& report) {
    return report.ssbo_bindings;
}

} // namespace metalrtx_iris
