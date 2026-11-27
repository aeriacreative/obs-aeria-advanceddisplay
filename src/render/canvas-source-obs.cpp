#include "canvas-source-obs.hpp"
#include "core/display-model.hpp"
#include "homography-solver.hpp"
#include <graphics/vec4.h>
#include <graphics/matrix4.h>
#include <obs-frontend-api.h>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <mutex>
#include <algorithm>
#include <cmath>

namespace AeriaDisplay {

namespace {
    static gs_effect_t* s_homographyEffect = nullptr;
    static gs_effect_t* s_meshEffect = nullptr;
    static gs_texrender_t* s_fallbackTexRender = nullptr;
    static gs_texrender_t* s_previewTexRender = nullptr;
    static gs_texrender_t* s_cropTexRender[4] = {nullptr, nullptr, nullptr, nullptr};
    static std::unordered_map<std::string, obs_source_t*> s_canvasSourceMap;
    static std::mutex s_sourceMapMutex;
    static thread_local int s_renderDepth = 0;

    static const char* kHomographyShaderSource = R"(
uniform float4x4 ViewProj;
uniform texture2d image;
uniform float4 hom_row0;
uniform float4 hom_row1;
uniform float4 hom_row2;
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
	float u_prime = dot(hom_row0.xyz, h_in);
	float v_prime = dot(hom_row1.xyz, h_in);
	float w_prime = dot(hom_row2.xyz, h_in);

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

	if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) {
		return float4(0.0, 0.0, 0.0, 0.0);
	}

	float4 color = image.Sample(textureSampler, uv);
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
	if (v_in.uv.x < 0.0 || v_in.uv.x > 1.0 || v_in.uv.y < 0.0 || v_in.uv.y > 1.0) {
		return float4(0.0, 0.0, 0.0, 0.0);
	}
	float4 color = image.Sample(textureSampler, v_in.uv);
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
        gs_texrender_t* input_texrender = nullptr;
        bool is_showing = false;
        bool is_active = false;
        std::mutex refs_mutex;
        std::unordered_map<std::string, obs_source_t*> active_input_sources;
    };

    void LoadShaders() {
        if (!s_homographyEffect) {
            char* errStr = nullptr;
            char* shaderPath = obs_module_file("shaders/homography_warp.effect");
            if (shaderPath) {
                s_homographyEffect = gs_effect_create_from_file(shaderPath, &errStr);
                if (!s_homographyEffect && errStr) {
                    blog(LOG_ERROR, "[aeria-advanceddisplay] Failed to compile homography_warp.effect: %s", errStr);
                }
                bfree(errStr);
                errStr = nullptr;
                bfree(shaderPath);
            }
            if (!s_homographyEffect) {
                s_homographyEffect = gs_effect_create(kHomographyShaderSource, "embedded_homography", &errStr);
                if (!s_homographyEffect && errStr) {
                    blog(LOG_ERROR, "[aeria-advanceddisplay] Failed to compile embedded homography shader: %s", errStr);
                }
                bfree(errStr);
            }
        }
        if (!s_meshEffect) {
            char* errStr = nullptr;
            char* shaderPath = obs_module_file("shaders/mesh_warp.effect");
            if (shaderPath) {
                s_meshEffect = gs_effect_create_from_file(shaderPath, &errStr);
                if (!s_meshEffect && errStr) {
                    blog(LOG_ERROR, "[aeria-advanceddisplay] Failed to compile mesh_warp.effect: %s", errStr);
                }
                bfree(errStr);
                errStr = nullptr;
                bfree(shaderPath);
            }
            if (!s_meshEffect) {
                s_meshEffect = gs_effect_create(kMeshShaderSource, "embedded_mesh", &errStr);
                if (!s_meshEffect && errStr) {
                    blog(LOG_ERROR, "[aeria-advanceddisplay] Failed to compile embedded mesh shader: %s", errStr);
                }
                bfree(errStr);
            }
        }
    }

    void CollectDesiredInputSourceNames(const std::string& canvasId,
                                        std::unordered_set<std::string>& outNames,
                                        std::unordered_set<std::string>& visitedCanvases) {
        if (visitedCanvases.count(canvasId)) return;
        visitedCanvases.insert(canvasId);

        VirtualCanvas canvasCopy;
        if (!DisplayModel::Instance().GetCanvasSnapshot(canvasId, canvasCopy)) {
            return;
        }

        for (const auto& s : canvasCopy.sources) {
            if (IsFrameType(s.type) || s.target_name.empty()) continue;
            if (s.type == SourceType::Scene || s.type == SourceType::ObsSource) {
                outNames.insert(s.target_name);
            } else if (s.type == SourceType::Canvas) {
                CollectDesiredInputSourceNames(s.target_name, outNames, visitedCanvases);
            }
        }
    }

    void ReleaseContextInputRefs(CanvasSourceContext* ctx) {
        if (!ctx) return;
        std::lock_guard<std::mutex> lock(ctx->refs_mutex);
        for (auto& kv : ctx->active_input_sources) {
            if (kv.second) {
                obs_source_dec_showing(kv.second);
                obs_source_dec_active(kv.second);
                obs_source_release(kv.second);
            }
        }
        ctx->active_input_sources.clear();
    }

    void SyncContextInputRefs(CanvasSourceContext* ctx) {
        if (!ctx) return;
        if (!ctx->is_showing && !ctx->is_active) {
            ReleaseContextInputRefs(ctx);
            return;
        }

        std::unordered_set<std::string> desiredNames;
        std::unordered_set<std::string> visitedCanvases;
        CollectDesiredInputSourceNames(ctx->canvas_id, desiredNames, visitedCanvases);

        std::lock_guard<std::mutex> lock(ctx->refs_mutex);

        // 1. Release sources no longer present
        for (auto it = ctx->active_input_sources.begin(); it != ctx->active_input_sources.end(); ) {
            if (desiredNames.find(it->first) == desiredNames.end()) {
                if (it->second) {
                    obs_source_dec_showing(it->second);
                    obs_source_dec_active(it->second);
                    obs_source_release(it->second);
                }
                it = ctx->active_input_sources.erase(it);
            } else {
                ++it;
            }
        }

        // 2. Acquire and activate newly added sources
        for (const auto& name : desiredNames) {
            if (ctx->active_input_sources.find(name) == ctx->active_input_sources.end()) {
                obs_source_t* s = obs_get_source_by_name(name.c_str());
                if (s) {
                    obs_source_inc_showing(s);
                    obs_source_inc_active(s);
                    ctx->active_input_sources[name] = s;
                }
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
            ReleaseContextInputRefs(ctx);
            if (ctx->input_texrender) {
                obs_enter_graphics();
                gs_texrender_destroy(ctx->input_texrender);
                ctx->input_texrender = nullptr;
                obs_leave_graphics();
            }
            {
                std::lock_guard<std::mutex> lock(s_sourceMapMutex);
                auto it = s_canvasSourceMap.find(ctx->canvas_id);
                if (it != s_canvasSourceMap.end() && it->second == ctx->source) {
                    s_canvasSourceMap.erase(it);
                }
            }
            delete ctx;
        }
    }

    void CanvasSourceActivate(void* data) {
        auto* ctx = static_cast<CanvasSourceContext*>(data);
        if (!ctx) return;
        ctx->is_active = true;
        SyncContextInputRefs(ctx);
    }

    void CanvasSourceDeactivate(void* data) {
        auto* ctx = static_cast<CanvasSourceContext*>(data);
        if (!ctx) return;
        ctx->is_active = false;
        SyncContextInputRefs(ctx);
    }

    void CanvasSourceShow(void* data) {
        auto* ctx = static_cast<CanvasSourceContext*>(data);
        if (!ctx) return;
        ctx->is_showing = true;
        SyncContextInputRefs(ctx);
    }

    void CanvasSourceHide(void* data) {
        auto* ctx = static_cast<CanvasSourceContext*>(data);
        if (!ctx) return;
        ctx->is_showing = false;
        SyncContextInputRefs(ctx);
    }

    void CanvasSourceVideoTick(void* data, float) {
        auto* ctx = static_cast<CanvasSourceContext*>(data);
        if (!ctx) return;
        if (ctx->is_showing || ctx->is_active) {
            SyncContextInputRefs(ctx);
        }
    }

    uint32_t CanvasSourceGetWidth(void* data) {
        auto* ctx = static_cast<CanvasSourceContext*>(data);
        if (ctx) {
            VirtualCanvas vc;
            if (DisplayModel::Instance().GetCanvasSnapshot(ctx->canvas_id, vc)) {
                return vc.width;
            }
        }
        return 1920;
    }

    uint32_t CanvasSourceGetHeight(void* data) {
        auto* ctx = static_cast<CanvasSourceContext*>(data);
        if (ctx) {
            VirtualCanvas vc;
            if (DisplayModel::Instance().GetCanvasSnapshot(ctx->canvas_id, vc)) {
                return vc.height;
            }
        }
        return 1080;
    }

    void RenderInputSourceLayer(const CanvasSource& src, const std::string& ownerCanvasId) {
        if (!src.visible) return;

        obs_source_t* targetSource = nullptr;
        bool shouldRelease = false;

        switch (src.type) {
        case SourceType::ProgramOut:
            targetSource = obs_get_output_source(0);
            if (!targetSource) {
                targetSource = obs_frontend_get_current_scene();
            }
            shouldRelease = true;
            break;
        case SourceType::Scene:
        case SourceType::ObsSource:
            if (!src.target_name.empty()) {
                targetSource = obs_get_source_by_name(src.target_name.c_str());
                shouldRelease = true;
            }
            break;
        case SourceType::Canvas:
            if (!src.target_name.empty() && src.target_name != ownerCanvasId && s_renderDepth < 4) {
                VirtualCanvas subCanvas;
                if (DisplayModel::Instance().GetCanvasSnapshot(src.target_name, subCanvas)) {
                    obs_source_t* canvasSrc = CanvasSourceObs::GetOrCreateSourceForCanvas(subCanvas.id, subCanvas.name);
                    if (canvasSrc) {
                        targetSource = obs_source_get_ref(canvasSrc);
                        shouldRelease = true;
                    }
                }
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
            float cropL = std::clamp(src.input.crop_left, 0.0f, static_cast<float>(srcW) - 1.0f);
            float cropT = std::clamp(src.input.crop_top, 0.0f, static_cast<float>(srcH) - 1.0f);
            float cropR = std::clamp(src.input.crop_right, 0.0f, static_cast<float>(srcW) - cropL - 1.0f);
            float cropB = std::clamp(src.input.crop_bottom, 0.0f, static_cast<float>(srcH) - cropT - 1.0f);
            float croppedW = std::max(1.0f, static_cast<float>(srcW) - cropL - cropR);
            float croppedH = std::max(1.0f, static_cast<float>(srcH) - cropT - cropB);
            bool hasCrop = (cropL > 0.01f || cropT > 0.01f || cropR > 0.01f || cropB > 0.01f);

            gs_texture_t* croppedTex = nullptr;
            uint32_t cropTexW = std::max(1u, static_cast<uint32_t>(std::round(croppedW)));
            uint32_t cropTexH = std::max(1u, static_cast<uint32_t>(std::round(croppedH)));

            if (hasCrop) {
                int depthIdx = std::clamp(s_renderDepth, 0, 3);
                if (!s_cropTexRender[depthIdx]) {
                    s_cropTexRender[depthIdx] = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
                }
                gs_texrender_t* cropTR = s_cropTexRender[depthIdx];
                if (cropTR) {
                    gs_texrender_reset(cropTR);
                    if (gs_texrender_begin(cropTR, cropTexW, cropTexH)) {
                        vec4 zero;
                        vec4_set(&zero, 0.0f, 0.0f, 0.0f, 0.0f);
                        gs_clear(GS_CLEAR_COLOR, &zero, 0.0f, 0);
                        gs_ortho(cropL, cropL + croppedW, cropT, cropT + croppedH, -100.0f, 100.0f);
                        gs_blend_state_push();
                        gs_reset_blend_state();
                        obs_source_video_render(targetSource);
                        gs_blend_state_pop();
                        gs_texrender_end(cropTR);
                        croppedTex = gs_texrender_get_texture(cropTR);
                    }
                }
            }

            gs_matrix_push();

            // Position and center-based rotation + flip matching InteractiveViewport
            gs_matrix_translate3f(src.input.x, src.input.y, 0.0f);
            gs_matrix_translate3f(src.input.width * 0.5f, src.input.height * 0.5f, 0.0f);
            if (std::fabs(src.input.rotation) > 0.01f) {
                gs_matrix_rotaa4f(0.0f, 0.0f, 1.0f, RAD(src.input.rotation));
            }
            if (src.input.flip_h || src.input.flip_v) {
                gs_matrix_scale3f(src.input.flip_h ? -1.0f : 1.0f, src.input.flip_v ? -1.0f : 1.0f, 1.0f);
            }
            gs_matrix_translate3f(-src.input.width * 0.5f, -src.input.height * 0.5f, 0.0f);

            if (croppedTex) {
                float scaleX = src.input.width / static_cast<float>(cropTexW);
                float scaleY = src.input.height / static_cast<float>(cropTexH);
                gs_matrix_scale3f(scaleX, scaleY, 1.0f);
                gs_effect_t* defaultEffect = obs_get_base_effect(OBS_EFFECT_DEFAULT);
                if (defaultEffect) {
                    gs_blend_state_push();
                    gs_blend_function_separate(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA, GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
                    gs_eparam_t* imageParam = gs_effect_get_param_by_name(defaultEffect, "image");
                    if (imageParam) gs_effect_set_texture(imageParam, croppedTex);
                    while (gs_effect_loop(defaultEffect, "Draw")) {
                        gs_draw_sprite(croppedTex, 0, cropTexW, cropTexH);
                    }
                    gs_blend_state_pop();
                }
            } else {
                float scaleX = src.input.width / static_cast<float>(srcW);
                float scaleY = src.input.height / static_cast<float>(srcH);
                gs_matrix_scale3f(scaleX, scaleY, 1.0f);
                obs_source_video_render(targetSource);
            }

            gs_matrix_pop();
        }

        if (shouldRelease) {
            obs_source_release(targetSource);
        }
    }

    void RenderCanvasWithTexRender(VirtualCanvas& canvas, uint32_t width, uint32_t height, gs_texrender_t* texrender) {
        if (width == 0 || height == 0 || !texrender) return;
        if (s_renderDepth >= 4) return;

        ++s_renderDepth;
        LoadShaders();

        // 1. Offscreen Render Target for Input Composition
        // CRITICAL: Must reset rendered flag every frame so gs_texrender_begin renders live video!
        gs_texrender_reset(texrender);

        if (gs_texrender_begin(texrender, width, height)) {
            vec4 clearColor;
            vec4_set(&clearColor, 0.0f, 0.0f, 0.0f, 0.0f);
            gs_clear(GS_CLEAR_COLOR, &clearColor, 0.0f, 0);

            gs_ortho(0.0f, static_cast<float>(width), 0.0f, static_cast<float>(height), -100.0f, 100.0f);

            gs_blend_state_push();
            gs_reset_blend_state();

            // Render Lower Zone (Input Sources) from bottom to top
            auto inputSources = canvas.GetInputSources();
            for (auto* src : inputSources) {
                if (src) RenderInputSourceLayer(*src, canvas.id);
            }

            gs_blend_state_pop();
            gs_texrender_end(texrender);
        }

        gs_texture_t* inputTex = gs_texrender_get_texture(texrender);
        if (!inputTex) {
            --s_renderDepth;
            return;
        }

        // Note: gs_texrender_end already restored caller's viewport and projection matrix
        // (essential for OBS Windowed Projector scaling and monitor aspect letterboxing!)

        gs_blend_state_push();
        gs_blend_function_separate(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA, GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);

        // 2. Render Upper Zone (Frames) onto the Output Surface
        auto frames = canvas.GetFrames();
        if (frames.empty()) {
            // If no frames, draw composite directly
            gs_effect_t* defaultEffect = obs_get_base_effect(OBS_EFFECT_DEFAULT);
            if (defaultEffect) {
                gs_eparam_t* imageParam = gs_effect_get_param_by_name(defaultEffect, "image");
                if (imageParam) gs_effect_set_texture(imageParam, inputTex);
                while (gs_effect_loop(defaultEffect, "Draw")) {
                    gs_draw_sprite(inputTex, 0, width, height);
                }
            }
            gs_blend_state_pop();
            --s_renderDepth;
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
                    constexpr int kMicroSteps = 6;
                    for (int r = 0; r < sub; ++r) {
                        float rowV0 = v0 + (v1 - v0) * (static_cast<float>(r) / static_cast<float>(sub));
                        float rowV1 = v0 + (v1 - v0) * (static_cast<float>(r + 1) / static_cast<float>(sub));

                        for (int c = 0; c < sub; ++c) {
                            float colU0 = u0 + (u1 - u0) * (static_cast<float>(c) / static_cast<float>(sub));
                            float colU1 = u0 + (u1 - u0) * (static_cast<float>(c + 1) / static_cast<float>(sub));

                            const Point2D& pTL = frame->output.grid_points[r * count + c];
                            const Point2D& pTR = frame->output.grid_points[r * count + (c + 1)];
                            const Point2D& pBL = frame->output.grid_points[(r + 1) * count + c];
                            const Point2D& pBR = frame->output.grid_points[(r + 1) * count + (c + 1)];

                            auto bilerpPt = [&](float lu, float lv) -> Point2D {
                                float tx = pTL.x * (1.0f - lu) + pTR.x * lu;
                                float ty = pTL.y * (1.0f - lu) + pTR.y * lu;
                                float bx = pBL.x * (1.0f - lu) + pBR.x * lu;
                                float by = pBL.y * (1.0f - lu) + pBR.y * lu;
                                return Point2D(tx * (1.0f - lv) + bx * lv, ty * (1.0f - lv) + by * lv);
                            };

                            for (int mr = 0; mr < kMicroSteps; ++mr) {
                                float mv0 = static_cast<float>(mr) / static_cast<float>(kMicroSteps);
                                float mv1 = static_cast<float>(mr + 1) / static_cast<float>(kMicroSteps);
                                float uvV0 = rowV0 + (rowV1 - rowV0) * mv0;
                                float uvV1 = rowV0 + (rowV1 - rowV0) * mv1;

                                for (int mc = 0; mc < kMicroSteps; ++mc) {
                                    float mu0 = static_cast<float>(mc) / static_cast<float>(kMicroSteps);
                                    float mu1 = static_cast<float>(mc + 1) / static_cast<float>(kMicroSteps);
                                    float uvU0 = colU0 + (colU1 - colU0) * mu0;
                                    float uvU1 = colU0 + (colU1 - colU0) * mu1;

                                    Point2D qTL = bilerpPt(mu0, mv0);
                                    Point2D qTR = bilerpPt(mu1, mv0);
                                    Point2D qBL = bilerpPt(mu0, mv1);
                                    Point2D qBR = bilerpPt(mu1, mv1);

                                    gs_texcoord(uvU0, uvV0, 0); gs_vertex2f(qTL.x, qTL.y);
                                    gs_texcoord(uvU1, uvV0, 0); gs_vertex2f(qTR.x, qTR.y);
                                    gs_texcoord(uvU0, uvV1, 0); gs_vertex2f(qBL.x, qBL.y);

                                    gs_texcoord(uvU1, uvV0, 0); gs_vertex2f(qTR.x, qTR.y);
                                    gs_texcoord(uvU1, uvV1, 0); gs_vertex2f(qBR.x, qBR.y);
                                    gs_texcoord(uvU0, uvV1, 0); gs_vertex2f(qBL.x, qBL.y);
                                }
                            }
                        }
                    }
                    gs_render_stop(GS_TRIS);
                }
            } else {
                // Render via True Projective Homography (4 Corners)
                Matrix3x3 invH;
                bool hasHomography = HomographySolver::FindInverseHomography(frame->output.corners, inW, inH, invH);

                if (s_homographyEffect && hasHomography) {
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
                    gs_eparam_t* r0Param = gs_effect_get_param_by_name(s_homographyEffect, "hom_row0");
                    gs_eparam_t* r1Param = gs_effect_get_param_by_name(s_homographyEffect, "hom_row1");
                    gs_eparam_t* r2Param = gs_effect_get_param_by_name(s_homographyEffect, "hom_row2");
                    gs_eparam_t* uvParam = gs_effect_get_param_by_name(s_homographyEffect, "uv_bounds");
                    gs_eparam_t* opParam = gs_effect_get_param_by_name(s_homographyEffect, "opacity");

                    vec4 row0, row1, row2, uvBounds;
                    vec4_set(&row0, invH.m[0][0], invH.m[0][1], invH.m[0][2], 0.0f);
                    vec4_set(&row1, invH.m[1][0], invH.m[1][1], invH.m[1][2], 0.0f);
                    vec4_set(&row2, invH.m[2][0], invH.m[2][1], invH.m[2][2], 0.0f);
                    vec4_set(&uvBounds, u0, v0, u1, v1);

                    if (imageParam) gs_effect_set_texture(imageParam, inputTex);
                    if (r0Param) gs_effect_set_vec4(r0Param, &row0);
                    if (r1Param) gs_effect_set_vec4(r1Param, &row1);
                    if (r2Param) gs_effect_set_vec4(r2Param, &row2);
                    if (uvParam) gs_effect_set_vec4(uvParam, &uvBounds);
                    if (opParam) gs_effect_set_float(opParam, frame->input.opacity);

                    while (gs_effect_loop(s_homographyEffect, "Draw")) {
                        gs_render_start(true);
                        gs_texcoord(u0, v0, 0); gs_vertex2f(minX, minY);
                        gs_texcoord(u1, v0, 0); gs_vertex2f(maxX, minY);
                        gs_texcoord(u0, v1, 0); gs_vertex2f(minX, maxY);

                        gs_texcoord(u1, v0, 0); gs_vertex2f(maxX, minY);
                        gs_texcoord(u1, v1, 0); gs_vertex2f(maxX, maxY);
                        gs_texcoord(u0, v1, 0); gs_vertex2f(minX, maxY);
                        gs_render_stop(GS_TRIS);
                    }
                } else {
                    gs_effect_t* defaultEffect = obs_get_base_effect(OBS_EFFECT_DEFAULT);
                    if (defaultEffect) {
                        gs_eparam_t* imageParam = gs_effect_get_param_by_name(defaultEffect, "image");
                        if (imageParam) gs_effect_set_texture(imageParam, inputTex);

                        while (gs_effect_loop(defaultEffect, "Draw")) {
                            gs_render_start(true);
                            gs_texcoord(u0, v0, 0); gs_vertex2f(frame->output.corners[0].x, frame->output.corners[0].y);
                            gs_texcoord(u1, v0, 0); gs_vertex2f(frame->output.corners[1].x, frame->output.corners[1].y);
                            gs_texcoord(u0, v1, 0); gs_vertex2f(frame->output.corners[3].x, frame->output.corners[3].y);

                            gs_texcoord(u1, v0, 0); gs_vertex2f(frame->output.corners[1].x, frame->output.corners[1].y);
                            gs_texcoord(u1, v1, 0); gs_vertex2f(frame->output.corners[2].x, frame->output.corners[2].y);
                            gs_texcoord(u0, v1, 0); gs_vertex2f(frame->output.corners[3].x, frame->output.corners[3].y);
                            gs_render_stop(GS_TRIS);
                        }
                    }
                }
            }
        }

        gs_blend_state_pop();
        --s_renderDepth;
    }

    void CanvasSourceVideoRender(void* data, gs_effect_t*) {
        auto* ctx = static_cast<CanvasSourceContext*>(data);
        if (!ctx) return;

        VirtualCanvas canvas;
        if (!DisplayModel::Instance().GetCanvasSnapshot(ctx->canvas_id, canvas)) {
            return;
        }

        if (!ctx->input_texrender) {
            ctx->input_texrender = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
        }
        RenderCanvasWithTexRender(canvas, canvas.width, canvas.height, ctx->input_texrender);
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
    s_canvasSourceInfo.video_tick = CanvasSourceVideoTick;
    s_canvasSourceInfo.video_render = CanvasSourceVideoRender;
    s_canvasSourceInfo.activate = CanvasSourceActivate;
    s_canvasSourceInfo.deactivate = CanvasSourceDeactivate;
    s_canvasSourceInfo.show = CanvasSourceShow;
    s_canvasSourceInfo.hide = CanvasSourceHide;

    obs_register_source(&s_canvasSourceInfo);
}

void CanvasSourceObs::Shutdown() {
    std::vector<obs_source_t*> toRemove;
    {
        std::lock_guard<std::mutex> lock(s_sourceMapMutex);
        for (auto& kv : s_canvasSourceMap) {
            if (kv.second) {
                toRemove.push_back(kv.second);
            }
        }
        s_canvasSourceMap.clear();
    }

    for (auto* src : toRemove) {
        obs_source_remove(src);
        obs_source_release(src);
    }

    obs_enter_graphics();
    for (int i = 0; i < 4; ++i) {
        if (s_cropTexRender[i]) {
            gs_texrender_destroy(s_cropTexRender[i]);
            s_cropTexRender[i] = nullptr;
        }
    }
    if (s_previewTexRender) {
        gs_texrender_destroy(s_previewTexRender);
        s_previewTexRender = nullptr;
    }
    if (s_fallbackTexRender) {
        gs_texrender_destroy(s_fallbackTexRender);
        s_fallbackTexRender = nullptr;
    }
    if (s_homographyEffect) {
        gs_effect_destroy(s_homographyEffect);
        s_homographyEffect = nullptr;
    }
    if (s_meshEffect) {
        gs_effect_destroy(s_meshEffect);
        s_meshEffect = nullptr;
    }
    obs_leave_graphics();
}

obs_source_t* CanvasSourceObs::GetOrCreateSourceForCanvas(const std::string& canvasId, const std::string& canvasName) {
    std::string desiredName = "Advanced Display - " + canvasName;
    {
        std::lock_guard<std::mutex> lock(s_sourceMapMutex);
        auto it = s_canvasSourceMap.find(canvasId);
        if (it != s_canvasSourceMap.end() && it->second) {
            const char* curName = obs_source_get_name(it->second);
            if (!curName || desiredName != curName) {
                obs_source_set_name(it->second, desiredName.c_str());
            }
            return it->second;
        }
    }

    obs_data_t* settings = obs_data_create();
    obs_data_set_string(settings, "canvas_id", canvasId.c_str());

    obs_source_t* src = obs_source_create("aeria_advanceddisplay_canvas_source", desiredName.c_str(), settings, nullptr);
    obs_data_release(settings);

    if (src) {
        std::lock_guard<std::mutex> lock(s_sourceMapMutex);
        s_canvasSourceMap[canvasId] = src;
    }
    return src;
}

void CanvasSourceObs::DestroySourceForCanvas(const std::string& canvasId) {
    obs_source_t* src = nullptr;
    {
        std::lock_guard<std::mutex> lock(s_sourceMapMutex);
        auto it = s_canvasSourceMap.find(canvasId);
        if (it != s_canvasSourceMap.end()) {
            src = it->second;
            s_canvasSourceMap.erase(it);
        }
    }
    if (src) {
        obs_source_remove(src);
        obs_source_release(src);
    }
}

void CanvasSourceObs::RenderCanvas(const std::string& canvasId, uint32_t width, uint32_t height) {
    VirtualCanvas canvas;
    if (!DisplayModel::Instance().GetCanvasSnapshot(canvasId, canvas)) {
        return;
    }

    if (!s_fallbackTexRender) {
        s_fallbackTexRender = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
    }
    RenderCanvasWithTexRender(canvas, width, height, s_fallbackTexRender);
}

void CanvasSourceObs::RenderCanvasInputPreview(const std::string& canvasId) {
    VirtualCanvas canvas;
    if (!DisplayModel::Instance().GetCanvasSnapshot(canvasId, canvas)) {
        return;
    }
    if (s_renderDepth >= 4) return;
    ++s_renderDepth;

    gs_blend_state_push();
    gs_reset_blend_state();

    auto inputSources = canvas.GetInputSources();
    for (auto* src : inputSources) {
        if (src) {
            RenderInputSourceLayer(*src, canvas.id);
        }
    }

    gs_blend_state_pop();
    --s_renderDepth;
}

void CanvasSourceObs::RenderCanvasOutputPreview(const std::string& canvasId, uint32_t width, uint32_t height) {
    VirtualCanvas canvas;
    if (!DisplayModel::Instance().GetCanvasSnapshot(canvasId, canvas)) {
        return;
    }

    if (!s_previewTexRender) {
        s_previewTexRender = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
    }
    RenderCanvasWithTexRender(canvas, width, height, s_previewTexRender);
}

} // namespace AeriaDisplay
