#include "metalrtx/atlas_classifier.hpp"
#include "metalrtx/bedrock_frame.hpp"
#include "metalrtx/cache_key.hpp"
#include "metalrtx/debug_save.hpp"
#include "metalrtx/draw_capture.hpp"
#include "metalrtx/glsl_preprocessor.hpp"
#include "metalrtx/glsl_rewriter.hpp"
#include "metalrtx/iris_atlas_match.hpp"
#include "metalrtx/iris_block_entity.hpp"
#include "metalrtx/iris_cache.hpp"
#include "metalrtx/iris_expr.hpp"
#include "metalrtx/iris_gles.hpp"
#include "metalrtx/iris_pipeline.hpp"
#include "metalrtx/iris_program_exec.hpp"
#include "metalrtx/iris_translate.hpp"
#include "metalrtx/metal_translator.hpp"
#include "metalrtx/pack_math.hpp"
#include "metalrtx/pack_options_ui.hpp"
#include "metalrtx/pbr_atlas.hpp"
#include "metalrtx/rain_fix.hpp"
#include "metalrtx/shader_options.hpp"
#include "metalrtx/shadow_and_world.hpp"
#include "metalrtx/spirv_rewriter.hpp"
#include "metalrtx/world_draw_runtime.hpp"
#include "metalrtx/world_replay.hpp"
#include "metalrtx/zip_reader.hpp"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>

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

void test_bedrock_frame_and_zero_regex() {
    metalrtx_iris::BedrockFrameTracker tracker;
    metalrtx_iris::BedrockCameraObservation obs{};
    metalrtx_windows::mat4_identity(obs.model_view);
    metalrtx_windows::mat4_identity(obs.projection);
    obs.projection[10] = -1.0f;
    obs.projection[14] = -0.05f;
    obs.inv_translation_hint[0] = -15.5f;
    obs.inv_translation_hint[1] = -64.0f;
    obs.inv_translation_hint[2] = -2.0f;
    obs.fog_far_blocks = 192.0f;
    obs.fog_start_norm = 0.7f;
    obs.fog_end_norm = 1.0f;
    obs.fog_rgb[0] = 0.7f; obs.fog_rgb[1] = 0.8f; obs.fog_rgb[2] = 1.0f;

    metalrtx_iris::FrameInputs fi{};
    const auto& st0 = tracker.update(obs, fi);
    assert(st0.dimension == metalrtx_iris::BedrockDimension::Overworld);
    assert(!st0.underwater);
    assert(approx(st0.wrapped_chunk_pos[0], 15.5f));

    // Step across chunk boundary 15.5 -> 0.5 (+1.0 block wrap!)
    obs.inv_translation_hint[0] = -0.5f;
    const auto& st1 = tracker.update(obs, fi);
    assert(approx(st1.unwrapped_camera_pos[0], 16.5f));

    // Underwater fog heuristic (blue tint, tight near/far)
    obs.fog_start_norm = 0.005f;
    obs.fog_end_norm = 0.12f;
    obs.fog_rgb[0] = 0.1f; obs.fog_rgb[1] = 0.35f; obs.fog_rgb[2] = 0.75f;
    const auto& st_uw = tracker.update(obs, fi);
    assert(st_uw.underwater);

    // Nether fog heuristic (start ~10, end ~96) debounced over 7 frames
    obs.fog_far_blocks = 100.0f;
    obs.fog_start_norm = 0.10f; // 10 blocks
    obs.fog_end_norm = 0.96f;   // 96 blocks
    obs.fog_rgb[0] = 0.35f; obs.fog_rgb[1] = 0.08f; obs.fog_rgb[2] = 0.05f;
    for (int i = 0; i < 6; ++i) {
        assert(tracker.update(obs, fi).dimension == metalrtx_iris::BedrockDimension::Overworld);
    }
    assert(tracker.update(obs, fi).dimension == metalrtx_iris::BedrockDimension::Nether);

    // End sky immediately transitions & holds for 30 frames
    obs.end_sky_drawn = true;
    assert(tracker.update(obs, fi).dimension == metalrtx_iris::BedrockDimension::End);
    obs.end_sky_drawn = false;
    for (int i = 0; i < 29; ++i) {
        assert(tracker.update(obs, fi).dimension == metalrtx_iris::BedrockDimension::End);
    }
    assert(tracker.update(obs, fi).dimension != metalrtx_iris::BedrockDimension::End);

    // Exact Bedrock RenderDragon uniform/sampler table
    assert((metalrtx_iris::classify_bedrock_symbol("s_WeatherTexture") & metalrtx_iris::BedrockFlagWeather) != 0);
    assert((metalrtx_iris::classify_bedrock_symbol("Bones") & metalrtx_iris::BedrockFlagSkinned) != 0);
    assert((metalrtx_iris::classify_bedrock_symbol("BannerColors") & metalrtx_iris::BedrockFlagBanner) != 0);
    assert((metalrtx_iris::classify_bedrock_symbol("CloudColor") & metalrtx_iris::BedrockFlagCloud) != 0);
    assert(metalrtx_iris::is_bedrock_primary_sampler("s_MatTexture"));
    assert(!metalrtx_iris::is_bedrock_primary_sampler("Bones"));

    // Zero-regex normalizer identifier boundary check (must NOT corrupt gl_ColorFactor!)
    std::string vs = "#version 120\nattribute vec4 mc_Entity;\nvarying vec2 uv;\n"
                     "void main() { vec4 gl_ColorFactor = vec4(1.0); gl_Position = ftransform(); uv = gl_MultiTexCoord0.xy; }\n";
    std::string out_vs = metalrtx_iris::normalize_glsl_to_320es(vs, metalrtx_iris::ShaderStage::Vertex);
    assert(out_vs.find("#version 320 es") != std::string::npos);
    assert(out_vs.find("gl_ColorFactor") != std::string::npos);
    assert(out_vs.find("(ml_MVP * ml_vertex)") != std::string::npos);
    assert(out_vs.find("layout(location = 5) in vec4 mc_Entity;") != std::string::npos);
    assert(out_vs.find("attribute vec4 mc_Entity;") == std::string::npos);
    assert(out_vs.find("out vec2 uv;") != std::string::npos);

    // Zero-regex fragment directives & uniform scanner
    std::string fs = "#version 120\n/* RENDERTARGETS:0,2,4 */\nconst int shadowMapResolution = 1024;\n"
                     "const bool colortex2MipmapEnabled = true;\nuniform sampler2D colortex0;\n"
                     "uniform float u_exposure;\nvoid main() { gl_FragData[0] = texture2D(colortex0, vec2(0.5)); }\n";
    auto sd = metalrtx_iris::parse_stage_directives(fs);
    assert(sd.has_draw_buffers && sd.draw_buffers.size() == 3 && sd.draw_buffers[1] == 2);
    metalrtx_iris::PackDirectives pd;
    metalrtx_iris::parse_pack_const_directives(fs, pd);
    assert(pd.shadow_map_resolution == 1024);
    assert(pd.colortex_mipmap[2] == true);
    metalrtx_iris::GlslPreprocessor pp;
    metalrtx_iris::TranslatedShader ts;
    std::string err;
    assert(metalrtx_iris::translate_iris_shader(fs, metalrtx_iris::ShaderStage::Fragment, "test.fsh", pp, ts, err));
    assert(ts.samplers.size() == 1 && ts.samplers[0] == "colortex0");
    assert(ts.uniforms.size() == 1 && ts.uniforms[0] == "u_exposure");
    assert(ts.glsl_es_source.find("ml_frag_data_0") != std::string::npos);
    assert(ts.glsl_es_source.find("texture(colortex0") != std::string::npos);
}

void test_milestone4_translator_capture_options() {
    // 1. std140 uniform packer
    std::string raw_glsl =
        "#version 320 es\n"
        "precision highp float;\n"
        "uniform float u_time;\n"
        "uniform vec2 u_res;\n"
        "uniform vec3 u_sun;\n"
        "uniform mat4 u_mvp;\n"
        "uniform sampler2D tex0;\n"
        "void main() {}\n";
    auto packed = metalrtx_iris::pack_loose_uniforms_to_std140(raw_glsl, 1);
    assert(packed.modified);
    assert(packed.fields.size() == 4);
    assert(packed.fields[0].offset == 0 && packed.fields[0].size == 4);   // float
    assert(packed.fields[1].offset == 8 && packed.fields[1].size == 8);   // vec2 aligned to 8
    assert(packed.fields[2].offset == 16 && packed.fields[2].size == 12); // vec3 aligned to 16
    assert(packed.fields[3].offset == 32 && packed.fields[3].size == 64); // mat4 aligned to 16
    assert(packed.total_size == 96);
    assert(packed.rewritten_glsl.find("MLPlainUniforms") != std::string::npos);
    assert(packed.rewritten_glsl.find("uniform sampler2D tex0;") != std::string::npos);

    // 2. iOS 16-sampler limit sharing
    std::ostringstream msl;
    msl << "fragment float4 main0(";
    for (int i = 0; i < 20; ++i) {
        if (i > 0) msl << ", ";
        msl << "sampler s" << i << " [[sampler(" << i << ")]]";
    }
    msl << ") { return float4(s16.get_width() + s19.get_width()); }";
    uint32_t orig_n = 0, shared_n = 0;
    std::string shared_msl = metalrtx_iris::metal_share_samplers(msl.str(), 16, &orig_n, &shared_n);
    assert(orig_n == 20 && shared_n == 16);
    assert(shared_msl.find("[[sampler(16)]]") == std::string::npos);
    assert(shared_msl.find("[[sampler(19)]]") == std::string::npos);
    assert(shared_msl.find("s0.get_width()") != std::string::npos);
    assert(shared_msl.find("s3.get_width()") != std::string::npos);

    // 3. Binary program cache round-trip + corruption rejection
    metalrtx_iris::CachedMetalProgram prog;
    prog.key = "deadbeef01234567";
    prog.stages.push_back({ "main0", "fragment float4 main0() { return float4(1); }", { 0, 1, 2 } });
    auto blob = metalrtx_iris::serialize_metal_program(prog);
    metalrtx_iris::CachedMetalProgram out_prog;
    assert(metalrtx_iris::deserialize_metal_program(blob.data(), blob.size(), out_prog));
    assert(out_prog.key == prog.key && out_prog.stages.size() == 1 && out_prog.stages[0].sampler_remap.size() == 3);
    blob.back() ^= 0xFFu;
    assert(!metalrtx_iris::deserialize_metal_program(blob.data(), blob.size(), out_prog));
    assert(!metalrtx_iris::deserialize_metal_program(blob.data(), 10, out_prog));

    // 4. Draw validation guards + bounded FrameDrawLedger
    metalrtx::game::DrawValidationInput vi{};
    assert(metalrtx::game::validate_draw_call(vi) == metalrtx::game::DrawValidationStatus::ZeroCount);
    vi.count = 6;
    vi.indexed = true;
    vi.has_index_buffer = false;
    assert(metalrtx::game::validate_draw_call(vi) == metalrtx::game::DrawValidationStatus::MissingIndexBuffer);
    vi.has_index_buffer = true;
    vi.index_buffer_length = 8;
    vi.index_stride = 2; // needs 12 bytes > 8
    assert(metalrtx::game::validate_draw_call(vi) == metalrtx::game::DrawValidationStatus::IndexBufferOverflow);
    vi.index_buffer_length = 12;
    assert(metalrtx::game::validate_draw_call(vi) == metalrtx::game::DrawValidationStatus::Ok);

    auto bucket = metalrtx::game::classify_draw_bucket(
        false, false, false, false, false, false, metalrtx_iris::BedrockFlagBanner, true, false);
    assert(bucket == metalrtx::game::DrawBucket::Banner);

    metalrtx::game::FrameDrawLedger ledger;
    ledger.begin_frame();
    metalrtx::game::CapturedDrawMeta m{};
    m.bucket = metalrtx::game::DrawBucket::OpaqueTerrain;
    m.vertex_or_index_count = 36;
    for (size_t i = 0; i < metalrtx::game::FrameDrawLedger::kMaxCapturedDraws + 5; ++i) {
        ledger.record(m, false);
    }
    auto st = ledger.finish_frame();
    assert(st.total_draws == metalrtx::game::FrameDrawLedger::kMaxCapturedDraws + 5);
    assert(st.dropped_over_cap == 5);
    assert(ledger.snapshot_draws().size() == metalrtx::game::FrameDrawLedger::kMaxCapturedDraws);

    // 5. PackOptionsModel (§-code stripping, profile, toggle clamp, apply)
    assert(metalrtx_pack::sanitize_option_label("\xC2\xA7" "aShadow Quality") == "Shadow Quality");
    metalrtx_iris::ShaderOptionStore store;
    store.parse("BLOOM=true\nSHADOW_RES=1024\nprofile.LOW=BLOOM=false\n");
    metalrtx_pack::PackOptionsModel model;
    model.load_from_properties(store, { "LOW", "HIGH" });
    auto lines = model.schema_lines();
    assert(!lines.empty() && lines[0].rfind("#profile|Profile|steps|0|0|LOW,HIGH,Custom", 0) == 0);
    assert(model.set_by_id("BLOOM", 99.0f));
    assert(model.set_by_id("BLOOM", 0.0f));
    assert(model.overrides().at("BLOOM") == "false");
    assert(model.set_by_id("java.apply", 1.0f));
    assert(model.consume_apply_request() == true);
    assert(model.consume_apply_request() == false);
}

void test_milestone5_pbr_mob_and_exec() {
    // 1. Bedrock <-> Java texture aliases
    assert(metalrtx_iris::bedrock_to_java_texture_name("lit_pumpkin") == "jack_o_lantern");
    assert(metalrtx_iris::bedrock_to_java_texture_name("tallgrass") == "short_grass");
    assert(metalrtx_iris::bedrock_to_java_texture_name("flowing_water") == "water_flow");
    assert(metalrtx_iris::bedrock_to_java_texture_name("stone") == "stone");

    // 2. .texture_set.json parser (no regex, no exceptions)
    metalrtx_iris::BedrockTextureSet ts;
    assert(metalrtx_iris::parse_bedrock_texture_set_json(
        "{\"format_version\":\"1.16.100\",\"minecraft:texture_set\":{"
        "\"color\":\"iron_block\",\"heightmap\":\"iron_block_h\","
        "\"metalness_emissive_roughness\":\"iron_block_mer\"}}", ts));
    assert(ts.color == "iron_block" && ts.heightmap == "iron_block_h" && ts.mer == "iron_block_mer");
    assert(!metalrtx_iris::parse_bedrock_texture_set_json("", ts));

    // 3. LabPBR 1.3 _n/_s encoding & heightmap-to-normal baking
    auto px = metalrtx_iris::encode_labpbr_pixel(128, 128, 240, 200, 255, 255, 55);
    assert(px.s[0] == 200 && px.s[1] == 230 && px.s[3] == 254); // smoothness, conductor, emissive<=254
    uint8_t height[16];
    uint8_t mer[64];
    for (int i = 0; i < 16; ++i) {
        height[i] = static_cast<uint8_t>((i % 4) * 60);
        mer[i * 4 + 0] = 200; // metal
        mer[i * 4 + 1] = 0;   // emissive
        mer[i * 4 + 2] = 64;  // rough
        mer[i * 4 + 3] = 255;
    }
    metalrtx_iris::PbrAtlasImage baked;
    assert(metalrtx_iris::bake_labpbr_tile(4, 4, mer, height, nullptr, baked));
    assert(baked.normal_rgba.size() == 64 && baked.specular_rgba.size() == 64);
    assert(!metalrtx_iris::bake_labpbr_tile(4096, 4096, nullptr, nullptr, nullptr, baked)); // cap enforced

    // 4. Perceptual tile signature hash
    uint8_t tile_a[64], tile_b[64];
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 4; ++x) {
            uint8_t v = (x < 2) ? 20 : 230;
            size_t i = static_cast<size_t>(y * 4 + x) * 4;
            tile_a[i] = tile_a[i+1] = tile_a[i+2] = v; tile_a[i+3] = 255;
            tile_b[i] = tile_b[i+1] = tile_b[i+2] = static_cast<uint8_t>(255 - v); tile_b[i+3] = 255;
        }
    }
    uint64_t ha = metalrtx_iris::compute_tile_signature(tile_a, 4, 4);
    uint64_t hb = metalrtx_iris::compute_tile_signature(tile_b, 4, 4);
    assert(metalrtx_iris::tile_signature_distance(ha, ha) == 0);
    assert(metalrtx_iris::tile_signature_distance(ha, hb) == 64);

    // 5. Quad expansion, vertex bounds validation & mob/banner MSL wrapper
    std::vector<uint32_t> qidx;
    assert(metalrtx::game::expand_quad_indices(2, qidx));
    assert(qidx.size() == 12 && qidx[5] == 3 && qidx[6] == 4);
    assert(!metalrtx::game::expand_quad_indices(2000000u, qidx)); // cap enforced

    metalrtx::game::BedrockVertexLayoutCheck vc{};
    vc.buffer_size = 128; vc.stride = 32; vc.vertex_count = 4; vc.has_uv = true; vc.uv_offset = 12;
    assert(metalrtx::game::validate_vertex_layout(vc));
    vc.vertex_count = 5; // 160 > 128
    assert(!metalrtx::game::validate_vertex_layout(vc));

    metalrtx::game::MobWrapperSpec ms{};
    ms.is_banner = true; ms.has_glint = true; ms.has_overlay = true; ms.banner_layers = 4;
    std::string mob_msl = metalrtx::game::build_mob_wrapper_msl(ms);
    assert(mob_msl.find("s_MatTexture1") != std::string::npos);
    assert(mob_msl.find("float4 colors[4]") != std::string::npos);
    assert(mob_msl.find("overlayColor") != std::string::npos);

    // 6. Program binding validator & GL format mapping
    metalrtx_gl::ProgramBindingRequirements req{};
    assert(!metalrtx_gl::validate_program_bindings(req).ok);
    req.has_program = true;
    req.required_vertex_attrs_mask = 0x3;
    req.bound_vertex_attrs_mask = 0x1;
    assert(metalrtx_gl::validate_program_bindings(req).message == "no vertex buffer for attribute 1");
    req.bound_vertex_attrs_mask = 0x3;
    req.required_ubo_mask = 0x1;
    assert(metalrtx_gl::validate_program_bindings(req).message == "no buffer at uniform block 0");
    req.bound_ubo_mask = 0x1;
    assert(metalrtx_gl::validate_program_bindings(req).ok);

    bool fmt_ok = false;
    assert(metalrtx_gl::iris_gl_format_to_colortex(0x881Au, &fmt_ok) == metalrtx_iris::ColortexFormat::RGBA16F && fmt_ok);
    assert(metalrtx_gl::iris_gl_format_to_colortex(0x8C3Au, &fmt_ok) == metalrtx_iris::ColortexFormat::R11G11B10F && fmt_ok);
}

void test_milestone8_real_iris_compat() {
    // 1. world0/ lookup + strict phase/number ordering (final MUST come after composite2!)
    metalrtx_iris::IrisFiles files;
    files.files["lib/common.glsl"] = "#define GAIN 1.5\n#define SCALE_IT(x) \\\n  ((x) * GAIN)\n";
    files.files["world0/deferred.fsh"] = "#version 120\nvoid main(){gl_FragColor=vec4(1);}\n";
    files.files["world0/composite.fsh"] = "#version 120\nvoid main(){gl_FragColor=vec4(1);}\n";
    files.files["world0/composite1.fsh"] = "#version 120\nvoid main(){gl_FragColor=vec4(1);}\n";
    files.files["world0/composite2.fsh"] = "#version 120\nvoid main(){gl_FragColor=vec4(1);}\n";
    files.files["world0/final.fsh"] =
        "#version 120\n"
        "#extension GL_ARB_shader_texture_lod : enable\n"
        "#include \"/lib/common.glsl\"\n"
        "uniform float viewWidth;\n"
        "uniform sampler2D colortex0;\n"
        "uniform sampler2D gaux1;\n"
        "uniform sampler2D noisetex;\n"
        "varying vec2 texcoord;\n"
        "void main() {\n"
        "    vec4 c = texture2D(colortex0, texcoord);\n"
        "    gl_FragColor = SCALE_IT(c) + vec4(viewWidth * 0.0);\n"
        "}\n";
    auto plan = metalrtx_iris::plan_pipeline(files);
    assert(plan.stages.size() == 5);
    assert(plan.stages[0].name == "deferred");
    assert(plan.stages[1].name == "composite");
    assert(plan.stages[2].name == "composite1");
    assert(plan.stages[3].name == "composite2");
    assert(plan.stages[4].name == "final");

    // 2. Full preprocessor + Vulkan-GLSL normalizer + sampler bindings + matching vert MSL
    metalrtx_iris::GlslPreprocessor pp;
    metalrtx_iris::configure_iris_preprocessor(pp, files);
    metalrtx_iris::TranslatedShader ts;
    std::string err;
    assert(metalrtx_iris::translate_iris_shader(
        plan.stages[4].fragment_source, metalrtx_iris::ShaderStage::Fragment, "world0/final.fsh", pp, ts, err));
    assert(ts.glsl_es_source.find("GL_ARB_shader_texture_lod") == std::string::npos);
    assert(ts.glsl_es_source.find("((c) * 1.5)") != std::string::npos);
    assert(ts.glsl_es_source.find("uniform float viewWidth;") == std::string::npos); // deduplicated against UBO
    assert(ts.glsl_es_source.find("layout(binding = 4) uniform highp sampler2D colortex0;") != std::string::npos);
    assert(ts.glsl_es_source.find("layout(location = 0) in vec2 texcoord;") != std::string::npos);
    assert(ts.sampler_bindings.size() == 3);
    assert(ts.sampler_bindings[0].semantic == metalrtx_iris::SamplerSemantic::Colortex && ts.sampler_bindings[0].index == 0);
    assert(ts.sampler_bindings[1].semantic == metalrtx_iris::SamplerSemantic::Colortex && ts.sampler_bindings[1].index == 4); // gaux1 -> colortex4
    assert(ts.sampler_bindings[2].semantic == metalrtx_iris::SamplerSemantic::Noisetex);
    assert(ts.fullscreen_vert_msl.find("[[user(locn0)]]") != std::string::npos);
    assert(ts.fullscreen_vert_msl.find("out.loc0 = uv;") != std::string::npos);

    // 3. Verify #include-expanded DRAWBUFFERS and R11F_G11F_B10F format directives
    metalrtx_iris::IrisFiles inc_files;
    inc_files.files["world0/composite5.fsh"] = "#version 120\n#define FSH\n#include \"/program/composite5.glsl\"\n";
    inc_files.files["program/composite5.glsl"] =
        "/*\nconst int colortex0Format = R11F_G11F_B10F;\n*/\n"
        "void main() {\n"
        "/* DRAWBUFFERS:12 */\n"
        "gl_FragData[0] = vec4(1.0);\n"
        "gl_FragData[1] = vec4(0.0);\n"
        "}\n";
    auto inc_plan = metalrtx_iris::plan_pipeline(inc_files, 0);
    const auto* c5 = inc_plan.find_stage("composite5");
    assert(c5 != nullptr);
    assert(c5->draw_buffers.size() == 2 && c5->draw_buffers[0] == 1 && c5->draw_buffers[1] == 2);
    assert(inc_plan.directives.colortex_formats[0] == metalrtx_iris::ColortexFormat::R11G11B10F);
}

void test_milestone9_shadow_noise_and_ping_pong() {
    // 1. Texel-snapped orthographic shadow matrices (invertible, non-zero ortho scale)
    metalrtx_iris::ShadowCameraParams sp{};
    sp.sun_dir[0] = 0.4f; sp.sun_dir[1] = 0.8f; sp.sun_dir[2] = 0.3f;
    sp.camera_pos[0] = 10.25f; sp.camera_pos[1] = 64.0f; sp.camera_pos[2] = -33.75f;
    sp.shadow_distance = 128.0f;
    sp.shadow_map_resolution = 2048.0f;
    auto sm = metalrtx_iris::compute_shadow_matrices(sp);
    assert(sm.shadow_projection[0] > 0.0f && sm.shadow_projection[5] > 0.0f);
    assert(std::fabs(sm.shadow_model_view[12]) <= 0.25f);
    assert(std::fabs(sm.shadow_model_view[13]) <= 0.25f);

    // 2. Deterministic tileable RGBA8 noise texture
    auto n1 = metalrtx_iris::generate_tileable_noise_rgba8(32, 12345u);
    auto n2 = metalrtx_iris::generate_tileable_noise_rgba8(32, 12345u);
    assert(n1.size() == 32u * 32u * 4u && n1 == n2);

    // 3. Derived sky & fog colors across day / rain / Nether / End / underwater
    float sky_day[3]{}, sky_rain[3]{}, fog_uw[3]{}, fog_nether[3]{}, fog_end[3]{};
    metalrtx_iris::estimate_sky_color(0.9f, 0.0f, sky_day);
    metalrtx_iris::estimate_sky_color(0.9f, 1.0f, sky_rain);
    assert(sky_day[2] > sky_day[0]);
    assert(sky_rain[2] < sky_day[2]); // rain desaturates
    metalrtx_iris::estimate_fog_color(sky_day, 0, true, fog_uw);
    metalrtx_iris::estimate_fog_color(sky_day, 1, false, fog_nether);
    metalrtx_iris::estimate_fog_color(sky_day, 2, false, fog_end);
    assert(fog_uw[2] > fog_uw[0]);
    assert(fog_nether[0] > fog_nether[2]);
    assert(fog_end[2] > fog_end[1]);

    // 4. Multi-pass MRT ping-pong resolution
    metalrtx_iris::IrisFiles files;
    files.files["world0/deferred.fsh"] = "#version 120\n/* DRAWBUFFERS:02 */\nvoid main(){gl_FragData[0]=vec4(1);gl_FragData[1]=vec4(1);}\n";
    files.files["world0/composite.fsh"] = "#version 120\n/* RENDERTARGETS:0 */\nvoid main(){gl_FragData[0]=vec4(1);}\n";
    files.files["world0/final.fsh"] = "#version 120\nvoid main(){gl_FragColor=vec4(1);}\n";
    auto plan = metalrtx_iris::plan_pipeline(files);
    auto resolved = metalrtx_iris::resolve_pass_ping_pong(plan);
    assert(resolved.size() == 3);
    assert(resolved[0].write_targets.size() == 2 && resolved[0].read_alt_mask[0] == 0);
    assert(resolved[1].read_alt_mask[0] == 1 && resolved[1].read_alt_mask[2] == 1); // flipped after deferred!
    assert(resolved[2].read_alt_mask[0] == 0 && resolved[2].flip_after == false);     // flipped again after composite!

    // 5. Block-state rule matcher
    assert(metalrtx_iris::matches_block_state_rule("waterlogged", "true", "true"));
    assert(!metalrtx_iris::matches_block_state_rule("waterlogged", "true", "false"));
    assert(metalrtx_iris::matches_block_state_rule("layers", "*", "4"));
}

void test_milestone10_uniforms_lens_options_and_replay() {
    // 1. Extended Iris 1.7+ uniforms & defaults
    metalrtx_iris::IrisUniforms u;
    assert(approx(u.value("bedrockLevel"), -64.0f));
    assert(approx(u.value("heightLimit"), 384.0f));
    assert(approx(u.value("seaLevel"), 63.0f));
    assert(approx(u.value("cloudHeight"), 192.0f));
    assert(approx(u.value("alphaTestRef"), 0.1f));
    assert(approx(u.value("fogMode"), 9729.0f));
    metalrtx_iris::FrameInputs fi{};
    metalrtx_windows::mat4_identity(fi.model_view);
    metalrtx_windows::mat4_identity(fi.projection);
    metalrtx_windows::mat4_identity(fi.shadow_model_view);
    metalrtx_windows::mat4_identity(fi.shadow_projection);
    fi.camera_pos[0] = -1.25f; fi.camera_pos[1] = 72.5f; fi.camera_pos[2] = 3.75f;
    fi.world_time = 24000 + 6000; // day 1, noon
    u.update_frame(fi);
    const auto& g = u.gpu_uniforms();
    assert(g.worldDay == 1 && g.moonPhase == 1);
    assert(g.cameraPositionInt[0] == -2 && approx(g.cameraPositionFract[0], 0.75f));
    assert(approx(g.eyeAltitude, 72.5f));
    assert(approx(g.playerLookVector[2], -1.0f));

    // 2. camera_lens perspective vs orthographic filter
    float persp[16]{};
    persp[0] = 1.2f; persp[5] = 1.6f; persp[10] = -1.001f; persp[11] = -1.0f; persp[14] = -0.1f;
    float ortho[16]{};
    metalrtx_windows::mat4_identity(ortho);
    assert(metalrtx_iris::is_perspective_projection(persp));
    assert(!metalrtx_iris::is_perspective_projection(ortho));
    assert(metalrtx_iris::is_same_matrix(persp, persp));
    assert(!metalrtx_iris::is_same_matrix(persp, ortho));

    // 3. Dimension-aware shader lookup (world-1 Nether / world1 End)
    metalrtx_iris::IrisFiles files;
    files.files["world0/final.fsh"] = "#version 120\nvoid main(){gl_FragColor=vec4(0,1,0,1);}\n";
    files.files["world-1/final.fsh"] = "#version 120\nvoid main(){gl_FragColor=vec4(1,0,0,1);}\n";
    files.files["world1/final.fsh"] = "#version 120\nvoid main(){gl_FragColor=vec4(0,0,1,1);}\n";
    auto p0 = metalrtx_iris::plan_pipeline(files, 0);
    auto p1 = metalrtx_iris::plan_pipeline(files, 1);
    auto p2 = metalrtx_iris::plan_pipeline(files, 2);
    assert(p0.find_stage("final")->fragment_source.find("0,1,0") != std::string::npos);
    assert(p1.find_stage("final")->fragment_source.find("1,0,0") != std::string::npos);
    assert(p2.find_stage("final")->fragment_source.find("0,0,1") != std::string::npos);

    // 4. Pack-option macro override injection & expanded GLSL built-ins
    metalrtx_iris::GlslPreprocessor pp;
    std::map<std::string, std::string> ov = { { "BLOOM_OFF", "false" }, { "EXPOSURE_VAL", "2.5" } };
    pp.define("BLOOM_OFF", "1");
    metalrtx_iris::configure_iris_preprocessor(pp, files, ov);
    assert(!pp.is_defined("BLOOM_OFF"));
    std::string out_gl, err;
    std::string src_v =
        "#version 120\n"
        "void main() {\n"
        "    mat4 invMv = gl_ModelViewMatrixInverse;\n"
        "    vec4 c = gl_FrontColor + gl_Fog.color + vec4(gl_DepthRange.diff, gl_NormalScale, EXPOSURE_VAL, 0.0);\n"
        "    gl_Position = invMv * c;\n"
        "}\n";
    std::string prep;
    assert(pp.process(src_v, "test.vsh", prep, err));
    std::string norm_v = metalrtx_iris::normalize_glsl_to_320es(prep, metalrtx_iris::ShaderStage::Vertex);
    assert(norm_v.find("inverse(ml_ModelView)") != std::string::npos);
    assert(norm_v.find("ml_Fog.color") != std::string::npos);
    assert(norm_v.find("ml_DepthRange.diff") != std::string::npos);
    assert(norm_v.find("layout(location = 1) in vec4 ml_color;") != std::string::npos);
    assert(norm_v.find("2.5") != std::string::npos);

    // 5. Canonical block-state keys & rule list evaluation
    assert(metalrtx_iris::is_known_block_state_key("waterlogged"));
    assert(metalrtx_iris::is_known_block_state_key("vault_state"));
    assert(metalrtx_iris::is_known_block_state_key("creaking_heart_state"));
    assert(!metalrtx_iris::is_known_block_state_key("nonexistent_prop"));
    std::vector<std::pair<std::string, std::string>> props = {
        { "waterlogged", "true" }, { "powered", "false" }, { "layers", "4" }
    };
    assert(metalrtx_iris::matches_block_state_rule_list("waterlogged=true powered=false", props));
    assert(!metalrtx_iris::matches_block_state_rule_list("waterlogged=true powered=true", props));

    // 6. WorldDrawQueue replay batching (respects shadowEntities toggle)
    metalrtx_iris::IrisFiles wf;
    wf.files["shaders.properties"] = "shadowEntities=false\n";
    wf.files["world0/shadow.fsh"] = "#version 120\nvoid main(){}\n";
    wf.files["world0/gbuffers_terrain.fsh"] = "#version 120\nvoid main(){}\n";
    wf.files["world0/gbuffers_entities.fsh"] = "#version 120\nvoid main(){}\n";
    wf.shaders_properties.parse("shadowEntities=false\n");
    auto wplan = metalrtx_iris::plan_pipeline(wf);
    metalrtx_iris::WorldDrawQueue q;
    metalrtx_iris::WorldDrawRecord t{};
    t.bucket = metalrtx::game::DrawBucket::OpaqueTerrain;
    t.vertex_or_index_count = 360;
    q.push(t);
    metalrtx_iris::WorldDrawRecord e{};
    e.bucket = metalrtx::game::DrawBucket::Entity;
    e.vertex_or_index_count = 120;
    q.push(e);
    metalrtx_iris::WorldDrawRecord eg{};
    eg.bucket = metalrtx::game::DrawBucket::Entity;
    eg.vertex_or_index_count = 60;
    eg.has_glint = true;
    q.push(eg);
    auto batches = q.build_batches(wplan);
    bool saw_shadow_terrain = false, saw_shadow_ent = false, saw_glint = false;
    for (const auto& b : batches) {
        if (b.kind == metalrtx_iris::WorldPassKind::ShadowTerrain) saw_shadow_terrain = true;
        if (b.kind == metalrtx_iris::WorldPassKind::ShadowEntities) saw_shadow_ent = true;
        if (b.kind == metalrtx_iris::WorldPassKind::EntitiesGlint) saw_glint = true;
    }
    assert(saw_shadow_terrain && !saw_shadow_ent && saw_glint);

    // 7. Zip reader skips __MACOSX metadata entries
    namespace fs = std::filesystem;
    fs::path zpath = fs::temp_directory_path() / "metalrtx_m10_macosx.zip";
    auto w16 = [](std::string& b, uint16_t v) {
        b.push_back(static_cast<char>(v & 0xff));
        b.push_back(static_cast<char>((v >> 8) & 0xff));
    };
    auto w32 = [](std::string& b, uint32_t v) {
        b.push_back(static_cast<char>(v & 0xff));
        b.push_back(static_cast<char>((v >> 8) & 0xff));
        b.push_back(static_cast<char>((v >> 16) & 0xff));
        b.push_back(static_cast<char>((v >> 24) & 0xff));
    };
    auto add = [&](std::string& body, std::string& cd, const std::string& name, const std::string& data) {
        uint32_t off = static_cast<uint32_t>(body.size());
        uint32_t sz = static_cast<uint32_t>(data.size());
        w32(body, 0x04034b50u); w16(body, 20); w16(body, 0); w16(body, 0);
        w16(body, 0); w16(body, 0); w32(body, 0); w32(body, sz); w32(body, sz);
        w16(body, static_cast<uint16_t>(name.size())); w16(body, 0);
        body += name; body += data;
        w32(cd, 0x02014b50u); w16(cd, 20); w16(cd, 20); w16(cd, 0); w16(cd, 0);
        w16(cd, 0); w16(cd, 0); w32(cd, 0); w32(cd, sz); w32(cd, sz);
        w16(cd, static_cast<uint16_t>(name.size())); w16(cd, 0); w16(cd, 0);
        w16(cd, 0); w16(cd, 0); w32(cd, 0); w32(cd, off);
        cd += name;
    };
    std::string body, cd;
    add(body, cd, "__MACOSX/._final.fsh", "garbage");
    add(body, cd, "pack/shaders/final.fsh", "#version 120\nvoid main(){gl_FragColor=vec4(1);}\n");
    uint32_t cd_off = static_cast<uint32_t>(body.size());
    std::string zip = body + cd;
    w32(zip, 0x06054b50u); w16(zip, 0); w16(zip, 0);
    w16(zip, 2); w16(zip, 2); w32(zip, static_cast<uint32_t>(cd.size())); w32(zip, cd_off); w16(zip, 0);
    {
        std::ofstream ofs(zpath, std::ios::binary | std::ios::trunc);
        ofs.write(zip.data(), static_cast<std::streamsize>(zip.size()));
    }
    std::map<std::string, std::string> entries;
    assert(metalrtx_pack::read_zip_entries(zpath.string(), entries, err));
    assert(entries.size() == 1 && entries.count("pack/shaders/final.fsh") == 1);
    fs::remove(zpath);
}

void test_milestone11_comma_decls_and_directives() {
    // 1. Comma-separated samplers & varyings + flat qualifier + uniform initializer strip
    std::string fsrc =
        "#version 120\n"
        "uniform sampler2D colortex0, colortex1, noisetex;\n"
        "uniform float exposure = 1.25;\n"
        "varying vec2 texcoord, lmcoord;\n"
        "flat varying int matId;\n"
        "const float wetnessHalflife = 300.0;\n"
        "const bool generateShadowMipmap = true;\n"
        "const int colortex3Format = R32UI;\n"
        "void main() {\n"
        "    vec4 a = texture2DGrad(colortex0, texcoord, vec2(0.0), vec2(0.0));\n"
        "    vec4 b = shadow2DProj(colortex1, vec4(lmcoord, 0.0, 1.0));\n"
        "    gl_FragColor = (a + b) * exposure;\n"
        "}\n";
    std::vector<metalrtx_iris::SamplerBinding> sbs;
    std::vector<metalrtx_iris::VaryingInterface> vs;
    std::string norm = metalrtx_iris::normalize_glsl_to_320es(
        fsrc, metalrtx_iris::ShaderStage::Fragment, &sbs, &vs);
    assert(sbs.size() == 3);
    assert(sbs[0].binding == 4 && sbs[1].binding == 5 && sbs[2].binding == 6);
    assert(sbs[2].semantic == metalrtx_iris::SamplerSemantic::Noisetex);
    assert(vs.size() == 3);
    assert(norm.find("layout(location = 0) in vec2 texcoord;") != std::string::npos);
    assert(norm.find("layout(location = 1) in vec2 lmcoord;") != std::string::npos);
    assert(norm.find("layout(location = 2) flat in int matId;") != std::string::npos);
    assert(norm.find("uniform float exposure;") != std::string::npos);
    assert(norm.find("textureGrad(colortex0") != std::string::npos);
    assert(norm.find("textureProj(colortex1") != std::string::npos);

    // 2. Pack std140 strips uniform "= default" cleanly
    auto packed = metalrtx_iris::pack_loose_uniforms_to_std140(
        "#version 320 es\nprecision highp float;\nuniform float alpha = 0.5;\nvoid main(){}\n", 1);
    assert(packed.modified && packed.fields.size() == 1 && packed.fields[0].name == "alpha");

    // 3. Extended PackDirectives (wetnessHalflife, generateShadowMipmap, R32UI)
    metalrtx_iris::PackDirectives pd;
    metalrtx_iris::parse_pack_const_directives(fsrc, pd);
    assert(approx(pd.wetness_halflife, 300.0f));
    assert(pd.generate_shadow_mipmap == true);
    assert(pd.colortex_formats[3] == metalrtx_iris::ColortexFormat::R32F);
}

void test_milestone12_varying_matching_and_plain_ubo_fill() {
    // 1. Deterministic vertex <-> fragment varying matching (reordered & dropped)
    metalrtx_iris::GlslPreprocessor pp;
    std::string err;
    metalrtx_iris::TranslatedShader vert;
    std::string vsrc =
        "#version 120\n"
        "varying vec2 lmcoord;\n"
        "varying vec2 texcoord;\n"
        "flat varying int blockId;\n"
        "void main() { gl_Position = vec4(0.0); }\n";
    assert(metalrtx_iris::translate_iris_shader(vsrc, metalrtx_iris::ShaderStage::Vertex, "t.vsh", pp, vert, err));
    assert(vert.varyings.size() == 3);
    std::map<std::string, uint32_t> locMap;
    for (const auto& v : vert.varyings) locMap[v.name] = v.location;
    assert(locMap["lmcoord"] == 0 && locMap["texcoord"] == 1 && locMap["blockId"] == 2);

    metalrtx_iris::TranslatedShader frag;
    std::string fsrc =
        "#version 120\n"
        "flat varying int blockId;\n"
        "varying vec2 texcoord;\n"
        "uniform float alphaTestRef;\n"
        "uniform int worldDay;\n"
        "uniform mat4 gCustomMat;\n"
        "void main() { gl_FragColor = vec4(alphaTestRef + float(worldDay)); }\n";
    assert(metalrtx_iris::translate_iris_shader(fsrc, metalrtx_iris::ShaderStage::Fragment, "t.fsh", pp, frag, err, &locMap));
    // Reordered fragment varyings MUST adopt vertex locations (blockId=2, texcoord=1)!
    assert(frag.glsl_es_source.find("layout(location = 2) flat in int blockId;") != std::string::npos);
    assert(frag.glsl_es_source.find("layout(location = 1) in vec2 texcoord;") != std::string::npos);

    // 2. MLPlainUniforms std140 buffer fill
    auto packed = metalrtx_iris::pack_loose_uniforms_to_std140(
        "#version 320 es\nprecision highp float;\n"
        "uniform float alphaTestRef;\n"
        "uniform int worldDay;\n"
        "uniform mat4 gCustomMat;\nvoid main(){}\n", 1);
    assert(packed.modified && packed.fields.size() == 3);
    std::map<std::string, float> vals = { { "alphaTestRef", 0.25f }, { "worldDay", 7.0f } };
    std::vector<uint8_t> bytes;
    metalrtx_iris::fill_plain_uniform_buffer(packed.fields, packed.total_size, vals, bytes);
    assert(bytes.size() >= packed.total_size);
    float fval = 0.0f;
    int32_t ival = 0;
    float m00 = 0.0f;
    std::memcpy(&fval, bytes.data() + packed.fields[0].offset, 4);
    std::memcpy(&ival, bytes.data() + packed.fields[1].offset, 4);
    std::memcpy(&m00, bytes.data() + packed.fields[2].offset, 4);
    assert(approx(fval, 0.25f));
    assert(ival == 7);
    assert(approx(m00, 1.0f)); // identity fallback for mat4

    // 3. SPIRV-Cross generated MSL buffer slot resolution
    std::string msl_sample =
        "fragment float4 main0(constant MLIrisUniforms& _12 [[buffer(0)]], "
        "constant MLPlainUniforms& _34 [[buffer(2)]]) { return float4(1.0); }";
    assert(metalrtx_iris::find_msl_uniform_buffer_slot(msl_sample, "MLIrisUniforms") == 0);
    assert(metalrtx_iris::find_msl_uniform_buffer_slot(msl_sample, "MLPlainUniforms") == 2);
    assert(metalrtx_iris::find_msl_uniform_buffer_slot(msl_sample, "Missing") == -1);
}

void test_milestone13_expr_shadow_and_compute() {
    // 1. IrisExpressionStore (uniform.*, variable.*, if(), smooth(), clamp(), trig, div-zero safe)
    metalrtx_iris::ShaderOptionStore props;
    props.parse(
        "variable.float.isDay = if(sunAngle < 0.5, 1.0, 0.0)\n"
        "uniform.float.dayMix = smooth(isDay, 1.0, 1.0)\n"
        "uniform.float.pulse = clamp(sin(pi * 0.5) + 0.5, 0.0, 1.0)\n"
        "uniform.int.stepped = if(rainStrength > 0.5, 2, 1)\n"
        "uniform.bool.isWet = wetness > 0.2\n"
        "uniform.float.safeDiv = 1.0 / 0.0\n"
    );
    metalrtx_iris::IrisExpressionStore exprs;
    exprs.load_from_properties(props);
    assert(exprs.count() == 6);

    std::map<std::string, float> env = {
        { "sunAngle", 0.25f }, { "rainStrength", 0.8f }, { "wetness", 0.35f }
    };
    exprs.evaluate_all(env, 0.5f);
    assert(approx(env["isDay"], 1.0f));
    assert(approx(env["dayMix"], 1.0f));
    assert(approx(env["pulse"], 1.0f));
    assert(approx(env["stepped"], 2.0f));
    assert(approx(env["isWet"], 1.0f));
    assert(approx(env["safeDiv"], 0.0f));

    // Flip to night and verify smooth() interpolates smoothly instead of jumping
    env["sunAngle"] = 0.75f;
    exprs.evaluate_all(env, 1.0f);
    assert(approx(env["isDay"], 0.0f));
    assert(approx(env["dayMix"], 0.5f, 0.02f)); // exp2(-1/1) = 0.5

    // 2. IrisUniforms integration
    metalrtx_iris::IrisUniforms u;
    u.set_properties(props);
    metalrtx_iris::FrameInputs fi{};
    metalrtx_windows::mat4_identity(fi.model_view);
    metalrtx_windows::mat4_identity(fi.projection);
    metalrtx_windows::mat4_identity(fi.shadow_model_view);
    metalrtx_windows::mat4_identity(fi.shadow_projection);
    fi.world_time = 6000;
    fi.rain_strength = 0.9f;
    u.update_frame(fi);
    assert(approx(u.value("stepped"), 2.0f));

    // 3. sampler2DShadow flag & Compute stage normalization (no frag outputs injected)
    std::string f_sh =
        "#version 120\n"
        "uniform sampler2DShadow shadowtex0;\n"
        "void main() { gl_FragColor = shadow2D(shadowtex0, vec3(0.5)); }\n";
    std::vector<metalrtx_iris::SamplerBinding> sbs;
    metalrtx_iris::normalize_glsl_to_320es(f_sh, metalrtx_iris::ShaderStage::Fragment, &sbs);
    assert(sbs.size() == 1 && sbs[0].is_shadow_sampler == true);
    assert(sbs[0].semantic == metalrtx_iris::SamplerSemantic::Shadowtex);

    metalrtx_iris::GlslPreprocessor cpp;
    metalrtx_iris::TranslatedShader comp;
    std::string err;
    std::string csrc = "#version 430\nlayout(local_size_x = 8, local_size_y = 8) in;\nvoid main() {}\n";
    assert(metalrtx_iris::translate_iris_shader(csrc, metalrtx_iris::ShaderStage::Compute, "shadowcomp.csh", cpp, comp, err));
    assert(comp.glsl_es_source.find("ml_frag_color") == std::string::npos);
    assert(comp.glsl_es_source.find("local_size_x = 8") != std::string::npos);
}

void test_milestones_14_to_17() {
    // M14a: Raw SPIR-V binding & hazard inspector
    // Minimal valid SPIR-V: OpTypeImage(1), OpTypePointer(2, UniformConstant, 1),
    // OpVariable(3, ptr=2, UniformConstant), OpDecorate(3, Binding, 4),
    // OpTypeImage(4, sampled=2 storage), OpTypePointer(5, UniformConstant, 4),
    // OpVariable(6, ptr=5, UniformConstant), OpDecorate(6, Binding, 4) -> hazard!
    std::vector<uint32_t> spv;
    auto push_op = [&](uint16_t op, std::initializer_list<uint32_t> operands) {
        uint32_t wc = static_cast<uint32_t>(1 + operands.size());
        spv.push_back((wc << 16) | op);
        for (uint32_t v : operands) spv.push_back(v);
    };
    spv.push_back(0x07230203u); // header
    spv.push_back(0x00010300u); // version 1.3
    spv.push_back(0u);          // generator
    spv.push_back(10u);         // bound
    spv.push_back(0u);          // schema
    push_op(71, { 3, 33, 4 });  // OpDecorate %3 Binding 4
    push_op(71, { 6, 33, 4 });  // OpDecorate %6 Binding 4 (overlap hazard!)
    push_op(25, { 1, 9, 1, 0, 0, 0, 1 }); // OpTypeImage %1 sampled=1 2D
    push_op(32, { 2, 0, 1 });             // OpTypePointer %2 UniformConstant %1
    push_op(59, { 2, 3, 0 });             // OpVariable %3
    push_op(25, { 4, 9, 1, 0, 0, 0, 2 }); // OpTypeImage %4 sampled=2 storage 2D
    push_op(32, { 5, 0, 4 });             // OpTypePointer %5 UniformConstant %4
    push_op(59, { 5, 6, 0 });             // OpVariable %6
    auto rep = metalrtx_iris::inspect_spirv_bindings(spv);
    assert(rep.valid);
    assert(rep.sampled_image_bindings.size() == 1 && rep.sampled_image_bindings[0] == 4);
    assert(rep.storage_image_bindings.size() == 1 && rep.storage_image_bindings[0] == 4);
    assert(rep.has_read_write_hazard);

    // M14b: Software linear filter rewriter
    std::map<std::string, int> modes = { { "noisetex", 1 } };
    std::string lin = metalrtx_iris::apply_linear_filter_rewrite(
        "#version 320 es\nprecision highp float;\nvec4 f(){return texture(noisetex, uv);}\n", modes);
    assert(lin.find("vec4 ml_sample_linear(") != std::string::npos);
    assert(lin.find("ml_sample_linear(noisetex, uv)") != std::string::npos);

    // M14c: Extended GL internal format table
    bool ok = false;
    assert(metalrtx_gl::iris_gl_format_to_colortex(0x8C3Du, &ok) == metalrtx_iris::ColortexFormat::R11G11B10F && ok);
    assert(metalrtx_gl::iris_gl_format_to_colortex(0x8CACu, &ok) == metalrtx_iris::ColortexFormat::R32F && ok);

    // M15: Full GLSL lexer & token rewriter
    std::string rewritten = metalrtx_iris::rewrite_glsl_tokens(
        "#version 320 es\nprecision highp float;\n"
        "float k[3] = float[3](1, 2, 3);\n"
        "float helper(float x) { return pow(x, 2) + gl_LightSource[0].diffuse.r; }\n"
        "void main() { vec4 v = vec4(0, 0, 0, 1); }\n");
    assert(rewritten.find("float[3](1.0, 2.0, 3.0)") != std::string::npos);
    assert(rewritten.find("pow(x, 2.0)") != std::string::npos);
    assert(rewritten.find("vec4(0.0, 0.0, 0.0, 1.0)") != std::string::npos);
    assert(rewritten.find("MLLightSourceParams") != std::string::npos);
    assert(rewritten.find("ml_LightSource[0]") != std::string::npos);
    auto fns = metalrtx_iris::list_glsl_functions(rewritten);
    assert(fns.size() == 2 && fns[0] == "helper" && fns[1] == "main");

    // M16a: Full IrisCacheEntry round-trip + atomic disk persistence
    metalrtx_iris::IrisFiles cf;
    cf.files["world0/final.fsh"] = "void main(){}";
    std::string ckey = metalrtx_iris::make_pack_cache_key(cf, 0, { { "BLOOM", "true" } });
    assert(ckey.size() == 16);
    metalrtx_iris::IrisCacheEntry entry;
    entry.pack_path = "test.zip";
    entry.pack_fingerprint = ckey;
    entry.options_digest = "abcd";
    entry.dimension = 0;
    metalrtx_iris::CachedMetalProgram cp;
    cp.key = "final";
    cp.stages.push_back({ "main0", "fragment float4 main0(){return float4(1);}", { 0 } });
    entry.programs.push_back(cp);
    std::string tmp_dir = (std::filesystem::temp_directory_path() / "metalrtx_m16_cache").string();
    std::string err;
    assert(metalrtx_iris::iris_cache_save(tmp_dir, entry, err));
    metalrtx_iris::IrisCacheEntry loaded;
    assert(metalrtx_iris::iris_cache_load(tmp_dir, ckey, loaded));
    assert(loaded.programs.size() == 1 && loaded.programs[0].key == "final");
    std::filesystem::remove_all(tmp_dir);

    // M16b: Atlas cell matcher + block ID + light level table
    metalrtx_iris::ShaderOptionStore bp;
    bp.parse("block.10042 = minecraft:glowstone minecraft:sea_lantern\n");
    metalrtx_iris::BlockIdTable ids;
    ids.parse(bp);
    assert(ids.find_id("glowstone") == 10042);
    assert(metalrtx_iris::lookup_block_light_level("glowstone") == 15);
    assert(metalrtx_iris::lookup_block_light_level("soul_torch") == 10);
    assert(metalrtx_iris::lookup_block_light_level("magma") == 3);
    uint8_t atlas[4 * 4 * 4];
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 4; ++x) {
            uint8_t v = (x < 2) ? 30 : 220;
            size_t idx = static_cast<size_t>(y * 4 + x) * 4;
            atlas[idx] = atlas[idx+1] = atlas[idx+2] = v; atlas[idx+3] = 255;
        }
    }
    uint64_t gsig = metalrtx_iris::compute_tile_signature(atlas, 4, 4);
    std::map<uint64_t, std::string> sigs = { { gsig, "glowstone" } };
    auto cells = metalrtx_iris::match_atlas_cells(atlas, 4, 4, 4, sigs, ids);
    assert(cells.size() == 1 && cells[0].block_id == 10042 && cells[0].light_level == 15);

    // M17: MLIrisDrawUniforms + frustum culling + world render-state planner
    float id[16], mv[16];
    metalrtx_windows::mat4_identity(id);
    metalrtx_windows::mat4_identity(mv);
    mv[12] = 5.0f;
    auto draw_u = metalrtx_iris::build_iris_draw_uniforms(mv, id, id);
    assert(approx(draw_u.ml_MVP[12], 5.0f));
    auto planes = metalrtx_iris::extract_frustum_planes(id);
    float bmin[3] = { -0.5f, -0.5f, 0.2f }, bmax[3] = { 0.5f, 0.5f, 0.8f };
    float omin[3] = { 5.0f, 5.0f, 5.0f }, omax[3] = { 6.0f, 6.0f, 6.0f };
    assert(metalrtx_iris::aabb_in_frustum(planes, bmin, bmax));
    assert(!metalrtx_iris::aabb_in_frustum(planes, omin, omax));

    metalrtx_iris::WorldPassBatch wb;
    wb.kind = metalrtx_iris::WorldPassKind::WaterTranslucent;
    wb.iris_stage = "gbuffers_water";
    metalrtx_iris::WorldDrawRecord wd{}; wd.vertex_or_index_count = 36;
    wb.draws.push_back(wd);
    metalrtx_iris::IrisPipelinePlan empty_plan;
    auto states = metalrtx_iris::plan_world_pass_states({ wb }, empty_plan);
    assert(states.size() == 1 && states[0].alpha_blend && !states[0].depth_write);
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
    test_bedrock_frame_and_zero_regex();
    test_milestone4_translator_capture_options();
    test_milestone5_pbr_mob_and_exec();
    test_milestone8_real_iris_compat();
    test_milestone9_shadow_noise_and_ping_pong();
    test_milestone10_uniforms_lens_options_and_replay();
    test_milestone11_comma_decls_and_directives();
    test_milestone12_varying_matching_and_plain_ubo_fill();
    test_milestone13_expr_shadow_and_compute();
    test_milestones_14_to_17();
    std::printf("All MetalRTX Milestones 1-17 tests PASSED.\n");
    return 0;
}
