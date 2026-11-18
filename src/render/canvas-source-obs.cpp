#include "canvas-source-obs.hpp"
#include "core/display-model.hpp"
#include "homography-solver.hpp"
#include <graphics/vec4.h>
#include <graphics/matrix4.h>
#include <obs-frontend-api.h>
#include <unordered_map>
#include <vector>

namespace AeriaDisplay {

namespace {
    static gs_effect_t* s_homographyEffect = nullptr;
    static gs_effect_t* s_meshEffect = nullptr;
    static gs_texrender_t* s_inputTexRender = nullptr;
    static std::unordered_map<std::string, obs_source_t*> s_canvasSourceMap;

    static const char* kHomographyShaderSource = R"(
uniform float4x4 ViewProj;
uniform texture2d image;
uniform row_major float4x4 inv_homography;
uniform float4 uv_bounds;
uniform float opacity;

sampler_state textureSampler {
	Filter    = Linear;
	AddressU  = Clamp;
	AddressV  = Clamp;
};

struct VertDataIn {
	float4 pos : POSITION;
	float2 uv  : TEXCOORD0;
};

struct VertDataOut {
	float4 pos : POSITION;
	float2 uv  : TEXCOORD0;
	float2 screen_pos : TEXCOORD1;
};

VertDataOut VSDefault(VertDataIn v_in)
{
	VertDataOut vert_out;
	vert_out.pos = mul(float4(v_in.pos.xyz, 1.0), ViewProj);
	vert_out.uv  = v_in.uv;
	vert_out.screen_pos = v_in.pos.xy;
	return vert_out;
}

float4 PSWarp(VertDataOut v_in) : TARGET
{
	float3 h_in = float3(v_in.screen_pos.x, v_in.screen_pos.y, 1.0);
	float u_prime = inv_homography[0].x * h_in.x + inv_homography[0].y * h_in.y + inv_homography[0].z * h_in.z;
	float v_prime = inv_homography[1].x * h_in.x + inv_homography[1].y * h_in.y + inv_homography[1].z * h_in.z;
	float w_prime = inv_homography[2].x * h_in.x + inv_homography[2].y * h_in.y + inv_homography[2].z * h_in.z;

	if (abs(w_prime) < 1e-6) {
		return float4(0.0, 0.0, 0.0, 0.0);
	}

	float frame_u = u_prime / w_prime;
	float frame_v = v_prime / w_prime;

	if (frame_u < 0.0 || frame_u > 1.0 || frame_v < 0.0 || frame_v > 1.0) {
		return float4(0.0, 0.0, 0.0, 0.0);
	}

	float2 uv = float2(
		uv_bounds.x + (uv_bounds.z - uv_bounds.x) * frame_u,
		uv_bounds.y + (uv_bounds.w - uv_bounds.y) * frame_v
	);

	float4 color = image.Sample(textureSampler, uv);
	color.rgb *= color.a;
	color *= opacity;
	return color;
}

technique Draw
{
	pass
	{
		vertex_shader = VSDefault(v_in);
		pixel_shader  = PSWarp(v_in);
	}
}
)";

    static const char* kMeshShaderSource = R"(
uniform float4x4 ViewProj;
uniform texture2d image;
uniform float opacity;

sampler_state textureSampler {
	Filter    = Linear;
	AddressU  = Clamp;
	AddressV  = Clamp;
};

struct VertDataIn {
	float4 pos : POSITION;
	float2 uv  : TEXCOORD0;
};

struct VertDataOut {
	float4 pos : POSITION;
	float2 uv  : TEXCOORD0;
};

VertDataOut VSDefault(VertDataIn v_in)
{
	VertDataOut vert_out;
	vert_out.pos = mul(float4(v_in.pos.xyz, 1.0), ViewProj);
	vert_out.uv  = v_in.uv;
	return vert_out;
}

float4 PSMesh(VertDataOut v_in) : TARGET
{
	float4 color = image.Sample(textureSampler, v_in.uv);
	color.rgb *= color.a;
	color *= opacity;
	return color;
}

technique Draw
{
	pass
	{
		vertex_shader = VSDefault(v_in);
		pixel_shader  = PSMesh(v_in);
	}
}
)";

    struct CanvasSourceContext {
        obs_source_t* source = nullptr;
        std::string canvas_id;
        std::vector<obs_source_t*> active_input_sources;
    };

    void LoadShaders() {
        if (!s_homographyEffect) {
            char* shaderPath = obs_module_file("shaders/homography_warp.effect");
            if (shaderPath) {
                s_homographyEffect = gs_effect_create_from_file(shaderPath, nullptr);
                bfree(shaderPath);
            }
            if (!s_homographyEffect) {
                s_homographyEffect = gs_effect_create(kHomographyShaderSource, "embedded_homography", nullptr);
            }
        }
        if (!s_meshEffect) {
            char* shaderPath = obs_module_file("shaders/mesh_warp.effect");
            if (shaderPath) {
                s_meshEffect = gs_effect_create_from_file(shaderPath, nullptr);
                bfree(shaderPath);
            }
            if (!s_meshEffect) {
                s_meshEffect = gs_effect_create(kMeshShaderSource, "embedded_mesh", nullptr);
            }
        }
    }

    const char* CanvasSourceGetName(void*) {
        return "Aeria Virtual Canvas";
    }

    void* CanvasSourceCreate(obs_data_t* settings, obs_source_t* source) {
        auto* ctx = new CanvasSourceContext();
        ctx->source = source;
        const char* cid = obs_data_get_string(settings, "canvas_id");
        ctx->canvas_id = cid ? cid : "canvas_main";
        return ctx;
    }

    void CanvasSourceDestroy(void* data) {
        auto* ctx = static_cast<CanvasSourceContext*>(data);
        if (ctx) {
            for (auto* s : ctx->active_input_sources) {
                if (s) {
                    obs_source_dec_showing(s);
                    obs_source_dec_active(s);
                    obs_source_release(s);
                }
            }
            ctx->active_input_sources.clear();
            delete ctx;
        }
    }

    void CanvasSourceActivate(void* data) {
        auto* ctx = static_cast<CanvasSourceContext*>(data);
        if (!ctx) return;
        auto* canvas = DisplayModel::Instance().GetCanvasById(ctx->canvas_id);
        if (!canvas) return;

        for (auto* s : ctx->active_input_sources) {
            if (s) {
                obs_source_dec_showing(s);
                obs_source_dec_active(s);
                obs_source_release(s);
            }
        }
        ctx->active_input_sources.clear();

        for (auto* inSrc : canvas->GetInputSources()) {
            if (!inSrc || inSrc->target_name.empty()) continue;
            obs_source_t* s = obs_get_source_by_name(inSrc->target_name.c_str());
            if (s) {
                obs_source_inc_showing(s);
                obs_source_inc_active(s);
                ctx->active_input_sources.push_back(s);
            }
        }
    }

    void CanvasSourceDeactivate(void* data) {
        auto* ctx = static_cast<CanvasSourceContext*>(data);
        if (!ctx) return;

        for (auto* s : ctx->active_input_sources) {
            if (s) {
                obs_source_dec_showing(s);
                obs_source_dec_active(s);
                obs_source_release(s);
            }
        }
        ctx->active_input_sources.clear();
    }

    uint32_t CanvasSourceGetWidth(void* data) {
        auto* ctx = static_cast<CanvasSourceContext*>(data);
        if (ctx) {
            auto* vc = DisplayModel::Instance().GetCanvasById(ctx->canvas_id);
            if (vc) return vc->width;
        }
        return 1920;
    }

    uint32_t CanvasSourceGetHeight(void* data) {
        auto* ctx = static_cast<CanvasSourceContext*>(data);
        if (ctx) {
            auto* vc = DisplayModel::Instance().GetCanvasById(ctx->canvas_id);
            if (vc) return vc->height;
        }
        return 1080;
    }

    void RenderInputSourceLayer(const CanvasSource& src, uint32_t canvasW, uint32_t canvasH) {
        if (!src.visible) return;

        obs_source_t* targetSource = nullptr;

        switch (src.type) {
        case SourceType::ProgramOut:
            targetSource = obs_get_output_source(0);
            if (!targetSource) {
                targetSource = obs_frontend_get_current_scene();
            }
            break;
        case SourceType::Scene:
        case SourceType::Canvas:
        case SourceType::ObsSource:
            if (!src.target_name.empty()) {
                targetSource = obs_get_source_by_name(src.target_name.c_str());
            }
            break;
        default:
            break;
        }

        if (!targetSource) return;

        uint32_t srcW = obs_source_get_width(targetSource);
        uint32_t srcH = obs_source_get_height(targetSource);
        if (srcW == 0 || srcH == 0) {
            obs_video_info ovi;
            if (obs_get_video_info(&ovi)) {
                srcW = ovi.base_width;
                srcH = ovi.base_height;
            }
        }

        if (srcW > 0 && srcH > 0) {
            obs_source_inc_showing(targetSource);

            gs_matrix_push();

            // Position and rotation
            gs_matrix_translate3f(src.input.x, src.input.y, 0.0f);
            if (std::fabs(src.input.rotation) > 0.01f) {
                gs_matrix_translate3f(src.input.width * 0.5f, src.input.height * 0.5f, 0.0f);
                gs_matrix_rotaa4f(0.0f, 0.0f, 1.0f, RAD(src.input.rotation));
                gs_matrix_translate3f(-src.input.width * 0.5f, -src.input.height * 0.5f, 0.0f);
            }

            // Scaling
            float scaleX = src.input.width / static_cast<float>(srcW);
            float scaleY = src.input.height / static_cast<float>(srcH);
            if (src.input.flip_h) scaleX = -scaleX;
            if (src.input.flip_v) scaleY = -scaleY;
            gs_matrix_scale3f(scaleX, scaleY, 1.0f);

            obs_source_video_render(targetSource);
            gs_matrix_pop();

            obs_source_dec_showing(targetSource);
        }

        obs_source_release(targetSource);
    }

    void CanvasSourceVideoRender(void* data, gs_effect_t*) {
        auto* ctx = static_cast<CanvasSourceContext*>(data);
        if (!ctx) return;

        auto* canvas = DisplayModel::Instance().GetCanvasById(ctx->canvas_id);
        if (!canvas) return;

        CanvasSourceObs::RenderCanvas(canvas->id, canvas->width, canvas->height);
    }

    obs_source_info s_canvasSourceInfo = {};
}

void CanvasSourceObs::RegisterSource() {
    s_canvasSourceInfo.id = "aeria_advanceddisplay_canvas_source";
    s_canvasSourceInfo.type = OBS_SOURCE_TYPE_INPUT;
    s_canvasSourceInfo.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW;
    s_canvasSourceInfo.get_name = CanvasSourceGetName;
    s_canvasSourceInfo.create = CanvasSourceCreate;
    s_canvasSourceInfo.destroy = CanvasSourceDestroy;
    s_canvasSourceInfo.get_width = CanvasSourceGetWidth;
    s_canvasSourceInfo.get_height = CanvasSourceGetHeight;
    s_canvasSourceInfo.video_render = CanvasSourceVideoRender;
    s_canvasSourceInfo.activate = CanvasSourceActivate;
    s_canvasSourceInfo.deactivate = CanvasSourceDeactivate;
    s_canvasSourceInfo.show = CanvasSourceActivate;
    s_canvasSourceInfo.hide = CanvasSourceDeactivate;

    obs_register_source(&s_canvasSourceInfo);
}

obs_source_t* CanvasSourceObs::GetOrCreateSourceForCanvas(const std::string& canvasId, const std::string& canvasName) {
    auto it = s_canvasSourceMap.find(canvasId);
    if (it != s_canvasSourceMap.end() && it->second) {
        return it->second;
    }

    obs_data_t* settings = obs_data_create();
    obs_data_set_string(settings, "canvas_id", canvasId.c_str());

    std::string srcName = "Advanced Display - " + canvasName;
    obs_source_t* src = obs_source_create("aeria_advanceddisplay_canvas_source", srcName.c_str(), settings, nullptr);
    obs_data_release(settings);

    if (src) {
        s_canvasSourceMap[canvasId] = src;
    }
    return src;
}

void CanvasSourceObs::DestroySourceForCanvas(const std::string& canvasId) {
    auto it = s_canvasSourceMap.find(canvasId);
    if (it != s_canvasSourceMap.end()) {
        if (it->second) {
            obs_source_remove(it->second);
            obs_source_release(it->second);
        }
        s_canvasSourceMap.erase(it);
    }
}

void CanvasSourceObs::RenderCanvas(const std::string& canvasId, uint32_t width, uint32_t height) {
    auto* canvas = DisplayModel::Instance().GetCanvasById(canvasId);
    if (!canvas || width == 0 || height == 0) return;

    LoadShaders();

    // 1. Offscreen Render Target for Input Composition
    if (!s_inputTexRender) {
        s_inputTexRender = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
    }

    if (s_inputTexRender && gs_texrender_begin(s_inputTexRender, width, height)) {
        vec4 clearColor;
        vec4_set(&clearColor, 0.0f, 0.0f, 0.0f, 0.0f);
        gs_clear(GS_CLEAR_COLOR, &clearColor, 0.0f, 0);

        gs_ortho(0.0f, static_cast<float>(width), 0.0f, static_cast<float>(height), -100.0f, 100.0f);

        // Render Lower Zone (Input Sources) from bottom to top
        auto inputSources = canvas->GetInputSources();
        for (auto* src : inputSources) {
            if (src) RenderInputSourceLayer(*src, width, height);
        }

        gs_texrender_end(s_inputTexRender);
    }

    gs_texture_t* inputTex = gs_texrender_get_texture(s_inputTexRender);
    if (!inputTex) return;

    // Restore render target viewport and ortho projection for Output surface / Projector
    gs_set_viewport(0, 0, width, height);
    gs_ortho(0.0f, static_cast<float>(width), 0.0f, static_cast<float>(height), -100.0f, 100.0f);

    // 2. Render Upper Zone (Frames) onto the Output Surface
    auto frames = canvas->GetFrames();
    if (frames.empty()) {
        // If no frames, draw composite directly
        gs_effect_t* defaultEffect = obs_get_base_effect(OBS_EFFECT_DEFAULT);
        if (defaultEffect) {
            while (gs_effect_loop(defaultEffect, "Draw")) {
                obs_source_draw(inputTex, 0, 0, width, height, false);
            }
        }
        return;
    }

    for (auto* frame : frames) {
        if (!frame || !frame->visible) continue;

        // Bounding box of Frame in Input Space: [frame->input.x, y, w, h]
        float inX = frame->input.x;
        float inY = frame->input.y;
        float inW = frame->input.width;
        float inH = frame->input.height;
        if (inW <= 0.0f || inH <= 0.0f) continue;

        // Normalized UV in input texture
        float u0 = inX / static_cast<float>(width);
        float v0 = inY / static_cast<float>(height);
        float u1 = (inX + inW) / static_cast<float>(width);
        float v1 = (inY + inH) / static_cast<float>(height);

        if (frame->output.subdivision > 1) {
            // Render via Grid Subdivision Mesh
            int sub = frame->output.subdivision;
            int count = sub + 1;
            if (static_cast<int>(frame->output.grid_points.size()) != count * count) {
                frame->output.RebuildGridPoints();
            }

            gs_effect_t* effect = s_meshEffect ? s_meshEffect : obs_get_base_effect(OBS_EFFECT_DEFAULT);
            if (!effect) continue;

            gs_eparam_t* imageParam = gs_effect_get_param_by_name(effect, "image");
            gs_eparam_t* opParam = gs_effect_get_param_by_name(effect, "opacity");
            if (imageParam) gs_effect_set_texture(imageParam, inputTex);
            if (opParam) gs_effect_set_float(opParam, frame->input.opacity);

            while (gs_effect_loop(effect, "Draw")) {
                gs_render_start(true);
                for (int r = 0; r < sub; ++r) {
                    float rowV0 = v0 + (v1 - v0) * (static_cast<float>(r) / static_cast<float>(sub));
                    float rowV1 = v0 + (v1 - v0) * (static_cast<float>(r + 1) / static_cast<float>(sub));

                    for (int c = 0; c < sub; ++c) {
                        float colU0 = u0 + (u1 - u0) * (static_cast<float>(c) / static_cast<float>(sub));
                        float colU1 = u0 + (u1 - u0) * (static_cast<float>(c + 1) / static_cast<float>(sub));

                        // 4 grid points of this cell
                        const Point2D& pTL = frame->output.grid_points[r * count + c];
                        const Point2D& pTR = frame->output.grid_points[r * count + (c + 1)];
                        const Point2D& pBL = frame->output.grid_points[(r + 1) * count + c];
                        const Point2D& pBR = frame->output.grid_points[(r + 1) * count + (c + 1)];

                        // Tri 1: TL -> TR -> BL
                        gs_texcoord(colU0, rowV0, 0); gs_vertex2f(pTL.x, pTL.y);
                        gs_texcoord(colU1, rowV0, 0); gs_vertex2f(pTR.x, pTR.y);
                        gs_texcoord(colU0, rowV1, 0); gs_vertex2f(pBL.x, pBL.y);

                        // Tri 2: TR -> BR -> BL
                        gs_texcoord(colU1, rowV0, 0); gs_vertex2f(pTR.x, pTR.y);
                        gs_texcoord(colU1, rowV1, 0); gs_vertex2f(pBR.x, pBR.y);
                        gs_texcoord(colU0, rowV1, 0); gs_vertex2f(pBL.x, pBL.y);
                    }
                }
                gs_render_stop(GS_TRIS);
            }
        } else {
            // Render via True Projective Homography (4 Corners)
            Matrix3x3 invH;
            bool hasHomography = HomographySolver::FindInverseHomography(frame->output.corners, inW, inH, invH);

            if (s_homographyEffect && hasHomography) {
                // Convert to row-major 4x4 matrix for shader param
                matrix4 shaderMat;
                matrix4_identity(&shaderMat);
                shaderMat.x.x = invH.m[0][0]; shaderMat.x.y = invH.m[0][1]; shaderMat.x.z = invH.m[0][2];
                shaderMat.y.x = invH.m[1][0]; shaderMat.y.y = invH.m[1][1]; shaderMat.y.z = invH.m[1][2];
                shaderMat.z.x = invH.m[2][0]; shaderMat.z.y = invH.m[2][1]; shaderMat.z.z = invH.m[2][2];

                // Bounding rect enclosing the 4 corners
                float minX = frame->output.corners[0].x;
                float maxX = minX;
                float minY = frame->output.corners[0].y;
                float maxY = minY;
                for (int i = 1; i < 4; ++i) {
                    minX = std::min(minX, frame->output.corners[i].x);
                    maxX = std::max(maxX, frame->output.corners[i].x);
                    minY = std::min(minY, frame->output.corners[i].y);
                    maxY = std::max(maxY, frame->output.corners[i].y);
                }

                gs_eparam_t* imageParam = gs_effect_get_param_by_name(s_homographyEffect, "image");
                gs_eparam_t* matParam = gs_effect_get_param_by_name(s_homographyEffect, "inv_homography");
                gs_eparam_t* uvParam = gs_effect_get_param_by_name(s_homographyEffect, "uv_bounds");
                gs_eparam_t* opParam = gs_effect_get_param_by_name(s_homographyEffect, "opacity");

                vec4 uvBounds;
                vec4_set(&uvBounds, u0, v0, u1, v1);

                gs_effect_set_texture(imageParam, inputTex);
                gs_effect_set_matrix4(matParam, &shaderMat);
                if (uvParam) gs_effect_set_vec4(uvParam, &uvBounds);
                gs_effect_set_float(opParam, frame->input.opacity);

                while (gs_effect_loop(s_homographyEffect, "Draw")) {
                    gs_render_start(true);
                    // Draw enclosing destination bounding box
                    gs_texcoord(u0, v0, 0); gs_vertex2f(minX, minY);
                    gs_texcoord(u1, v0, 0); gs_vertex2f(maxX, minY);
                    gs_texcoord(u0, v1, 0); gs_vertex2f(minX, maxY);

                    gs_texcoord(u1, v0, 0); gs_vertex2f(maxX, minY);
                    gs_texcoord(u1, v1, 0); gs_vertex2f(maxX, maxY);
                    gs_texcoord(u0, v1, 0); gs_vertex2f(minX, maxY);
                    gs_render_stop(GS_TRIS);
                }
            } else {
                // Reliable Fallback: Render 2 triangles using standard OBS effect
                gs_effect_t* defaultEffect = obs_get_base_effect(OBS_EFFECT_DEFAULT);
                if (defaultEffect) {
                    gs_eparam_t* imageParam = gs_effect_get_param_by_name(defaultEffect, "image");
                    if (imageParam) gs_effect_set_texture(imageParam, inputTex);

                    while (gs_effect_loop(defaultEffect, "Draw")) {
                        gs_render_start(true);
                        // Tri 1: TL (0) -> TR (1) -> BL (3)
                        gs_texcoord(u0, v0, 0); gs_vertex2f(frame->output.corners[0].x, frame->output.corners[0].y);
                        gs_texcoord(u1, v0, 0); gs_vertex2f(frame->output.corners[1].x, frame->output.corners[1].y);
                        gs_texcoord(u0, v1, 0); gs_vertex2f(frame->output.corners[3].x, frame->output.corners[3].y);

                        // Tri 2: TR (1) -> BR (2) -> BL (3)
                        gs_texcoord(u1, v0, 0); gs_vertex2f(frame->output.corners[1].x, frame->output.corners[1].y);
                        gs_texcoord(u1, v1, 0); gs_vertex2f(frame->output.corners[2].x, frame->output.corners[2].y);
                        gs_texcoord(u0, v1, 0); gs_vertex2f(frame->output.corners[3].x, frame->output.corners[3].y);
                        gs_render_stop(GS_TRIS);
                    }
                }
            }
        }
    }
}

} // namespace AeriaDisplay
