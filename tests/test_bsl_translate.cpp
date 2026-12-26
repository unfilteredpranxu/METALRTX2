#include "metalrtx/glsl_preprocessor.hpp"
#include "metalrtx/iris_pipeline.hpp"
#include "metalrtx/iris_translate.hpp"
#include <cstdio>
#include <map>
#include <string>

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

    int total = 0;
    int passed = 0;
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
                // Keep first 3 lines of error concise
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
                std::printf("  [OK]   %-28s -> %6zuB MSL (%zu samplers, %zu plain)\n",
                            (st.name + ".fsh").c_str(), ts.metal_msl_source.size(),
                            ts.sampler_bindings.size(), ts.plain_uniform_fields.size());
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
            // BSL's shadowcomp.csh is gated on MULTICOLORED_BLOCKLIGHT in shaders.properties;
            // verify it translates cleanly when enabled too.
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

    std::printf("\nSUMMARY: %d/%d BSL stages translated to MSL\n", passed, total);
    return (total > 0 && passed == total) ? 0 : 1;
}
