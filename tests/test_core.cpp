#include "metalrtx/atlas_classifier.hpp"
#include "metalrtx/cache_key.hpp"
#include "metalrtx/debug_save.hpp"
#include "metalrtx/glsl_preprocessor.hpp"
#include "metalrtx/iris_gles.hpp"
#include "metalrtx/iris_pipeline.hpp"
#include "metalrtx/iris_translate.hpp"
#include "metalrtx/pack_math.hpp"
#include "metalrtx/rain_fix.hpp"
#include "metalrtx/shader_options.hpp"
#include "metalrtx/zip_reader.hpp"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>

namespace {

bool approx(float a, float b, float eps = 1e-4f) {
    return std::fabs(a - b) <= eps;
}

void test_mat4_identity_and_inverse() {
    float id[16];
    metalrtx_windows::mat4_identity(id);

    float m[16] = {
        2.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 3.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 4.0f, 0.0f,
        5.0f, 6.0f, 7.0f, 1.0f
    };
    float inv[16];
    assert(metalrtx_windows::mat4_invert(m, inv));

    float prod[16];
    metalrtx_windows::mat4_multiply(m, inv, prod);
    for (int i = 0; i < 16; ++i) {
        assert(approx(prod[i], id[i]));
    }

    metalrtx_windows::mat4_multiply(m, id, m);
    assert(approx(m[12], 5.0f) && approx(m[13], 6.0f) && approx(m[14], 7.0f));

    float zero[16] = {};
    assert(!metalrtx_windows::mat4_invert(zero, inv));
}

void test_sanitize_float() {
    assert(approx(metalrtx_windows::sanitize_setting_float(10.0f, 5.0f, 2.0f), 5.0f));
    assert(approx(metalrtx_windows::sanitize_setting_float(3.0f, 5.0f, 2.0f), 3.0f));
    assert(approx(metalrtx_windows::sanitize_setting_float(std::numeric_limits<float>::quiet_NaN(), 5.0f, 2.0f), 2.0f));
    assert(approx(metalrtx_windows::sanitize_setting_float(std::numeric_limits<float>::infinity(), 5.0f, 2.0f), 2.0f));
}

void test_shader_options() {
    metalrtx_iris::ShaderOptionStore store;
    store.parse(
        "# Shader pack config\n"
        "! Another comment\n"
        "shadowMapResolution = 2048\n"
        "BLOOM_ENABLED: true\n"
        "exposure=1.25\n"
        "profile.LOW = shadowMapResolution=1024\n"
    );
    assert(store.get("shadowMapResolution") == "2048");
    assert(store.get_bool("BLOOM_ENABLED", false) == true);
    assert(approx(store.get_float("exposure", 0.0f), 1.25f));
    assert(store.keys_with_prefix("profile.").size() == 1);

    std::string out = store.serialize();
    metalrtx_iris::ShaderOptionStore roundtrip;
    roundtrip.parse(out);
    assert(roundtrip.get("shadowMapResolution") == "2048");
    assert(roundtrip.get_bool("BLOOM_ENABLED", false) == true);
}

void test_cache_key() {
    metalrtx_iris::CacheKeyBuilder a, b, c;
    a.update_string("terrain.vsh");
    a.update_u32(2048);
    b.update_string("terrain.vsh");
    b.update_u32(2048);
    c.update_string("terrain.vsh");
    c.update_u32(1024);

    assert(a.hex().size() == 16);
    assert(a.digest() == b.digest());
    assert(a.digest() != c.digest());
}

void test_glsl_preprocessor() {
    metalrtx_iris::GlslPreprocessor pp;
    pp.define("SHADOW_QUALITY", "2");
    pp.set_include_resolver([](const std::string& path, std::string& out) {
        if (path == "common.glsl") {
            out = "#define SCALE(x) ((x) * 2.0)\n";
            return true;
        }
        return false;
    });

    std::string src =
        "#version 120\n"
        "// comment stripped\n"
        "#include \"common.glsl\"\n"
        "/* block\ncomment */\n"
        "#if defined(SHADOW_QUALITY) && SHADOW_QUALITY >= 2\n"
        "float v = SCALE(1.5);\n"
        "#else\n"
        "float v = 0.0;\n"
        "#endif\n";
    std::string out, err;
    assert(pp.process(src, "test.fsh", out, err));
    assert(out.find("float v = ((1.5) * 2.0);") != std::string::npos);
    assert(out.find("comment stripped") == std::string::npos);
    assert(out.find("0.0") == std::string::npos);
}

void test_pipeline_translator_gles_debug() {
    namespace fs = std::filesystem;
    fs::path tmp = fs::temp_directory_path() / "metalrtx_test_pack";
    fs::remove_all(tmp);
    fs::create_directories(tmp / "shaders");

    {
        std::ofstream(tmp / "shaders/shaders.properties")
            << "shadowEntities=false\n"
            << "shadowDistance=128\n"
            << "program.composite1.enabled=false\n";
        std::ofstream(tmp / "shaders/gbuffers_terrain.vsh")
            << "#version 120\n"
            << "attribute vec3 pos;\n"
            << "varying vec2 uv;\n"
            << "void main() { uv = pos.xy; gl_Position = vec4(pos, 1.0); }\n";
        std::ofstream(tmp / "shaders/gbuffers_terrain.fsh")
            << "#version 120\n"
            << "uniform sampler2D gtexture;\n"
            << "uniform float exposure;\n"
            << "varying vec2 uv;\n"
            << "void main() { gl_FragColor = texture2D(gtexture, uv) * exposure; }\n";
        std::ofstream(tmp / "shaders/composite1.fsh")
            << "#version 120\nvoid main() { gl_FragColor = vec4(1.0); }\n";
        std::ofstream(tmp / "shaders/final.fsh")
            << "#version 120\nvoid main() { gl_FragColor = vec4(1.0); }\n";
    }

    metalrtx_iris::IrisFiles files;
    std::string err;
    assert(metalrtx_iris::load_iris_pack_directory(tmp.string(), files, err));

    auto plan = metalrtx_iris::plan_pipeline(files);
    assert(plan.shadow_entities == false);
    assert(plan.find_stage("gbuffers_terrain") != nullptr);
    assert(plan.find_stage("composite1") != nullptr);
    assert(plan.find_stage("composite1")->enabled == false);
    assert(plan.find_stage("final") != nullptr);

    // Translator normalization & binding extraction
    metalrtx_iris::GlslPreprocessor pp;
    metalrtx_iris::TranslatedShader frag;
    assert(metalrtx_iris::translate_iris_shader(
        plan.find_stage("gbuffers_terrain")->fragment_source,
        metalrtx_iris::ShaderStage::Fragment,
        "gbuffers_terrain.fsh", pp, frag, err));
    assert(frag.glsl_es_source.find("#version 320 es") != std::string::npos);
    assert(frag.glsl_es_source.find("ml_frag_color") != std::string::npos);
    assert(frag.glsl_es_source.find("texture(gtexture, uv)") != std::string::npos);
    assert(frag.samplers.size() == 1 && frag.samplers[0] == "gtexture");
    assert(frag.uniforms.size() == 1 && frag.uniforms[0] == "exposure");

    // GLES scheduler & uniforms
    metalrtx_iris::IrisGles gles;
    gles.uniforms().set_properties(files.shaders_properties);
    assert(approx(gles.uniforms().value("shadowDistance"), 128.0f));
    gles.configure(plan);
    auto schedule = gles.build_frame_schedule();
    assert(schedule.size() == 2); // gbuffers_terrain + final (composite1 disabled)
    assert(schedule[0].stage_name == "gbuffers_terrain");
    assert(schedule[1].stage_name == "final");
    gles.flip_color_target(0);
    assert(gles.is_color_target_flipped(0) == true);

    // DebugSaver atomic dump
    metalrtx_renderer::DebugSaver saver((tmp / "dumps").string());
    assert(saver.save_plan_summary(plan, err));
    assert(fs::exists(tmp / "dumps/pipeline_plan.txt"));

    fs::remove_all(tmp);
}

void test_zip_pack_loader() {
    namespace fs = std::filesystem;
    fs::path zpath = fs::temp_directory_path() / "metalrtx_test_pack.zip";
    // Build a minimal valid stored (method=0) zip archive directly in memory
    auto write_u16 = [](std::string& b, uint16_t v) {
        b.push_back(static_cast<char>(v & 0xff));
        b.push_back(static_cast<char>((v >> 8) & 0xff));
    };
    auto write_u32 = [](std::string& b, uint32_t v) {
        b.push_back(static_cast<char>(v & 0xff));
        b.push_back(static_cast<char>((v >> 8) & 0xff));
        b.push_back(static_cast<char>((v >> 16) & 0xff));
        b.push_back(static_cast<char>((v >> 24) & 0xff));
    };
    auto add_file = [&](std::string& body, std::string& cd, const std::string& name, const std::string& data) {
        uint32_t off = static_cast<uint32_t>(body.size());
        uint32_t sz = static_cast<uint32_t>(data.size());
        write_u32(body, 0x04034b50u);
        write_u16(body, 20); write_u16(body, 0); write_u16(body, 0);
        write_u16(body, 0); write_u16(body, 0); write_u32(body, 0);
        write_u32(body, sz); write_u32(body, sz);
        write_u16(body, static_cast<uint16_t>(name.size())); write_u16(body, 0);
        body += name; body += data;

        write_u32(cd, 0x02014b50u);
        write_u16(cd, 20); write_u16(cd, 20); write_u16(cd, 0); write_u16(cd, 0);
        write_u16(cd, 0); write_u16(cd, 0); write_u32(cd, 0);
        write_u32(cd, sz); write_u32(cd, sz);
        write_u16(cd, static_cast<uint16_t>(name.size())); write_u16(cd, 0); write_u16(cd, 0);
        write_u16(cd, 0); write_u16(cd, 0); write_u32(cd, 0); write_u32(cd, off);
        cd += name;
    };

    std::string body, cd;
    add_file(body, cd, "pack/shaders/shaders.properties", "shadowDistance=64\n");
    add_file(body, cd, "pack/shaders/final.fsh", "#version 120\nvoid main(){gl_FragColor=vec4(1.0);}\n");
    uint32_t cd_off = static_cast<uint32_t>(body.size());
    std::string zip = body + cd;
    write_u32(zip, 0x06054b50u);
    write_u16(zip, 0); write_u16(zip, 0);
    write_u16(zip, 2); write_u16(zip, 2);
    write_u32(zip, static_cast<uint32_t>(cd.size())); write_u32(zip, cd_off);
    write_u16(zip, 0);

    {
        std::ofstream ofs(zpath, std::ios::binary | std::ios::trunc);
        ofs.write(zip.data(), static_cast<std::streamsize>(zip.size()));
    }

    metalrtx_iris::IrisFiles files;
    std::string err;
    assert(metalrtx_iris::load_iris_pack_zip(zpath.string(), files, err));
    auto plan = metalrtx_iris::plan_pipeline(files);
    assert(files.shaders_properties.get("shadowDistance") == "64");
    assert(plan.find_stage("final") != nullptr);
    fs::remove(zpath);
}

void test_directives_uniforms_and_legacy_glsl() {
    // 1. DRAWBUFFERS, RENDERTARGETS, and const directives
    std::string fsrc =
        "#version 120\n"
        "const int shadowMapResolution = 4096;\n"
        "const float shadowDistance = 192.0;\n"
        "const int colortex0Format = RGBA16F;\n"
        "const int colortex1Format = R11G11B10F;\n"
        "const bool colortex0MipmapEnabled = true;\n"
        "const bool colortex2Clear = false;\n"
        "/* DRAWBUFFERS:013 */\n"
        "void main() { gl_FragData[0] = vec4(1.0); gl_FragData[1] = vec4(0.5); }\n";

    auto sd = metalrtx_iris::parse_stage_directives(fsrc);
    assert(sd.has_draw_buffers);
    assert(sd.draw_buffers.size() == 3 && sd.draw_buffers[0] == 0 && sd.draw_buffers[1] == 1 && sd.draw_buffers[2] == 3);

    auto rt = metalrtx_iris::parse_stage_directives("/* RENDERTARGETS:0,2,4 */");
    assert(rt.has_draw_buffers && rt.draw_buffers.size() == 3 && rt.draw_buffers[2] == 4);

    metalrtx_iris::PackDirectives pd;
    metalrtx_iris::parse_pack_const_directives(fsrc, pd);
    assert(pd.shadow_map_resolution == 4096);
    assert(approx(pd.shadow_distance, 192.0f));
    assert(pd.colortex_formats[0] == metalrtx_iris::ColortexFormat::RGBA16F);
    assert(pd.colortex_formats[1] == metalrtx_iris::ColortexFormat::R11G11B10F);
    assert(pd.colortex_mipmap[0] == true);
    assert(pd.colortex_clear[2] == false);

    // 2. Fragment gl_FragData[N] rewriting
    std::string f_es = metalrtx_iris::normalize_glsl_to_320es(fsrc, metalrtx_iris::ShaderStage::Fragment);
    assert(f_es.find("layout(location = 0) out vec4 ml_frag_data_0;") != std::string::npos);
    assert(f_es.find("ml_frag_data_1 = vec4(0.5);") != std::string::npos);

    // 3. Vertex legacy built-ins & Iris attributes (mc_Entity, at_tangent, at_midBlock)
    std::string vsrc =
        "#version 120\n"
        "attribute vec4 mc_Entity;\n"
        "attribute vec4 at_tangent;\n"
        "attribute vec3 at_midBlock;\n"
        "uniform mat4 gbufferModelView;\n"
        "void main() {\n"
        "    vec4 p = gl_ModelViewProjectionMatrix * gl_Vertex;\n"
        "    gl_Position = ftransform() + vec4(mc_Entity.x, at_tangent.x, at_midBlock.x, 0.0) + gl_Color + vec4(gl_Normal, 0.0) + gl_MultiTexCoord0;\n"
        "}\n";
    std::string v_es = metalrtx_iris::normalize_glsl_to_320es(vsrc, metalrtx_iris::ShaderStage::Vertex);
    assert(v_es.find("uniform MLIrisUniforms") != std::string::npos);
    assert(v_es.find("layout(location = 5) in vec4 mc_Entity;") != std::string::npos);
    assert(v_es.find("layout(location = 6) in vec4 at_tangent;") != std::string::npos);
    assert(v_es.find("layout(location = 7) in vec4 at_midBlock;") != std::string::npos);
    assert(v_es.find("ml_MVP * ml_vertex") != std::string::npos);

    // 4. Live IrisFrameUniforms update (inverses, sunPosition, aspect, history)
    metalrtx_iris::IrisUniforms u;
    u.set_directives(pd);
    metalrtx_iris::FrameInputs fi{};
    metalrtx_windows::mat4_identity(fi.model_view);
    metalrtx_windows::mat4_identity(fi.projection);
    metalrtx_windows::mat4_identity(fi.shadow_model_view);
    metalrtx_windows::mat4_identity(fi.shadow_projection);
    fi.model_view[12] = 10.0f;
    fi.view_width = 1920.0f;
    fi.view_height = 1080.0f;
    fi.world_time = 6000;
    fi.rain_strength = 0.8f;
    u.update_frame(fi);
    const auto& g = u.gpu_uniforms();
    assert(approx(g.gbufferModelViewInverse[12], -10.0f));
    assert(approx(g.aspectRatio, 1920.0f / 1080.0f));
    assert(g.frameCounter == 1);
    assert(approx(g.wetness, 0.8f * (1.0f / 60.0f) * 0.25f));
    assert(approx(g.shadowDistance, 192.0f));

    // Verify negative-coordinate rain cell/camera split uses floor(), not (int) truncation
    fi.camera_pos[0] = -0.2f;
    fi.camera_pos[1] = -12.75f;
    fi.camera_pos[2] = -5.7f;
    u.update_frame(fi);
    assert(approx(u.gpu_uniforms().rainCell[0], -1.0f));
    assert(approx(u.gpu_uniforms().rainCell[1], -13.0f));
    assert(approx(u.gpu_uniforms().rainCell[2], -6.0f));
    assert(approx(u.gpu_uniforms().rainCamera[0], 0.8f));
    assert(approx(u.gpu_uniforms().rainCamera[1], 0.25f));
    assert(approx(u.gpu_uniforms().rainCamera[2], 0.3f));
}

void test_rain_fix_and_atlas_classifier() {
    // Corner of 21x21 grid (dx=10.5, dz=10.5 -> dist ~14.85) MUST NOT produce negative alpha!
    float corner_alpha = metalrtx_iris::compute_rain_corner_alpha(10.5f, 10.5f, 10.0f, 1.0f);
    assert(corner_alpha >= 0.5f && corner_alpha <= 1.0f);
    float center_alpha = metalrtx_iris::compute_rain_corner_alpha(0.0f, 0.0f, 10.0f, 1.0f);
    assert(approx(center_alpha, 1.0f));

    // Full [-64, +320] world height decode
    assert(approx(metalrtx_iris::decode_rain_surface_y(0.0f), 320.0f));
    assert(approx(metalrtx_iris::decode_rain_surface_y(1.0f), -64.0f));

    std::string snippet = metalrtx_iris::build_fixed_rain_vertex_snippet();
    assert(snippet.find("clamp(length(centre)") != std::string::npos);
    assert(snippet.find("fract(") != std::string::npos);

    // Water vs Nether portal heuristic
    assert(metalrtx_iris::is_water_tint(0.2f, 0.4f, 0.8f, false) == true);
    assert(metalrtx_iris::is_water_tint(0.6f, 0.1f, 0.8f, true) == false); // portal marked non-water

    // 4x4 RGBA8 synthetic water tile
    uint8_t water[4 * 4 * 4];
    for (int i = 0; i < 16; ++i) {
        water[i * 4 + 0] = 40;
        water[i * 4 + 1] = 110;
        water[i * 4 + 2] = 210;
        water[i * 4 + 3] = 160;
    }
    auto wi = metalrtx_iris::classify_atlas_tile(water, 4, 4);
    assert((wi.flags & metalrtx_iris::AtlasFlagTranslucent) != 0);
    assert((wi.flags & metalrtx_iris::AtlasFlagWaterLike) != 0);

    // 4x4 RGBA8 synthetic snow tile
    uint8_t snow[4 * 4 * 4];
    for (int i = 0; i < 16; ++i) {
        snow[i * 4 + 0] = 245;
        snow[i * 4 + 1] = 248;
        snow[i * 4 + 2] = 250;
        snow[i * 4 + 3] = 255;
    }
    auto si = metalrtx_iris::classify_atlas_tile(snow, 4, 4);
    assert((si.flags & metalrtx_iris::AtlasFlagSnowy) != 0);
}

} // namespace

int main() {
    test_mat4_identity_and_inverse();
    test_sanitize_float();
    test_shader_options();
    test_cache_key();
    test_glsl_preprocessor();
    test_pipeline_translator_gles_debug();
    test_zip_pack_loader();
    test_directives_uniforms_and_legacy_glsl();
    test_rain_fix_and_atlas_classifier();
    std::printf("All MetalRTX Milestone 2 tests PASSED.\n");
    return 0;
}
