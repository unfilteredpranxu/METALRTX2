#include "metalrtx/glsl_preprocessor.hpp"
#include "metalrtx/iris_gles.hpp"
#include "metalrtx/iris_pipeline.hpp"
#include "metalrtx/iris_translate.hpp"
#include "metalrtx/metal_translator.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>

static const char* semantic_name(metalrtx_iris::SamplerSemantic s) {
    switch (s) {
        case metalrtx_iris::SamplerSemantic::Colortex:    return "colortex";
        case metalrtx_iris::SamplerSemantic::Depthtex:    return "depthtex";
        case metalrtx_iris::SamplerSemantic::Shadowtex:   return "shadowtex";
        case metalrtx_iris::SamplerSemantic::Shadowcolor: return "shadowcolor";
        case metalrtx_iris::SamplerSemantic::Noisetex:    return "noisetex";
        case metalrtx_iris::SamplerSemantic::Lightmap:    return "lightmap";
        case metalrtx_iris::SamplerSemantic::Normals:     return "normals";
        case metalrtx_iris::SamplerSemantic::Specular:    return "specular";
        default:                                          return "unknown";
    }
}

static std::string extract_main0_signature(const std::string& msl) {
    size_t start = msl.find(" main0(");
    if (start == std::string::npos) return "<no main0>";
    size_t line_start = msl.rfind('\n', start);
    if (line_start == std::string::npos) line_start = 0;
    else ++line_start;
    size_t end = msl.find(")\n{", start);
    if (end == std::string::npos) end = std::min(msl.size(), start + 400);
    else end += 1;
    return msl.substr(line_start, end - line_start);
}

static std::vector<uint32_t> extract_msl_attr_list(const std::string& sig, const char* needle) {
    std::vector<uint32_t> out;
    size_t nlen = std::char_traits<char>::length(needle);
    size_t pos = 0;
    while ((pos = sig.find(needle, pos)) != std::string::npos) {
        size_t d0 = pos + nlen;
        size_t d1 = sig.find(")]]", d0);
        if (d1 == std::string::npos) break;
        out.push_back(static_cast<uint32_t>(std::strtoul(sig.substr(d0, d1 - d0).c_str(), nullptr, 10)));
        pos = d1 + 3;
    }
    return out;
}

static bool has_magenta_literal(const std::string& msl) {
    return msl.find("float3(1.0, 0.0, 1.0)") != std::string::npos ||
           msl.find("float4(1.0, 0.0, 1.0") != std::string::npos ||
           msl.find("vec3(1.0, 0.0, 1.0)") != std::string::npos ||
           msl.find("vec4(1.0, 0.0, 1.0") != std::string::npos;
}

int main(int argc, char** argv) {
    const char* zip_path = (argc > 1) ? argv[1] : "/home/ocean/MetalRTX/shaders/raw/BSL_v10.1.10.zip";
    metalrtx_iris::IrisFiles files;
    std::string err;
    if (!metalrtx_iris::load_iris_pack_zip(zip_path, files, err)) {
        std::fprintf(stderr, "FAILED loading zip %s: %s\n", zip_path, err.c_str());
        return 2;
    }

    auto plan = metalrtx_iris::plan_pipeline(files, 0);
    std::printf("Loaded %s: %zu files, %zu planned stages\n",
                zip_path, files.files.size(), plan.stages.size());
    std::printf("Directives: shadowRes=%d noiseRes=%d colortex0Fmt=%d colortex0Mip=%d\n",
                plan.directives.shadow_map_resolution,
                plan.directives.noise_texture_resolution,
                static_cast<int>(plan.directives.colortex_formats[0]),
                plan.directives.colortex_mipmap[0] ? 1 : 0);
    for (const auto& st : plan.stages) {
        if (st.phase == metalrtx_iris::StagePhase::Deferred ||
            st.phase == metalrtx_iris::StagePhase::Composite ||
            st.phase == metalrtx_iris::StagePhase::Final) {
            std::printf("  [DB] %-12s -> [", st.name.c_str());
            for (size_t i = 0; i < st.draw_buffers.size(); ++i) {
                if (i > 0) std::printf(",");
                std::printf("%d", st.draw_buffers[i]);
            }
            std::printf("]\n");
        }
    }

    // Verify IrisUniforms defaults are safe and non-singular even with live_camera=0 (identity mv/proj)
    {
        metalrtx_iris::IrisUniforms u;
        metalrtx_iris::FrameInputs fin{};
        fin.model_view[0] = fin.model_view[5] = fin.model_view[10] = fin.model_view[15] = 1.0f;
        // Intentionally pass zeroed projection to verify non-singular perspective fallback.
        fin.view_width = 0.0f;
        fin.view_height = 0.0f;
        u.update_frame(fin);
        const auto& g = u.gpu_uniforms();
        bool ok_u = (g.viewWidth > 1.0f && g.viewHeight > 1.0f &&
                     std::isfinite(g.aspectRatio) && g.aspectRatio > 0.0f &&
                     g.nearPlane > 0.0f && g.farPlane > g.nearPlane &&
                     std::fabs(g.gbufferProjection[0]) > 0.001f &&
                     std::fabs(g.gbufferProjectionInverse[0]) > 0.001f &&
                     std::fabs(g.gbufferModelViewInverse[0]) > 0.001f &&
                     std::fabs(g.upPosition[1]) > 0.5f &&
                     (g.sunPosition[0]*g.sunPosition[0] + g.sunPosition[1]*g.sunPosition[1] + g.sunPosition[2]*g.sunPosition[2]) > 1.0f);
        if (!ok_u) {
            std::fprintf(stderr, "FAILED IrisUniforms safe fallback check!\n");
            return 3;
        }
        std::printf("IrisUniforms fallback check OK: view=%.0fx%.0f aspect=%.3f near=%.3f far=%.1f proj[0]=%.3f\n",
                    g.viewWidth, g.viewHeight, g.aspectRatio, g.nearPlane, g.farPlane, g.gbufferProjection[0]);
    }

    int total = 0;
    int passed = 0;
    int bind_mismatches = 0;
    int magenta_hits = 0;
    for (const auto& st : plan.stages) {
        std::map<std::string, uint32_t> locMap;
        if (!st.vertex_source.empty()) {
            ++total;
            metalrtx_iris::GlslPreprocessor pp;
            metalrtx_iris::configure_iris_preprocessor(pp, files);
            metalrtx_iris::TranslatedShader ts;
            std::string serr;
            if (metalrtx_iris::translate_iris_shader(
                    st.vertex_source, metalrtx_iris::ShaderStage::Vertex,
                    st.name + ".vsh", pp, ts, serr) &&
                ts.used_spirv_cross && !ts.metal_msl_source.empty()) {
                ++passed;
                for (const auto& v : ts.varyings) locMap[v.name] = v.location;
                std::printf("  [OK]   %-28s -> %6zuB MSL (%zu varyings, %zu samplers)\n",
                            (st.name + ".vsh").c_str(), ts.metal_msl_source.size(),
                            ts.varyings.size(), ts.sampler_bindings.size());
            } else {
                std::string short_err = serr;
                size_t nl = 0; int lines = 0;
                while ((nl = short_err.find('\n', nl)) != std::string::npos && ++lines < 4) ++nl;
                if (nl != std::string::npos) short_err = short_err.substr(0, nl);
                std::printf("  [FAIL] %-28s :: %s\n", (st.name + ".vsh").c_str(), short_err.c_str());
            }
        }
        if (!st.fragment_source.empty()) {
            ++total;
            metalrtx_iris::GlslPreprocessor pp;
            metalrtx_iris::configure_iris_preprocessor(pp, files);
            metalrtx_iris::TranslatedShader ts;
            std::string serr;
            const auto* locPtr = locMap.empty() ? nullptr : &locMap;
            if (metalrtx_iris::translate_iris_shader(
                    st.fragment_source, metalrtx_iris::ShaderStage::Fragment,
                    st.name + ".fsh", pp, ts, serr, locPtr) &&
                ts.used_spirv_cross && !ts.metal_msl_source.empty()) {
                ++passed;
                std::string sig = extract_main0_signature(ts.metal_msl_source);
                std::vector<uint32_t> msl_tex_vec = extract_msl_attr_list(sig, "[[texture(");
                std::vector<uint32_t> msl_smp_vec = extract_msl_attr_list(sig, "[[sampler(");
                std::set<uint32_t> msl_tex(msl_tex_vec.begin(), msl_tex_vec.end());
                std::set<uint32_t> msl_smp(msl_smp_vec.begin(), msl_smp_vec.end());
                std::set<uint32_t> bound_tex;
                for (const auto& sb : ts.sampler_bindings) bound_tex.insert(sb.binding);
                if (msl_tex_vec.size() != msl_tex.size() || msl_smp_vec.size() != msl_smp.size() ||
                    msl_tex != bound_tex || ts.sampler_bindings.size() != msl_tex_vec.size()) {
                    ++bind_mismatches;
                    std::printf("  [BIND_MISMATCH] %s.fsh tex_decl=%zu tex_uniq=%zu smp_decl=%zu smp_uniq=%zu bound=%zu\n",
                                st.name.c_str(), msl_tex_vec.size(), msl_tex.size(),
                                msl_smp_vec.size(), msl_smp.size(), ts.sampler_bindings.size());
                }
                if ((st.phase == metalrtx_iris::StagePhase::Deferred ||
                     st.phase == metalrtx_iris::StagePhase::Composite ||
                     st.phase == metalrtx_iris::StagePhase::Final) &&
                    has_magenta_literal(ts.metal_msl_source)) {
                    ++magenta_hits;
                    std::printf("  [MAGENTA] %s.fsh contains literal (1.0, 0.0, 1.0)!\n", st.name.c_str());
                }
                std::printf("  [OK]   %-28s -> %6zuB MSL (%zu samplers, %zu plain)\n",
                            (st.name + ".fsh").c_str(), ts.metal_msl_source.size(),
                            ts.sampler_bindings.size(), ts.plain_uniform_fields.size());

                if (st.name == "final" || st.name == "composite5") {
                    int iris_slot = metalrtx_iris::find_msl_uniform_buffer_slot(ts.metal_msl_source, "MLIrisUniforms");
                    int plain_slot = metalrtx_iris::find_msl_uniform_buffer_slot(ts.metal_msl_source, "MLPlainUniforms");
                    std::printf("\n--- %s.fsh MSL SIGNATURE (iris_ubo=%d plain_ubo=%d) ---\n%s\n",
                                st.name.c_str(), iris_slot, plain_slot, sig.c_str());
                    std::printf("--- %s.fsh sampler_bindings (1-to-1 check) ---\n", st.name.c_str());
                    for (const auto& sb : ts.sampler_bindings) {
                        std::printf("    name=%-14s tex_slot=%u smp_slot=%d sem=%s[%d] shadow=%d\n",
                                    sb.name.c_str(), sb.binding,
                                    (sb.sampler_slot == 0xFFFFFFFFu) ? -1 : static_cast<int>(sb.sampler_slot),
                                    semantic_name(sb.semantic), sb.index,
                                    sb.is_shadow_sampler ? 1 : 0);
                    }
                    std::printf("\n");
                }
            } else {
                std::string short_err = serr;
                size_t nl = 0; int lines = 0;
                while ((nl = short_err.find('\n', nl)) != std::string::npos && ++lines < 4) ++nl;
                if (nl != std::string::npos) short_err = short_err.substr(0, nl);
                std::printf("  [FAIL] %-28s :: %s\n", (st.name + ".fsh").c_str(), short_err.c_str());
            }
        }
        if (!st.compute_source.empty()) {
            ++total;
            metalrtx_iris::GlslPreprocessor pp;
            metalrtx_iris::configure_iris_preprocessor(pp, files);
            if (st.name == "shadowcomp") {
                pp.define("MULTICOLORED_BLOCKLIGHT", "1");
            }
            metalrtx_iris::TranslatedShader ts;
            std::string serr;
            if (metalrtx_iris::translate_iris_shader(
                    st.compute_source, metalrtx_iris::ShaderStage::Compute,
                    st.name + ".csh", pp, ts, serr) &&
                ts.used_spirv_cross && !ts.metal_msl_source.empty()) {
                ++passed;
                std::printf("  [OK]   %-28s -> %6zuB MSL\n",
                            (st.name + ".csh").c_str(), ts.metal_msl_source.size());
            } else {
                std::string short_err = serr;
                size_t nl = 0; int lines = 0;
                while ((nl = short_err.find('\n', nl)) != std::string::npos && ++lines < 4) ++nl;
                if (nl != std::string::npos) short_err = short_err.substr(0, nl);
                std::printf("  [FAIL] %-28s :: %s\n", (st.name + ".csh").c_str(), short_err.c_str());
            }
        }
    }

    std::printf("\nSUMMARY: %d/%d BSL stages translated to MSL | bind_mismatches=%d | magenta_hits=%d\n",
                passed, total, bind_mismatches, magenta_hits);
    return (total > 0 && passed == total && bind_mismatches == 0 && magenta_hits == 0) ? 0 : 1;
}
