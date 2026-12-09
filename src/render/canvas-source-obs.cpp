#include "canvas-source-obs.hpp"
#include "core/display-model.hpp"
#include "homography-solver.hpp"
#include <graphics/vec2.h>
#include <graphics/vec4.h>
#include <graphics/matrix4.h>
#include <obs-frontend-api.h>
#include <QImage>
#include <QPainter>
#include <QFont>
#include <QFontMetrics>
#include <QString>
#include <QStringList>
#include <QColor>
#include <QPointF>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <mutex>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

namespace AeriaDisplay {

namespace {
    struct CanvasSourceContext;

    constexpr int kMaxRenderDepth = 8;

    static gs_effect_t* s_homographyEffect = nullptr;
    static gs_effect_t* s_meshEffect = nullptr;
    static gs_effect_t* s_outputMaskEffect = nullptr;
    static gs_texrender_t* s_fallbackTexRender = nullptr;
    static gs_texrender_t* s_previewTexRender = nullptr;
    static gs_texrender_t* s_cropTexRender[kMaxRenderDepth] = {};
    static gs_texrender_t* s_outputCompositeTexRender[kMaxRenderDepth] = {};
    static gs_texrender_t* s_outputMaskTexRender[kMaxRenderDepth] = {};
    static std::unordered_map<std::string, obs_source_t*> s_canvasSourceMap;
    static std::unordered_map<obs_source_t*, std::string> s_sourceToCanvasId;
    static std::mutex s_sourceMapMutex;
    static std::mutex s_cycleLogMutex;
    static std::unordered_set<std::string> s_loggedCycles;

    static thread_local int s_renderDepth = 0;
    static thread_local std::unordered_set<std::string> t_activeCanvasIds;
    static thread_local std::unordered_set<obs_source_t*> t_activeRenderSources;
    static thread_local std::unordered_set<gs_texrender_t*> t_activeTexRenders;
    static thread_local std::unordered_set<CanvasSourceContext*> t_syncingContexts;

    static const char* kHomographyShaderSource = R"(
uniform float4x4 ViewProj;
uniform texture2d image;
uniform float4 hom_row0;
uniform float4 hom_row1;
uniform float4 hom_row2;
uniform float4 uv_bounds;
uniform float opacity;
uniform float4 mask_rect;
uniform float4 mask_feather; // per-edge: x=left, y=top, z=right, w=bottom
uniform float mask_invert;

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
	float4 mf = max(mask_feather, float4(1e-5, 1e-5, 1e-5, 1e-5));
	float aL = smoothstep(mask_rect.x - mf.x, mask_rect.x + mf.x, uv.x);
	float aR = 1.0 - smoothstep(mask_rect.z - mf.z, mask_rect.z + mf.z, uv.x);
	float aT = smoothstep(mask_rect.y - mf.y, mask_rect.y + mf.y, uv.y);
	float aB = 1.0 - smoothstep(mask_rect.w - mf.w, mask_rect.w + mf.w, uv.y);
	float m = aL * aR * aT * aB;
	if (mask_invert > 0.5) {
		m = 1.0 - m;
	}
	color *= opacity * m;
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
uniform float4 mask_rect;
uniform float4 mask_feather; // per-edge: x=left, y=top, z=right, w=bottom
uniform float mask_invert;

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
	float4 mf = max(mask_feather, float4(1e-5, 1e-5, 1e-5, 1e-5));
	float aL = smoothstep(mask_rect.x - mf.x, mask_rect.x + mf.x, v_in.uv.x);
	float aR = 1.0 - smoothstep(mask_rect.z - mf.z, mask_rect.z + mf.z, v_in.uv.x);
	float aT = smoothstep(mask_rect.y - mf.y, mask_rect.y + mf.y, v_in.uv.y);
	float aB = 1.0 - smoothstep(mask_rect.w - mf.w, mask_rect.w + mf.w, v_in.uv.y);
	float m = aL * aR * aT * aB;
	if (mask_invert > 0.5) {
		m = 1.0 - m;
	}
	color *= opacity * m;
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

    // Fallback (embedded) for data/shaders/output_mask.effect.
    static const char* kOutputMaskShaderSource = R"(
uniform float4x4 ViewProj;
uniform texture2d image;
uniform texture2d mask_tex;
uniform float4 hom_row0;
uniform float4 hom_row1;
uniform float4 hom_row2;
uniform float shape;
uniform float invert;
uniform float feather_u;
uniform float feather_v;
uniform float point_count;
uniform float4 points[64];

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

float RectCoverage(float2 uv)
{
	float2 d = min(uv, 1.0 - uv);
	float2 nd = float2(d.x / max(feather_u, 1e-5),
	                   d.y / max(feather_v, 1e-5));
	float2 od = max(-uv, uv - 1.0);
	float2 nod = float2(od.x / max(feather_u, 1e-5),
	                    od.y / max(feather_v, 1e-5));
	bool inside = (uv.x >= 0.0 && uv.x <= 1.0 && uv.y >= 0.0 && uv.y <= 1.0);
	float dist = inside ? min(nd.x, nd.y) : -max(nod.x, nod.y);
	return smoothstep(-1.0, 1.0, dist);
}

float CircleCoverage(float2 uv)
{
	float f = max((feather_u + feather_v) * 0.5, 1e-5);
	float2 p = (uv - 0.5) * 2.0;
	float r = length(p);
	float dist = (1.0 - r) / (f * 2.0);
	return smoothstep(-1.0, 1.0, dist);
}

float PenCoverage(float2 uv)
{
	int count = int(point_count);
	if (count < 3) return 0.0;
	bool inside = false;
	float minDist = 1e9;
	for (int i = 0; i < 64; ++i) {
		if (i >= count) break;
		int j = (i + 1 < count) ? (i + 1) : 0;
		float2 a = points[i].xy;
		float2 b = points[j].xy;
		bool cond = ((a.y > uv.y) != (b.y > uv.y));
		if (cond) {
			float xCross = (b.x - a.x) * (uv.y - a.y) / (b.y - a.y) + a.x;
			if (uv.x < xCross) inside = !inside;
		}
		float2 ab = b - a;
		float2 ap = uv - a;
		float t = clamp(dot(ap, ab) / max(dot(ab, ab), 1e-9), 0.0, 1.0);
		float2 closest = a + t * ab;
		minDist = min(minDist, length(uv - closest));
	}
	float f = max((feather_u + feather_v) * 0.5, 1e-5);
	float dist = (inside ? minDist : -minDist) / f;
	return smoothstep(-1.0, 1.0, dist);
}

float4 PSMask(VertDataOut v_in) : TARGET
{
	float3 h_in = float3(v_in.screen_pos.x, v_in.screen_pos.y, 1.0);
	float w_prime = dot(hom_row2.xyz, h_in);
	if (abs(w_prime) < 1e-6) {
		return float4(1.0, 1.0, 1.0, 1.0);
	}
	float2 uv = float2(dot(hom_row0.xyz, h_in), dot(hom_row1.xyz, h_in)) / w_prime;
	float cov;
	if (shape < 0.5) {
		cov = RectCoverage(uv);
	} else if (shape < 1.5) {
		cov = CircleCoverage(uv);
	} else {
		cov = PenCoverage(uv);
	}
	if (invert > 0.5) {
		cov = 1.0 - cov;
	}
	return float4(1.0, 1.0, 1.0, cov);
}

float4 PSComposite(VertDataOut v_in) : TARGET
{
	float4 color = image.Sample(textureSampler, v_in.uv);
	float4 mask = mask_tex.Sample(textureSampler, v_in.uv);
	color *= mask.r;
	return color;
}

technique Mask
{
	pass
	{
		vertex_shader = VSDefault(v_in);
		pixel_shader  = PSMask(v_in);
	}
}

technique Composite
{
	pass
	{
		vertex_shader = VSDefault(v_in);
		pixel_shader  = PSComposite(v_in);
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
        if (!s_outputMaskEffect) {
            char* errStr = nullptr;
            char* shaderPath = obs_module_file("shaders/output_mask.effect");
            if (shaderPath) {
                s_outputMaskEffect = gs_effect_create_from_file(shaderPath, &errStr);
                if (!s_outputMaskEffect && errStr) {
                    blog(LOG_ERROR, "[aeria-advanceddisplay] Failed to compile output_mask.effect: %s", errStr);
                }
                bfree(errStr);
                errStr = nullptr;
                bfree(shaderPath);
            }
            if (!s_outputMaskEffect) {
                s_outputMaskEffect = gs_effect_create(kOutputMaskShaderSource, "embedded_output_mask", &errStr);
                if (!s_outputMaskEffect && errStr) {
                    blog(LOG_ERROR, "[aeria-advanceddisplay] Failed to compile embedded output mask shader: %s", errStr);
                }
                bfree(errStr);
            }
        }
    }

    struct ScopedRenderDepth {
        bool entered = false;
        explicit ScopedRenderDepth(int maxDepth) {
            if (s_renderDepth < maxDepth) {
                ++s_renderDepth;
                entered = true;
            }
        }
        ~ScopedRenderDepth() {
            if (entered) {
                --s_renderDepth;
            }
        }
    };

    struct ScopedCanvasGuard {
        std::string id;
        bool inserted = false;
        explicit ScopedCanvasGuard(const std::string& canvasId) : id(canvasId) {
            if (!id.empty() && t_activeCanvasIds.find(id) == t_activeCanvasIds.end()) {
                t_activeCanvasIds.insert(id);
                inserted = true;
            }
        }
        ~ScopedCanvasGuard() {
            if (inserted) {
                t_activeCanvasIds.erase(id);
            }
        }
    };

    struct ScopedSourceGuard {
        obs_source_t* src = nullptr;
        bool inserted = false;
        explicit ScopedSourceGuard(obs_source_t* s) : src(s) {
            if (src && t_activeRenderSources.find(src) == t_activeRenderSources.end()) {
                t_activeRenderSources.insert(src);
                inserted = true;
            }
        }
        ~ScopedSourceGuard() {
            if (inserted) {
                t_activeRenderSources.erase(src);
            }
        }
    };

    struct ScopedTexRenderGuard {
        gs_texrender_t* tr = nullptr;
        bool inserted = false;
        explicit ScopedTexRenderGuard(gs_texrender_t* t) : tr(t) {
            if (tr && t_activeTexRenders.find(tr) == t_activeTexRenders.end()) {
                t_activeTexRenders.insert(tr);
                inserted = true;
            }
        }
        ~ScopedTexRenderGuard() {
            if (inserted) {
                t_activeTexRenders.erase(tr);
            }
        }
    };

    struct ScopedSyncContextGuard {
        CanvasSourceContext* ctx = nullptr;
        bool inserted = false;
        explicit ScopedSyncContextGuard(CanvasSourceContext* c) : ctx(c) {
            if (ctx && t_syncingContexts.find(ctx) == t_syncingContexts.end()) {
                t_syncingContexts.insert(ctx);
                inserted = true;
            }
        }
        ~ScopedSyncContextGuard() {
            if (inserted) {
                t_syncingContexts.erase(ctx);
            }
        }
    };

    std::string LookupCanvasIdForObsSource(obs_source_t* src) {
        if (!src) return {};
        {
            std::lock_guard<std::mutex> lock(s_sourceMapMutex);
            auto it = s_sourceToCanvasId.find(src);
            if (it != s_sourceToCanvasId.end()) {
                return it->second;
            }
        }
        obs_data_t* settings = obs_source_get_settings(src);
        std::string cid;
        if (settings) {
            const char* raw = obs_data_get_string(settings, "canvas_id");
            if (raw) cid = raw;
            obs_data_release(settings);
        }
        return cid;
    }

    bool DoesObsSourceContainBlockedCanvas(obs_source_t* source,
                                           const std::unordered_set<std::string>& blockedCanvasIds,
                                           std::unordered_set<obs_source_t*>& visitedSources,
                                           std::unordered_set<std::string>& visitedCanvases,
                                           bool activeOnly);

    bool DoesCanvasReachBlocked(const std::string& canvasId,
                                const std::unordered_set<std::string>& blockedCanvasIds,
                                std::unordered_set<std::string>& visitedCanvases,
                                std::unordered_set<obs_source_t*>& visitedSources,
                                bool activeOnly) {
        if (canvasId.empty() || blockedCanvasIds.empty()) return false;
        if (blockedCanvasIds.count(canvasId) > 0) return true;
        if (visitedCanvases.count(canvasId) > 0) return false;
        visitedCanvases.insert(canvasId);

        VirtualCanvas vc;
        if (!DisplayModel::Instance().GetCanvasSnapshot(canvasId, vc)) {
            return false;
        }

        for (const auto& s : vc.sources) {
            if (IsFrameType(s.type) || (activeOnly && !s.visible)) continue;
            if (s.type == SourceType::Canvas) {
                if (DoesCanvasReachBlocked(s.target_name, blockedCanvasIds, visitedCanvases, visitedSources, activeOnly)) {
                    return true;
                }
            } else if ((s.type == SourceType::Scene || s.type == SourceType::ObsSource) && !s.target_name.empty()) {
                obs_source_t* child = obs_get_source_by_name(s.target_name.c_str());
                if (child) {
                    bool blocked = DoesObsSourceContainBlockedCanvas(
                        child, blockedCanvasIds, visitedSources, visitedCanvases, activeOnly);
                    obs_source_release(child);
                    if (blocked) return true;
                }
            }
        }
        return false;
    }

    struct DirectEnumChildrenState {
        std::vector<obs_source_t*>* outChildren = nullptr;
    };

    void CollectDirectChildCallback(obs_source_t* /*parent*/, obs_source_t* child, void* param) {
        auto* state = static_cast<DirectEnumChildrenState*>(param);
        if (!state || !state->outChildren || !child) return;
        obs_source_t* ref = obs_source_get_ref(child);
        if (ref) {
            state->outChildren->push_back(ref);
        }
    }

    struct FullTreeCanvasCollector {
        std::unordered_set<obs_source_t*>* visitedSources = nullptr;
        std::vector<std::string>* foundCanvasIds = nullptr;
    };

    void CollectFullTreeCanvasCallback(obs_source_t* /*parent*/, obs_source_t* child, void* param) {
        auto* state = static_cast<FullTreeCanvasCollector*>(param);
        if (!state || !child) return;
        if (state->visitedSources->count(child) > 0) return;
        state->visitedSources->insert(child);

        const char* id = obs_source_get_id(child);
        if (id && std::strcmp(id, "aeria_advanceddisplay_canvas_source") == 0) {
            std::string cid = LookupCanvasIdForObsSource(child);
            if (!cid.empty()) {
                state->foundCanvasIds->push_back(std::move(cid));
            }
        }
    }

    bool DoesObsSourceContainBlockedCanvas(obs_source_t* source,
                                           const std::unordered_set<std::string>& blockedCanvasIds,
                                           std::unordered_set<obs_source_t*>& visitedSources,
                                           std::unordered_set<std::string>& visitedCanvases,
                                           bool activeOnly) {
        if (!source || blockedCanvasIds.empty()) return false;

        if (!activeOnly) {
            std::vector<std::string> foundCanvasIds;
            if (t_activeRenderSources.count(source) > 0) return true;
            if (visitedSources.count(source) == 0) {
                visitedSources.insert(source);
                const char* id = obs_source_get_id(source);
                if (id && std::strcmp(id, "aeria_advanceddisplay_canvas_source") == 0) {
                    std::string cid = LookupCanvasIdForObsSource(source);
                    if (!cid.empty()) foundCanvasIds.push_back(std::move(cid));
                }
                FullTreeCanvasCollector collector{&visitedSources, &foundCanvasIds};
                obs_source_enum_full_tree(source, CollectFullTreeCanvasCallback, &collector);
            }
            for (const auto& cid : foundCanvasIds) {
                if (DoesCanvasReachBlocked(cid, blockedCanvasIds, visitedCanvases, visitedSources, false)) {
                    return true;
                }
            }
            return false;
        }

        // Iterative active-source BFS: each obs_source_enum_active_sources returns and
        // unlocks before we visit any child or call GetCanvasSnapshot.
        std::vector<obs_source_t*> worklist;
        obs_source_t* rootRef = obs_source_get_ref(source);
        if (rootRef) worklist.push_back(rootRef);

        bool foundCycle = false;
        while (!worklist.empty() && !foundCycle) {
            obs_source_t* cur = worklist.back();
            worklist.pop_back();

            if (t_activeRenderSources.count(cur) > 0) {
                foundCycle = true;
                obs_source_release(cur);
                break;
            }

            if (visitedSources.count(cur) == 0) {
                visitedSources.insert(cur);

                const char* id = obs_source_get_id(cur);
                if (id && std::strcmp(id, "aeria_advanceddisplay_canvas_source") == 0) {
                    std::string cid = LookupCanvasIdForObsSource(cur);
                    if (!cid.empty() &&
                        DoesCanvasReachBlocked(cid, blockedCanvasIds, visitedCanvases, visitedSources, true)) {
                        foundCycle = true;
                        obs_source_release(cur);
                        break;
                    }
                }

                std::vector<obs_source_t*> children;
                DirectEnumChildrenState childState{&children};
                obs_source_enum_active_sources(cur, CollectDirectChildCallback, &childState);
                for (obs_source_t* c : children) {
                    if (visitedSources.count(c) == 0) {
                        worklist.push_back(c);
                    } else {
                        obs_source_release(c);
                    }
                }
            }
            obs_source_release(cur);
        }

        for (obs_source_t* leftover : worklist) {
            obs_source_release(leftover);
        }
        return foundCycle;
    }

    void LogCycleOnce(const std::string& ownerCanvasId, const char* targetName) {
        std::string key = ownerCanvasId + "|" + (targetName ? targetName : "");
        std::lock_guard<std::mutex> lock(s_cycleLogMutex);
        if (s_loggedCycles.insert(key).second) {
            blog(LOG_WARNING,
                 "[aeria-advanceddisplay] Feedback loop prevented: '%s' contains active canvas '%s', skipping recursive layer.",
                 targetName ? targetName : "(unknown)", ownerCanvasId.c_str());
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
        std::unordered_map<std::string, obs_source_t*> toRelease;
        {
            std::lock_guard<std::mutex> lock(ctx->refs_mutex);
            toRelease.swap(ctx->active_input_sources);
        }
        for (auto& kv : toRelease) {
            if (kv.second) {
                obs_source_dec_showing(kv.second);
                obs_source_dec_active(kv.second);
                obs_source_release(kv.second);
            }
        }
    }

    void SyncContextInputRefs(CanvasSourceContext* ctx) {
        if (!ctx) return;
        if (t_syncingContexts.count(ctx) > 0) return;
        ScopedSyncContextGuard syncGuard(ctx);

        if (!ctx->is_showing && !ctx->is_active) {
            ReleaseContextInputRefs(ctx);
            return;
        }

        std::unordered_set<std::string> desiredNames;
        std::unordered_set<std::string> visitedCanvases;
        CollectDesiredInputSourceNames(ctx->canvas_id, desiredNames, visitedCanvases);

        std::vector<obs_source_t*> toRelease;
        std::vector<std::string> missingNames;
        {
            std::lock_guard<std::mutex> lock(ctx->refs_mutex);
            for (auto it = ctx->active_input_sources.begin(); it != ctx->active_input_sources.end(); ) {
                if (desiredNames.find(it->first) == desiredNames.end()) {
                    if (it->second) {
                        toRelease.push_back(it->second);
                    }
                    it = ctx->active_input_sources.erase(it);
                } else {
                    ++it;
                }
            }
            for (const auto& name : desiredNames) {
                if (ctx->active_input_sources.find(name) == ctx->active_input_sources.end()) {
                    missingNames.push_back(name);
                }
            }
        }

        for (obs_source_t* src : toRelease) {
            obs_source_dec_showing(src);
            obs_source_dec_active(src);
            obs_source_release(src);
        }

        std::vector<std::pair<std::string, obs_source_t*>> newlyAcquired;
        std::unordered_set<std::string> selfBlocked = {ctx->canvas_id};
        for (const auto& name : missingNames) {
            obs_source_t* s = obs_get_source_by_name(name.c_str());
            if (!s) continue;

            std::unordered_set<obs_source_t*> visitedSrcs;
            std::unordered_set<std::string> visitedCvs;
            if (DoesObsSourceContainBlockedCanvas(s, selfBlocked, visitedSrcs, visitedCvs, false)) {
                obs_source_release(s);
                continue;
            }

            obs_source_inc_showing(s);
            obs_source_inc_active(s);
            newlyAcquired.emplace_back(name, s);
        }

        if (!newlyAcquired.empty()) {
            std::vector<obs_source_t*> dupRelease;
            {
                std::lock_guard<std::mutex> lock(ctx->refs_mutex);
                for (auto& kv : newlyAcquired) {
                    if (ctx->active_input_sources.find(kv.first) == ctx->active_input_sources.end()) {
                        ctx->active_input_sources[kv.first] = kv.second;
                    } else {
                        dupRelease.push_back(kv.second);
                    }
                }
            }
            for (obs_source_t* src : dupRelease) {
                obs_source_dec_showing(src);
                obs_source_dec_active(src);
                obs_source_release(src);
            }
        }
    }

    const char* CanvasSourceGetName(void*) {
        return "Aeria Virtual Canvas";
    }

    std::string ResolveCanvasIdSetting(const char* cid) {
        if (cid && std::strlen(cid) > 0) {
            return std::string(cid);
        }
        const DisplayConfig cfg = DisplayModel::Instance().GetConfigCopy();
        if (!cfg.active_canvas_id.empty()) {
            return cfg.active_canvas_id;
        }
        if (!cfg.canvases.empty()) {
            return cfg.canvases[0].id;
        }
        return "canvas_main";
    }

    void* CanvasSourceCreate(obs_data_t* settings, obs_source_t* source) {
        auto* ctx = new CanvasSourceContext();
        ctx->source = source;
        ctx->canvas_id = ResolveCanvasIdSetting(settings ? obs_data_get_string(settings, "canvas_id") : nullptr);
        {
            std::lock_guard<std::mutex> lock(s_sourceMapMutex);
            s_sourceToCanvasId[source] = ctx->canvas_id;
        }
        return ctx;
    }

    void CanvasSourceUpdate(void* data, obs_data_t* settings) {
        auto* ctx = static_cast<CanvasSourceContext*>(data);
        if (!ctx) return;
        std::string nextId = ResolveCanvasIdSetting(settings ? obs_data_get_string(settings, "canvas_id") : nullptr);
        if (ctx->canvas_id != nextId) {
            ctx->canvas_id = nextId;
            {
                std::lock_guard<std::mutex> lock(s_sourceMapMutex);
                s_sourceToCanvasId[ctx->source] = ctx->canvas_id;
            }
            SyncContextInputRefs(ctx);
        }
    }

    obs_properties_t* CanvasSourceGetProperties(void*) {
        obs_properties_t* props = obs_properties_create();
        obs_property_t* list = obs_properties_add_list(
            props, "canvas_id", obs_module_text("VirtualCanvas"), OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);
        const DisplayConfig cfg = DisplayModel::Instance().GetConfigCopy();
        for (const auto& c : cfg.canvases) {
            obs_property_list_add_string(list, c.name.c_str(), c.id.c_str());
        }
        return props;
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
                s_sourceToCanvasId.erase(ctx->source);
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

    obs_source_t* AcquireCanvasSourceRef(const std::string& canvasId, const std::string& canvasName) {
        obs_source_t* raw = CanvasSourceObs::GetOrCreateSourceForCanvas(canvasId, canvasName);
        if (!raw) return nullptr;
        std::lock_guard<std::mutex> lock(s_sourceMapMutex);
        auto it = s_canvasSourceMap.find(canvasId);
        if (it != s_canvasSourceMap.end() && it->second) {
            return obs_source_get_ref(it->second);
        }
        return nullptr;
    }

    // =========================================================
    // TestCard (Test Pattern Generator) - dirender per-Frame
    // =========================================================

    // Palet 12 warna ARGB (tiap Frame dapat warna berbeda).
    static constexpr uint32_t kTestCardPalette[] = {
        0xFFE53935, // merah
        0xFF8E24AA, // ungu
        0xFF1E88E5, // biru
        0xFF43A047, // hijau
        0xFFFB8C00, // oranye
        0xFF00ACC1, // cyan
        0xFFFDD835, // kuning
        0xFF6D4C41, // coklat
        0xFFD81B60, // pink
        0xFF3949AB, // indigo
        0xFF7CB342, // hijau muda
        0xFF00897B, // teal
    };
    static constexpr int kTestCardPaletteSize = 12;

    static uint32_t ScaleArgb(uint32_t argb, float f) {
        uint8_t a = (argb >> 24) & 0xFF;
        uint8_t r = (uint8_t)std::clamp((int)(((argb >> 16) & 0xFF) * f), 0, 255);
        uint8_t g = (uint8_t)std::clamp((int)(((argb >> 8)  & 0xFF) * f), 0, 255);
        uint8_t b = (uint8_t)std::clamp((int)(( argb        & 0xFF) * f), 0, 255);
        return ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
    }

    // Warna tiap Frame: deterministik dari (seed, id Frame) sehingga stabil
    // walaupun Frame dipindah/diurutkan; ganti seed = warna berubah acak.
    static uint32_t TestCardFrameColor(uint32_t seed, const std::string& frameId) {
        std::hash<std::string> hasher;
        uint32_t h = (uint32_t)hasher(frameId) * 2654435761u ^ (seed * 40503u);
        h ^= h >> 15;
        h *= 2246822519u;
        h ^= h >> 13;
        return kTestCardPalette[h % kTestCardPaletteSize];
    }

    // --- Label teks -> tekstur (agar label ikut ter-render ke output/projector) ---
    struct TcLabelTex { gs_texture_t* tex = nullptr; uint32_t w = 0; uint32_t h = 0; };
    static std::unordered_map<std::string, TcLabelTex> s_tcLabelTex;

    static void DestroyTcLabelTextures() {
        for (auto& kv : s_tcLabelTex) {
            if (kv.second.tex) gs_texture_destroy(kv.second.tex);
        }
        s_tcLabelTex.clear();
    }

    static TcLabelTex* GetTcLabelTexture(const std::string& key, const QString& text, float scale) {
        auto it = s_tcLabelTex.find(key);
        if (it != s_tcLabelTex.end()) return &it->second;

        if (scale < 0.2f) scale = 0.2f;
        if (scale > 4.0f) scale = 4.0f;

        QFont font;
        font.setBold(true);
        font.setPixelSize(std::max(8, (int)std::round(22.0f * scale)));
        QFontMetrics fm(font);

        QStringList lines = text.split('\n');
        int textW = 10, textH = 0;
        int lineH = fm.height();
        for (const QString& ln : lines) {
            textW = std::max(textW, fm.horizontalAdvance(ln));
            textH += lineH;
        }
        int padX = (int)std::round(14.0f * scale);
        int padY = (int)std::round(10.0f * scale);
        uint32_t logW = (uint32_t)std::max(8, textW + padX * 2);
        uint32_t logH = (uint32_t)std::max(8, textH + padY * 2);

        QImage img((int)logW, (int)logH, QImage::Format_RGBA8888);
        img.fill(Qt::transparent);
        {
            QPainter p(&img);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setRenderHint(QPainter::TextAntialiasing, true);
            QRectF r(0.5, 0.5, logW - 1.0, logH - 1.0);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0, 0, 0, 235));
            p.drawRoundedRect(r, 5.0 * scale, 5.0 * scale);
            p.setPen(Qt::white);
            p.setFont(font);
            p.drawText(QRectF(0, 0, logW, logH), Qt::AlignCenter, text);
            p.end();
        }

        const uint8_t* data = img.constBits();
        TcLabelTex entry;
        entry.tex = gs_texture_create(logW, logH, GS_RGBA, 1, &data, 0);
        entry.w = logW;
        entry.h = logH;
        s_tcLabelTex[key] = entry;
        return &s_tcLabelTex[key];
    }

    // Gambar filled quad solid
    static void DrawSolidQuad(float x0, float y0, float x1, float y1,
                              float r, float g, float b, float a = 1.0f) {
        gs_effect_t* solid = obs_get_base_effect(OBS_EFFECT_SOLID);
        if (!solid) return;
        vec4 col; vec4_set(&col, r, g, b, a);
        gs_effect_set_vec4(gs_effect_get_param_by_name(solid, "color"), &col);
        while (gs_effect_loop(solid, "Solid")) {
            gs_render_start(false);
            gs_vertex2f(x0, y0); gs_vertex2f(x1, y0); gs_vertex2f(x0, y1);
            gs_vertex2f(x1, y0); gs_vertex2f(x1, y1); gs_vertex2f(x0, y1);
            gs_render_stop(GS_TRIS);
        }
    }

    // Gambar circle outline via line segments
    static void DrawCircleOutline(float cx, float cy, float radius,
                                  float r, float g, float b, int segments = 64) {
        gs_effect_t* solid = obs_get_base_effect(OBS_EFFECT_SOLID);
        if (!solid) return;
        vec4 col; vec4_set(&col, r, g, b, 1.0f);
        gs_effect_set_vec4(gs_effect_get_param_by_name(solid, "color"), &col);
        while (gs_effect_loop(solid, "Solid")) {
            gs_render_start(false);
            for (int i = 0; i <= segments; ++i) {
                float angle = (float)i / segments * 6.28318530f;
                gs_vertex2f(cx + radius * cosf(angle), cy + radius * sinf(angle));
            }
            gs_render_stop(GS_LINESTRIP);
        }
    }

    // Gambar line dari (x0,y0) ke (x1,y1)
    static void DrawSolidLine(float x0, float y0, float x1, float y1,
                              float r, float g, float b) {
        gs_effect_t* solid = obs_get_base_effect(OBS_EFFECT_SOLID);
        if (!solid) return;
        vec4 col; vec4_set(&col, r, g, b, 1.0f);
        gs_effect_set_vec4(gs_effect_get_param_by_name(solid, "color"), &col);
        while (gs_effect_loop(solid, "Solid")) {
            gs_render_start(false);
            gs_vertex2f(x0, y0); gs_vertex2f(x1, y1);
            gs_render_stop(GS_LINES);
        }
    }

    // --- Motion test: white gradient band melintas diagonal (untuk uji tearing/latency) ---
    static double TestCardNowSeconds() {
        using clk = std::chrono::steady_clock;
        static const auto start = clk::now();
        return std::chrono::duration<double>(clk::now() - start).count();
    }

    // Clip poligon konveks oleh setengah-bidang a*x + b*y (>= atau <=) c.
    static std::vector<QPointF> ClipHalfPlane(const std::vector<QPointF>& poly,
                                              float a, float b, float c, bool keepGreater) {
        std::vector<QPointF> out;
        const size_t n = poly.size();
        if (n == 0) return out;
        for (size_t i = 0; i < n; ++i) {
            const QPointF& P = poly[i];
            const QPointF& Q = poly[(i + 1) % n];
            float pv = a * (float)P.x() + b * (float)P.y() - c;
            float qv = a * (float)Q.x() + b * (float)Q.y() - c;
            bool pin = keepGreater ? (pv >= 0.0f) : (pv <= 0.0f);
            bool qin = keepGreater ? (qv >= 0.0f) : (qv <= 0.0f);
            if (pin) out.push_back(P);
            if (pin != qin) {
                float t = pv / (pv - qv);
                out.push_back(QPointF(P.x() + t * (Q.x() - P.x()),
                                      P.y() + t * (Q.y() - P.y())));
            }
        }
        return out;
    }

    static void DrawPolygonAlpha(const std::vector<QPointF>& poly, float r, float g, float b, float a) {
        if (poly.size() < 3) return;
        gs_effect_t* solid = obs_get_base_effect(OBS_EFFECT_SOLID);
        if (!solid) return;
        vec4 col; vec4_set(&col, r, g, b, a);
        gs_effect_set_vec4(gs_effect_get_param_by_name(solid, "color"), &col);
        while (gs_effect_loop(solid, "Solid")) {
            gs_render_start(false);
            for (size_t i = 1; i + 1 < poly.size(); ++i) {
                gs_vertex2f((float)poly[0].x(), (float)poly[0].y());
                gs_vertex2f((float)poly[i].x(), (float)poly[i].y());
                gs_vertex2f((float)poly[i + 1].x(), (float)poly[i + 1].y());
            }
            gs_render_stop(GS_TRIS);
        }
    }

    // Band gradient putih yang melintas diagonal dari kiri-atas ke kanan-bawah.
    // Kemiringan band mengikuti aspek rasio rect (tegak lurus diagonalnya).
    // Profil sawtooth: 0% (transparan) -> 100% (putih), lalu terpotong tajam.
    static void DrawGradientBand(float W, float H, float progress) {
        if (W < 1.0f || H < 1.0f) return;
        const float diag = std::sqrt(W * W + H * H);
        const float a = W, b = H;          // s = a*x + b*y  (kemiringan ikut aspek rasio)
        const float sMax = W * W + H * H;  // nilai s di sudut (W,H)

        const float bandPx = diag * 0.32f;              // lebar band (px, tegak lurus diagonal)
        const float bandHalfS = bandPx * 0.5f * diag;   // konversi lebar px -> satuan s
        const float center = -bandHalfS + progress * (sMax + 2.0f * bandHalfS);

        const int segments = 32;
        std::vector<QPointF> rect = {
            QPointF(0, 0), QPointF(W, 0), QPointF(W, H), QPointF(0, H)
        };

        gs_blend_state_push();
        gs_blend_function(GS_BLEND_SRCALPHA, GS_BLEND_INVSRCALPHA);
        for (int i = 0; i < segments; ++i) {
            float u0 = (float)i / segments;
            float u1 = (float)(i + 1) / segments;
            float c0 = center - bandHalfS + u0 * (2.0f * bandHalfS);
            float c1 = center - bandHalfS + u1 * (2.0f * bandHalfS);
            float um = (u0 + u1) * 0.5f;
            // Sawtooth: naik 0 -> 1, lalu terpotong (ujung tajam, bukan memudar ke 0).
            float alpha = um * 0.75f;
            if (alpha <= 0.001f) continue;

            std::vector<QPointF> poly = ClipHalfPlane(rect, a, b, c0, true);
            poly = ClipHalfPlane(poly, a, b, c1, false);
            DrawPolygonAlpha(poly, 1.0f, 1.0f, 1.0f, alpha);
        }
        gs_blend_state_pop();
    }

    // Render TestCard per-Frame (dipanggil dari loop input dan preview).
    // Menggambar pola + label ke dalam rect INPUT tiap Frame, sehingga otomatis
    // terlihat di Canvas Input, lalu di-warp di Canvas Output/projector.
    void RenderTestCard(const CanvasSource& src, const std::string& canvasId) {
        if (!src.visible) return;

        VirtualCanvas canvas;
        if (!DisplayModel::Instance().GetCanvasSnapshot(canvasId, canvas)) return;
        auto frames = canvas.GetFrames();
        if (frames.empty()) return;

        const int cab = std::max(8, src.testcard.cabinet_size);
        const float bf = std::clamp(src.testcard.brightness / 100.0f, 0.1f, 0.9f);

        // Motion test timing: 5 detik sapuan + 2 detik jeda.
        bool sweepActive = false;
        float sweepProgress = 0.0f;
        if (src.testcard.gradient_sweep) {
            const double kSweep = 5.0, kDelay = 2.0;
            double t = std::fmod(TestCardNowSeconds(), kSweep + kDelay);
            if (t < kSweep) {
                sweepActive = true;
                sweepProgress = (float)(t / kSweep);
            }
        }

        for (auto* fr : frames) {
            if (!fr || !fr->visible) continue;
            const float X = fr->input.x;
            const float Y = fr->input.y;
            const float W = fr->input.width;
            const float H = fr->input.height;
            if (W < 1.0f || H < 1.0f) continue;

            uint32_t c1 = TestCardFrameColor(src.testcard.seed, fr->id);
            uint32_t c2 = ScaleArgb(c1, bf);
            float r1 = ((c1 >> 16) & 0xFF) / 255.0f, g1 = ((c1 >> 8) & 0xFF) / 255.0f, b1 = (c1 & 0xFF) / 255.0f;
            float r2 = ((c2 >> 16) & 0xFF) / 255.0f, g2 = ((c2 >> 8) & 0xFF) / 255.0f, b2 = (c2 & 0xFF) / 255.0f;

            gs_matrix_push();
            gs_matrix_translate3f(X, Y, 0.0f);
            gs_blend_state_push();
            gs_reset_blend_state();

            if (src.testcard.draw_checker) {
                int cols = (int)std::ceil(W / (float)cab);
                int rows = (int)std::ceil(H / (float)cab);
                for (int row = 0; row < rows; ++row) {
                    for (int col = 0; col < cols; ++col) {
                        float x0 = col * (float)cab;
                        float y0 = row * (float)cab;
                        float x1 = std::min(x0 + (float)cab, W);
                        float y1 = std::min(y0 + (float)cab, H);
                        bool even = ((row + col) % 2 == 0);
                        if (even) DrawSolidQuad(x0, y0, x1, y1, r1, g1, b1);
                        else      DrawSolidQuad(x0, y0, x1, y1, r2, g2, b2);
                    }
                }
            }

            if (src.testcard.draw_crosshair) {
                DrawSolidLine(0.0f, 0.0f, W, H, 1.0f, 1.0f, 1.0f);
                DrawSolidLine(W, 0.0f, 0.0f, H, 1.0f, 1.0f, 1.0f);
            }

            if (src.testcard.draw_circle) {
                DrawCircleOutline(W * 0.5f, H * 0.5f, std::min(W, H) * 0.5f, 1.0f, 1.0f, 1.0f);
            }

            gs_blend_state_pop();

            // Motion test band (per Frame)
            if (sweepActive && src.testcard.gradient_per_frame) {
                DrawGradientBand(W, H, sweepProgress);
            }

            // Label info (NAMA / SIZE / X Y) - ikut ter-warp bersama Frame.
            if (src.testcard.show_label) {
                QString text = QString("%1\nSIZE: %2x%3\nX:%4 Y:%5")
                                   .arg(QString::fromStdString(fr->name))
                                   .arg((int)std::round(W))
                                   .arg((int)std::round(H))
                                   .arg((int)std::round(X))
                                   .arg((int)std::round(Y));
                float scale = src.testcard.label_scale;
                std::string key = "tc|" + text.toStdString() + "|" + std::to_string((int)std::round(scale * 100.0f));
                if (s_tcLabelTex.size() > 128) DestroyTcLabelTextures();

                TcLabelTex* t = GetTcLabelTexture(key, text, scale);
                gs_effect_t* defFx = obs_get_base_effect(OBS_EFFECT_DEFAULT);
                if (t && t->tex && defFx) {
                    float lw = (float)t->w;
                    float lh = (float)t->h;
                    float cxL = W * 0.5f - lw * 0.5f;
                    float cyL = H * 0.5f - lh * 0.5f;

                    gs_blend_state_push();
                    gs_blend_function(GS_BLEND_SRCALPHA, GS_BLEND_INVSRCALPHA);
                    gs_matrix_push();
                    gs_matrix_translate3f(cxL, cyL, 0.0f);
                    gs_eparam_t* imgParam = gs_effect_get_param_by_name(defFx, "image");
                    if (imgParam) gs_effect_set_texture(imgParam, t->tex);
                    while (gs_effect_loop(defFx, "Draw")) {
                        gs_draw_sprite(t->tex, 0, t->w, t->h);
                    }
                    gs_matrix_pop();
                    gs_blend_state_pop();
                }
            }

            gs_matrix_pop();
        }

        // Motion test band (whole canvas), di atas pola.
        if (sweepActive && !src.testcard.gradient_per_frame) {
            DrawGradientBand((float)canvas.width, (float)canvas.height, sweepProgress);
        }
    }
    // Forward declaration (dipakai oleh helper feed di bawah).
    void RenderInputSourceLayer(const CanvasSource& src, const std::string& ownerCanvasId,
                                const gs_rect* restoreScissor);
    // applyOutputMask = true hanya untuk jalur Canvas Output; Canvas Input
    // tidak boleh terpengaruh Output Masking.
    void RenderCanvasWithTexRender(VirtualCanvas& canvas, uint32_t width, uint32_t height,
                                   gs_texrender_t* texrender, bool applyOutputMask = false);

    static gs_texrender_t* s_canvasFeedTexRender[kMaxRenderDepth] = {};       // input composite
    static gs_texrender_t* s_canvasFeedOutTexRender[kMaxRenderDepth] = {};    // output target
    static gs_texrender_t* s_canvasFeedOutInTexRender[kMaxRenderDepth] = {};  // output input-scratch

    // Gambar tekstur feed ke rect input source (hormati rotasi/flip/crop).
    static void DrawCanvasFeedTexture(gs_texture_t* tex, const CanvasSource& src,
                                      uint32_t texW, uint32_t texH) {
        if (!tex || texW == 0 || texH == 0) return;
        const float tw = static_cast<float>(texW);
        const float th = static_cast<float>(texH);

        float cropL = std::clamp(src.input.crop_left, 0.0f, tw - 1.0f);
        float cropT = std::clamp(src.input.crop_top, 0.0f, th - 1.0f);
        float cropR = std::clamp(src.input.crop_right, 0.0f, tw - cropL - 1.0f);
        float cropB = std::clamp(src.input.crop_bottom, 0.0f, th - cropT - 1.0f);
        float u0 = cropL / tw;
        float u1 = 1.0f - cropR / tw;
        float v0 = cropT / th;
        float v1 = 1.0f - cropB / th;
        if (u1 <= u0) u1 = std::min(1.0f, u0 + (1.0f / tw));
        if (v1 <= v0) v1 = std::min(1.0f, v0 + (1.0f / th));

        gs_matrix_push();
        gs_matrix_translate3f(src.input.x, src.input.y, 0.0f);
        gs_matrix_translate3f(src.input.width * 0.5f, src.input.height * 0.5f, 0.0f);
        if (std::fabs(src.input.rotation) > 0.01f)
            gs_matrix_rotaa4f(0.0f, 0.0f, 1.0f, RAD(src.input.rotation));
        if (src.input.flip_h || src.input.flip_v)
            gs_matrix_scale3f(src.input.flip_h ? -1.0f : 1.0f, src.input.flip_v ? -1.0f : 1.0f, 1.0f);
        gs_matrix_translate3f(-src.input.width * 0.5f, -src.input.height * 0.5f, 0.0f);

        gs_effect_t* de = obs_get_base_effect(OBS_EFFECT_DEFAULT);
        if (de) {
            gs_blend_state_push();
            gs_blend_function_separate(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA, GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
            gs_eparam_t* img = gs_effect_get_param_by_name(de, "image");
            if (img) gs_effect_set_texture(img, tex);
            while (gs_effect_loop(de, "Draw")) {
                gs_render_start(false);
                gs_texcoord(u0, v0, 0); gs_vertex2f(0.0f, 0.0f);
                gs_texcoord(u1, v0, 0); gs_vertex2f(src.input.width, 0.0f);
                gs_texcoord(u0, v1, 0); gs_vertex2f(0.0f, src.input.height);
                gs_texcoord(u1, v0, 0); gs_vertex2f(src.input.width, 0.0f);
                gs_texcoord(u1, v1, 0); gs_vertex2f(src.input.width, src.input.height);
                gs_texcoord(u0, v1, 0); gs_vertex2f(0.0f, src.input.height);
                gs_render_stop(GS_TRIS);
            }
            gs_blend_state_pop();
        }
        gs_matrix_pop();
    }

    // Render composite zona input dari Virtual Canvas lain ke tekstur
    // (untuk SourceType::Canvas dengan feed = Input).
    static gs_texture_t* RenderCanvasInputFeedTexture(const std::string& canvasId,
                                                      uint32_t& outW, uint32_t& outH) {
        outW = 0; outH = 0;
        VirtualCanvas canvas;
        if (!DisplayModel::Instance().GetCanvasSnapshot(canvasId, canvas)) return nullptr;
        if (t_activeCanvasIds.count(canvas.id) > 0) return nullptr;
        if (s_renderDepth >= kMaxRenderDepth) return nullptr;
        outW = canvas.width; outH = canvas.height;
        if (outW == 0 || outH == 0) return nullptr;

        ScopedRenderDepth depthGuard(kMaxRenderDepth);
        if (!depthGuard.entered) return nullptr;
        ScopedCanvasGuard canvasGuard(canvas.id);
        if (!canvasGuard.inserted) return nullptr;

        int depthIdx = std::clamp(s_renderDepth, 0, kMaxRenderDepth - 1);
        if (!s_canvasFeedTexRender[depthIdx]) {
            s_canvasFeedTexRender[depthIdx] = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
        }
        gs_texrender_t* tr = s_canvasFeedTexRender[depthIdx];
        if (!tr || t_activeTexRenders.count(tr) > 0) return nullptr;

        gs_texture_t* tex = nullptr;
        {
            ScopedTexRenderGuard trGuard(tr);
            if (!trGuard.inserted) return nullptr;
            gs_texrender_reset(tr);
            gs_set_scissor_rect(nullptr);
            if (gs_texrender_begin(tr, outW, outH)) {
                vec4 zero; vec4_set(&zero, 0.0f, 0.0f, 0.0f, 0.0f);
                gs_clear(GS_CLEAR_COLOR, &zero, 0.0f, 0);
                gs_ortho(0.0f, (float)outW, 0.0f, (float)outH, -100.0f, 100.0f);
                gs_blend_state_push();
                gs_reset_blend_state();
                auto inputs = canvas.GetInputSources();
                for (int i = (int)inputs.size() - 1; i >= 0; --i) {
                    auto* s = inputs[i];
                    if (!s) continue;
                    if (IsTestCardType(s->type)) RenderTestCard(*s, canvas.id);
                    else RenderInputSourceLayer(*s, canvas.id, nullptr);
                }
                gs_blend_state_pop();
                gs_texrender_end(tr);
                tex = gs_texrender_get_texture(tr);
            }
        }
        return tex;
    }

    // Render hasil OUTPUT (frame sudah di-warp) dari Virtual Canvas lain ke
    // tekstur. Tidak lewat obs source canvas agar tetap bekerja saat canvas
    // sumber tidak ada di scene (feed = Canvas Output sebelumnya blank).
    static gs_texture_t* RenderCanvasOutputFeedTexture(const std::string& canvasId,
                                                       uint32_t& outW, uint32_t& outH) {
        outW = 0; outH = 0;
        VirtualCanvas canvas;
        if (!DisplayModel::Instance().GetCanvasSnapshot(canvasId, canvas)) return nullptr;
        if (t_activeCanvasIds.count(canvas.id) > 0) return nullptr;
        if (s_renderDepth >= kMaxRenderDepth) return nullptr;
        outW = canvas.width; outH = canvas.height;
        if (outW == 0 || outH == 0) return nullptr;

        int depthIdx = std::clamp(s_renderDepth, 0, kMaxRenderDepth - 1);
        if (!s_canvasFeedOutTexRender[depthIdx]) {
            s_canvasFeedOutTexRender[depthIdx] = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
        }
        if (!s_canvasFeedOutInTexRender[depthIdx]) {
            s_canvasFeedOutInTexRender[depthIdx] = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
        }
        gs_texrender_t* outTR = s_canvasFeedOutTexRender[depthIdx];
        gs_texrender_t* inTR = s_canvasFeedOutInTexRender[depthIdx];
        if (!outTR || !inTR) return nullptr;
        if (t_activeTexRenders.count(outTR) > 0 || t_activeTexRenders.count(inTR) > 0) return nullptr;

        gs_texture_t* tex = nullptr;
        {
            ScopedTexRenderGuard trGuard(outTR);
            if (!trGuard.inserted) return nullptr;
            gs_texrender_reset(outTR);
            gs_set_scissor_rect(nullptr);
            if (gs_texrender_begin(outTR, outW, outH)) {
                vec4 zero; vec4_set(&zero, 0.0f, 0.0f, 0.0f, 0.0f);
                gs_clear(GS_CLEAR_COLOR, &zero, 0.0f, 0);
                gs_ortho(0.0f, static_cast<float>(outW), 0.0f, static_cast<float>(outH),
                         -100.0f, 100.0f);
                // RenderCanvasWithTexRender menggambar composite input + frame
                // (output) ke render target yang sedang aktif, yaitu outTR.
                RenderCanvasWithTexRender(canvas, outW, outH, inTR, true);
                gs_texrender_end(outTR);
                tex = gs_texrender_get_texture(outTR);
            }
        }
        return tex;
    }

    void RenderInputSourceLayer(const CanvasSource& src, const std::string& ownerCanvasId,
                                const gs_rect* restoreScissor = nullptr) {
        if (!src.visible) return;

        // Virtual Canvas source: render composite input atau output canvas lain.
        if (src.type == SourceType::Canvas &&
            !src.target_name.empty() && src.target_name != ownerCanvasId) {
            uint32_t cw = 0, ch = 0;
            gs_texture_t* feedTex = (src.canvas_feed == CanvasFeed::Output)
                ? RenderCanvasOutputFeedTexture(src.target_name, cw, ch)
                : RenderCanvasInputFeedTexture(src.target_name, cw, ch);
            if (feedTex && cw > 0 && ch > 0) {
                DrawCanvasFeedTexture(feedTex, src, cw, ch);
                gs_set_scissor_rect(restoreScissor);
                return;
            }
            // Bila feed langsung gagal (mis. rekursi), lanjut ke jalur lama
            // (obs source canvas) sebagai upaya terakhir.
        }

        obs_source_t* targetSource = nullptr;
        bool shouldRelease = false;

        switch (src.type) {
        case SourceType::ProgramOut:
            targetSource = obs_get_output_source(0);
            if (!targetSource) {
                targetSource = obs_frontend_get_current_scene();
            }
            shouldRelease = (targetSource != nullptr);
            break;
        case SourceType::Scene:
        case SourceType::ObsSource:
            if (!src.target_name.empty()) {
                targetSource = obs_get_source_by_name(src.target_name.c_str());
                shouldRelease = (targetSource != nullptr);
            }
            break;
        case SourceType::Canvas:
            if (!src.target_name.empty() && src.target_name != ownerCanvasId &&
                t_activeCanvasIds.count(src.target_name) == 0 && s_renderDepth < kMaxRenderDepth) {
                VirtualCanvas subCanvas;
                if (DisplayModel::Instance().GetCanvasSnapshot(src.target_name, subCanvas)) {
                    targetSource = AcquireCanvasSourceRef(subCanvas.id, subCanvas.name);
                    shouldRelease = (targetSource != nullptr);
                }
            }
            break;
        default:
            break;
        }

        if (!targetSource) return;

        auto releaseTarget = [&]() {
            if (shouldRelease && targetSource) {
                obs_source_release(targetSource);
                targetSource = nullptr;
            }
        };

        std::unordered_set<obs_source_t*> visitedSrcs;
        std::unordered_set<std::string> visitedCvs;
        if (t_activeRenderSources.count(targetSource) > 0 ||
            DoesObsSourceContainBlockedCanvas(targetSource, t_activeCanvasIds, visitedSrcs, visitedCvs, true)) {
            LogCycleOnce(ownerCanvasId, obs_source_get_name(targetSource));
            releaseTarget();
            return;
        }

        ScopedSourceGuard renderGuard(targetSource);
        if (!renderGuard.inserted) {
            releaseTarget();
            return;
        }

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
                int depthIdx = std::clamp(s_renderDepth, 0, kMaxRenderDepth - 1);
                if (!s_cropTexRender[depthIdx]) {
                    s_cropTexRender[depthIdx] = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
                }
                gs_texrender_t* cropTR = s_cropTexRender[depthIdx];
                if (cropTR && t_activeTexRenders.count(cropTR) == 0) {
                    ScopedTexRenderGuard trGuard(cropTR);
                    if (trGuard.inserted) {
                        gs_texrender_reset(cropTR);
                        // The Input preview applies a scissor in screen coordinates.
                        // gs_texrender_begin() does not save/restore the scissor, so
                        // clear it while filling the offscreen crop texture; otherwise
                        // the source is clipped in crop-texture space and the preview
                        // looks scrambled. Restore the caller's scissor afterwards.
                        gs_set_scissor_rect(nullptr);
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
                        gs_set_scissor_rect(restoreScissor);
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
                // Crop: render cropped texture stretch-to-fill area input.
                // Tidak pakai gs_matrix_scale — langsung gambar quad berukuran
                // input.width x input.height agar memenuhi area secara eksak.
                gs_effect_t* defaultEffect = obs_get_base_effect(OBS_EFFECT_DEFAULT);
                if (defaultEffect) {
                    gs_blend_state_push();
                    gs_blend_function_separate(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA, GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
                    gs_eparam_t* imageParam = gs_effect_get_param_by_name(defaultEffect, "image");
                    if (imageParam) gs_effect_set_texture(imageParam, croppedTex);
                    while (gs_effect_loop(defaultEffect, "Draw")) {
                        // Gambar quad dari (0,0) ke (inputW, inputH) — stretch penuh
                        gs_render_start(false);
                        gs_texcoord(0.0f, 0.0f, 0); gs_vertex2f(0.0f, 0.0f);
                        gs_texcoord(1.0f, 0.0f, 0); gs_vertex2f(src.input.width, 0.0f);
                        gs_texcoord(0.0f, 1.0f, 0); gs_vertex2f(0.0f, src.input.height);
                        gs_texcoord(1.0f, 0.0f, 0); gs_vertex2f(src.input.width, 0.0f);
                        gs_texcoord(1.0f, 1.0f, 0); gs_vertex2f(src.input.width, src.input.height);
                        gs_texcoord(0.0f, 1.0f, 0); gs_vertex2f(0.0f, src.input.height);
                        gs_render_stop(GS_TRIS);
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

        releaseTarget();
    }

    // =========================================================
    // Output Masking (MSK) — hanya untuk Canvas Output
    // =========================================================

    static bool CanvasHasVisibleOutputMask(const VirtualCanvas& canvas) {
        for (const auto& s : canvas.sources) {
            if (IsOutputMaskType(s.type) && s.visible) return true;
        }
        return false;
    }

    // Gambar coverage satu mask ke mask texrender yang sedang aktif.
    // Blend yang dipakai (di caller): dst *= src.alpha, jadi mask texrender
    // dimulai dari putih lalu dikalikan coverage setiap mask (irisan mask).
    static void DrawOutputMaskCoverage(const CanvasSource& mask,
                                       uint32_t width, uint32_t height) {
        if (!s_outputMaskEffect) return;

        Matrix3x3 invH;
        if (!HomographySolver::FindInverseHomography(mask.output.corners, 1.0f, 1.0f, invH)) {
            return;
        }

        vec4 row0, row1, row2;
        vec4_set(&row0, invH.m[0][0], invH.m[0][1], invH.m[0][2], 0.0f);
        vec4_set(&row1, invH.m[1][0], invH.m[1][1], invH.m[1][2], 0.0f);
        vec4_set(&row2, invH.m[2][0], invH.m[2][1], invH.m[2][2], 0.0f);

        gs_eparam_t* r0 = gs_effect_get_param_by_name(s_outputMaskEffect, "hom_row0");
        gs_eparam_t* r1 = gs_effect_get_param_by_name(s_outputMaskEffect, "hom_row1");
        gs_eparam_t* r2 = gs_effect_get_param_by_name(s_outputMaskEffect, "hom_row2");
        if (r0) gs_effect_set_vec4(r0, &row0);
        if (r1) gs_effect_set_vec4(r1, &row1);
        if (r2) gs_effect_set_vec4(r2, &row2);

        // Konversi feather (piksel Canvas Output) ke satuan local UV mask.
        auto edgeLen = [](const Point2D& a, const Point2D& b) {
            float dx = b.x - a.x;
            float dy = b.y - a.y;
            return std::sqrt(dx * dx + dy * dy);
        };
        float edgeW = 0.5f * (edgeLen(mask.output.corners[0], mask.output.corners[1]) +
                              edgeLen(mask.output.corners[3], mask.output.corners[2]));
        float edgeH = 0.5f * (edgeLen(mask.output.corners[0], mask.output.corners[3]) +
                              edgeLen(mask.output.corners[1], mask.output.corners[2]));
        float fp = std::max(0.0f, mask.output_mask.feather);
        float fu = fp / std::max(1.0f, edgeW);
        float fv = fp / std::max(1.0f, edgeH);

        gs_eparam_t* shapeParam = gs_effect_get_param_by_name(s_outputMaskEffect, "shape");
        gs_eparam_t* invertParam = gs_effect_get_param_by_name(s_outputMaskEffect, "invert");
        gs_eparam_t* fuParam = gs_effect_get_param_by_name(s_outputMaskEffect, "feather_u");
        gs_eparam_t* fvParam = gs_effect_get_param_by_name(s_outputMaskEffect, "feather_v");

        // Circle uses the analytic circle coverage; every other shape (including
        // legacy polygons) renders as an arbitrary UV polygon from mask points.
        bool isCircle = (mask.output_mask.shape == MaskShape::Circle);
        int renderShape = isCircle ? 1 : 2;
        if (shapeParam) gs_effect_set_float(shapeParam, static_cast<float>(renderShape));
        if (invertParam) gs_effect_set_float(invertParam, mask.output_mask.invert ? 1.0f : 0.0f);
        if (fuParam) gs_effect_set_float(fuParam, fu);
        if (fvParam) gs_effect_set_float(fvParam, fv);

        int count = 0;
        vec4 pts[64];
        std::memset(pts, 0, sizeof(pts));
        if (!isCircle) {
            // Pastikan polygon valid walau data lama belum punya titik.
            OutputMaskSettings om = mask.output_mask;
            om.EnsureValid();
            count = static_cast<int>(std::min<size_t>(om.points.size(), 64));
            for (int i = 0; i < count; ++i) {
                vec4_set(&pts[i], om.points[i].x, om.points[i].y, 0.0f, 0.0f);
            }
        }
        gs_eparam_t* countParam = gs_effect_get_param_by_name(s_outputMaskEffect, "point_count");
        gs_eparam_t* ptsParam = gs_effect_get_param_by_name(s_outputMaskEffect, "points");
        if (countParam) gs_effect_set_float(countParam, static_cast<float>(count));
        if (ptsParam) gs_effect_set_val(ptsParam, pts, sizeof(pts));

        float w = static_cast<float>(width);
        float h = static_cast<float>(height);
        while (gs_effect_loop(s_outputMaskEffect, "Mask")) {
            gs_render_start(true);
            gs_texcoord(0.0f, 0.0f, 0); gs_vertex2f(0.0f, 0.0f);
            gs_texcoord(1.0f, 0.0f, 0); gs_vertex2f(w, 0.0f);
            gs_texcoord(0.0f, 1.0f, 0); gs_vertex2f(0.0f, h);

            gs_texcoord(1.0f, 0.0f, 0); gs_vertex2f(w, 0.0f);
            gs_texcoord(1.0f, 1.0f, 0); gs_vertex2f(w, h);
            gs_texcoord(0.0f, 1.0f, 0); gs_vertex2f(0.0f, h);
            gs_render_stop(GS_TRIS);
        }
    }

    // Bangun mask texture lalu komposit hasil Canvas Output dengan mask tsb.
    static void RenderMaskedCanvasOutput(VirtualCanvas& canvas, uint32_t width, uint32_t height,
                                         gs_texture_t* compositeTex) {
        if (!compositeTex || !s_outputMaskEffect) return;

        int depthIdx = std::clamp(s_renderDepth, 0, kMaxRenderDepth - 1);
        if (!s_outputMaskTexRender[depthIdx]) {
            s_outputMaskTexRender[depthIdx] = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
        }
        gs_texrender_t* maskTR = s_outputMaskTexRender[depthIdx];
        if (!maskTR || t_activeTexRenders.count(maskTR) > 0) return;

        {
            ScopedTexRenderGuard guard(maskTR);
            if (!guard.inserted) return;
            gs_texrender_reset(maskTR);
            gs_set_scissor_rect(nullptr);
            if (!gs_texrender_begin(maskTR, width, height)) return;

            vec4 white;
            vec4_set(&white, 1.0f, 1.0f, 1.0f, 1.0f);
            gs_clear(GS_CLEAR_COLOR, &white, 0.0f, 0);
            gs_ortho(0.0f, static_cast<float>(width), 0.0f, static_cast<float>(height), -100.0f, 100.0f);

            gs_blend_state_push();
            gs_blend_function_separate(GS_BLEND_ZERO, GS_BLEND_SRCALPHA,
                                       GS_BLEND_ZERO, GS_BLEND_SRCALPHA);
            for (const auto& s : canvas.sources) {
                if (!IsOutputMaskType(s.type) || !s.visible) continue;
                DrawOutputMaskCoverage(s, width, height);
            }
            gs_blend_state_pop();
            gs_texrender_end(maskTR);
        }

        gs_texture_t* maskTex = gs_texrender_get_texture(maskTR);
        if (!maskTex) return;

        gs_eparam_t* imgParam = gs_effect_get_param_by_name(s_outputMaskEffect, "image");
        gs_eparam_t* maskParam = gs_effect_get_param_by_name(s_outputMaskEffect, "mask_tex");
        if (imgParam) gs_effect_set_texture(imgParam, compositeTex);
        if (maskParam) gs_effect_set_texture(maskParam, maskTex);

        float w = static_cast<float>(width);
        float h = static_cast<float>(height);
        gs_blend_state_push();
        gs_blend_function_separate(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA,
                                   GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
        while (gs_effect_loop(s_outputMaskEffect, "Composite")) {
            gs_render_start(true);
            gs_texcoord(0.0f, 0.0f, 0); gs_vertex2f(0.0f, 0.0f);
            gs_texcoord(1.0f, 0.0f, 0); gs_vertex2f(w, 0.0f);
            gs_texcoord(0.0f, 1.0f, 0); gs_vertex2f(0.0f, h);

            gs_texcoord(1.0f, 0.0f, 0); gs_vertex2f(w, 0.0f);
            gs_texcoord(1.0f, 1.0f, 0); gs_vertex2f(w, h);
            gs_texcoord(0.0f, 1.0f, 0); gs_vertex2f(0.0f, h);
            gs_render_stop(GS_TRIS);
        }
        gs_blend_state_pop();
    }

    void RenderCanvasWithTexRender(VirtualCanvas& canvas, uint32_t width, uint32_t height,
                                   gs_texrender_t* texrender, bool applyOutputMask) {
        if (width == 0 || height == 0 || !texrender) return;
        if (t_activeCanvasIds.count(canvas.id) > 0 || t_activeTexRenders.count(texrender) > 0) return;
        if (s_renderDepth >= kMaxRenderDepth) return;

        ScopedRenderDepth depthGuard(kMaxRenderDepth);
        if (!depthGuard.entered) return;
        ScopedCanvasGuard canvasGuard(canvas.id);
        if (!canvasGuard.inserted) return;

        LoadShaders();

        // 1. Offscreen Render Target for Input Composition
        // CRITICAL: Must reset rendered flag every frame so gs_texrender_begin renders live video!
        gs_texture_t* inputTex = nullptr;
        {
            ScopedTexRenderGuard trGuard(texrender);
            if (!trGuard.inserted) return;
            gs_texrender_reset(texrender);
            if (gs_texrender_begin(texrender, width, height)) {
                vec4 clearColor;
                vec4_set(&clearColor, 0.0f, 0.0f, 0.0f, 0.0f);
                gs_clear(GS_CLEAR_COLOR, &clearColor, 0.0f, 0);

                gs_ortho(0.0f, static_cast<float>(width), 0.0f, static_cast<float>(height), -100.0f, 100.0f);

                gs_blend_state_push();
                gs_reset_blend_state();

                // Render Lower Zone (Input Sources).
                // The Sources list shows index 0 at the top, so draw the last entry
                // first and index 0 last. TestCard follows the same stack order, so a
                // source placed above it still covers the test pattern.
                auto inputSources = canvas.GetInputSources();
                for (int _si = static_cast<int>(inputSources.size()) - 1; _si >= 0; --_si) {
                    auto* src = inputSources[_si];
                    if (!src) continue;
                    if (IsTestCardType(src->type))
                        RenderTestCard(*src, canvas.id);
                    else
                        RenderInputSourceLayer(*src, canvas.id);
                }

                gs_blend_state_pop();
                gs_texrender_end(texrender);
                inputTex = gs_texrender_get_texture(texrender);
            }
        }

        if (!inputTex) {
            return;
        }

        // Note: gs_texrender_end already restored caller's viewport and projection matrix
        // (essential for OBS Windowed Projector scaling and monitor aspect letterboxing!)

        // Output Masking hanya diterapkan di jalur Canvas Output. Hasil komposit
        // output dirender dulu ke texrender, lalu dikompositkan dengan mask.
        bool outputMaskActive = false;
        gs_texrender_t* outCompositeTR = nullptr;
        if (applyOutputMask && s_outputMaskEffect && CanvasHasVisibleOutputMask(canvas)) {
            int depthIdx = std::clamp(s_renderDepth, 0, kMaxRenderDepth - 1);
            if (!s_outputCompositeTexRender[depthIdx]) {
                s_outputCompositeTexRender[depthIdx] = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
            }
            outCompositeTR = s_outputCompositeTexRender[depthIdx];
            if (outCompositeTR && t_activeTexRenders.count(outCompositeTR) == 0) {
                gs_texrender_reset(outCompositeTR);
                gs_set_scissor_rect(nullptr);
                if (gs_texrender_begin(outCompositeTR, width, height)) {
                    vec4 clearMask;
                    vec4_set(&clearMask, 0.0f, 0.0f, 0.0f, 0.0f);
                    gs_clear(GS_CLEAR_COLOR, &clearMask, 0.0f, 0);
                    gs_ortho(0.0f, static_cast<float>(width), 0.0f,
                             static_cast<float>(height), -100.0f, 100.0f);
                    outputMaskActive = true;
                } else {
                    outCompositeTR = nullptr;
                }
            }
        }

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
        } else {
        for (auto* frame : frames) {
            if (!frame || !frame->visible) continue;

            // Bounding box of Frame in Input Space: [frame->input.x, y, w, h]
            float inX = frame->input.x;
            float inY = frame->input.y;
            float inW = frame->input.width;
            float inH = frame->input.height;
            if (inW <= 0.0f || inH <= 0.0f) continue;

            // Frame masking: hitung area mask dalam UV ruang input. Bila Frame
            // tidak punya mask, area penuh (0,0,1,1) membuat mask = 1.
            vec4 maskRect;
            vec4 maskFeather;
            float maskInvert = 0.0f;
            vec4_set(&maskRect, 0.0f, 0.0f, 1.0f, 1.0f);
            vec4_set(&maskFeather, 0.0f, 0.0f, 0.0f, 0.0f);
            if (frame->input.HasFrameMask()) {
                float ml = std::clamp(frame->input.mask_left, 0.0f, std::max(0.0f, inW - 1.0f));
                float mt = std::clamp(frame->input.mask_top, 0.0f, std::max(0.0f, inH - 1.0f));
                float mr = std::clamp(frame->input.mask_right, 0.0f, std::max(0.0f, inW - ml - 1.0f));
                float mb = std::clamp(frame->input.mask_bottom, 0.0f, std::max(0.0f, inH - mt - 1.0f));
                vec4_set(&maskRect,
                         (inX + ml) / static_cast<float>(width),
                         (inY + mt) / static_cast<float>(height),
                         (inX + inW - mr) / static_cast<float>(width),
                         (inY + inH - mb) / static_cast<float>(height));
                // Feather hanya diterapkan pada sisi yang benar-benar ter-mask.
                // Sisi tanpa inset tetap tepi keras (tanpa gradasi).
                float fp = std::max(0.0f, frame->input.mask_feather);
                float fl = (ml > 0.05f) ? fp : 0.0f;
                float ft = (mt > 0.05f) ? fp : 0.0f;
                float fr = (mr > 0.05f) ? fp : 0.0f;
                float fb = (mb > 0.05f) ? fp : 0.0f;
                vec4_set(&maskFeather,
                         fl / static_cast<float>(width), ft / static_cast<float>(height),
                         fr / static_cast<float>(width), fb / static_cast<float>(height));
                maskInvert = frame->input.mask_invert ? 1.0f : 0.0f;
            }
            auto applyMask = [&](gs_effect_t* effect) {
                gs_eparam_t* mp = gs_effect_get_param_by_name(effect, "mask_rect");
                gs_eparam_t* mfp = gs_effect_get_param_by_name(effect, "mask_feather");
                gs_eparam_t* mip = gs_effect_get_param_by_name(effect, "mask_invert");
                if (mp) gs_effect_set_vec4(mp, &maskRect);
                if (mfp) gs_effect_set_vec4(mfp, &maskFeather);
                if (mip) gs_effect_set_float(mip, maskInvert);
            };

            // Normalized UV in input texture
            float u0 = inX / static_cast<float>(width);
            float v0 = inY / static_cast<float>(height);
            float u1 = (inX + inW) / static_cast<float>(width);
            float v1 = (inY + inH) / static_cast<float>(height);

            // Output flip: balik UV agar konten dalam frame terbalik (bukan frame itu sendiri)
            if (frame->output.flip_h) std::swap(u0, u1);
            if (frame->output.flip_v) std::swap(v0, v1);

            if (frame->output.subdivisionX > 1 || frame->output.subdivisionY > 1) {
                // Render via Grid Subdivision Mesh (supports asymmetric X/Y)
                int sx = std::max(1, frame->output.subdivisionX);
                int sy = std::max(1, frame->output.subdivisionY);
                int colPts = sx + 1;
                int rowPts = sy + 1;
                if (static_cast<int>(frame->output.grid_points.size()) != colPts * rowPts) {
                    frame->output.RebuildGridPoints();
                }

                gs_effect_t* effect = s_meshEffect ? s_meshEffect : obs_get_base_effect(OBS_EFFECT_DEFAULT);
                if (!effect) continue;

                gs_eparam_t* imageParam = gs_effect_get_param_by_name(effect, "image");
                gs_eparam_t* opParam = gs_effect_get_param_by_name(effect, "opacity");
                if (imageParam) gs_effect_set_texture(imageParam, inputTex);
                if (opParam) gs_effect_set_float(opParam, frame->input.opacity);
                applyMask(effect);

                while (gs_effect_loop(effect, "Draw")) {
                    gs_render_start(true);
                    constexpr int kMicroSteps = 6;
                    for (int r = 0; r < sy; ++r) {
                        float rowV0 = v0 + (v1 - v0) * (static_cast<float>(r) / static_cast<float>(sy));
                        float rowV1 = v0 + (v1 - v0) * (static_cast<float>(r + 1) / static_cast<float>(sy));

                        for (int c = 0; c < sx; ++c) {
                            float colU0 = u0 + (u1 - u0) * (static_cast<float>(c) / static_cast<float>(sx));
                            float colU1 = u0 + (u1 - u0) * (static_cast<float>(c + 1) / static_cast<float>(sx));

                            const Point2D& pTL = frame->output.grid_points[r * colPts + c];
                            const Point2D& pTR = frame->output.grid_points[r * colPts + (c + 1)];
                            const Point2D& pBL = frame->output.grid_points[(r + 1) * colPts + c];
                            const Point2D& pBR = frame->output.grid_points[(r + 1) * colPts + (c + 1)];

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
                    applyMask(s_homographyEffect);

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
        }

        gs_blend_state_pop();

        if (outputMaskActive && outCompositeTR) {
            gs_texrender_end(outCompositeTR);
            gs_texture_t* outTex = gs_texrender_get_texture(outCompositeTR);
            if (outTex) {
                RenderMaskedCanvasOutput(canvas, width, height, outTex);
            }
        }
    }

    void CanvasSourceVideoRender(void* data, gs_effect_t*) {
        auto* ctx = static_cast<CanvasSourceContext*>(data);
        if (!ctx || !ctx->source) return;
        if (t_activeCanvasIds.count(ctx->canvas_id) > 0 ||
            t_activeRenderSources.count(ctx->source) > 0 ||
            s_renderDepth >= kMaxRenderDepth) {
            return;
        }

        VirtualCanvas canvas;
        if (!DisplayModel::Instance().GetCanvasSnapshot(ctx->canvas_id, canvas)) {
            return;
        }

        ScopedSourceGuard renderGuard(ctx->source);
        if (!renderGuard.inserted) return;

        if (!ctx->input_texrender) {
            ctx->input_texrender = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
        }
        RenderCanvasWithTexRender(canvas, canvas.width, canvas.height, ctx->input_texrender, true);
    }

    obs_source_info s_canvasSourceInfo = {};
}

void CanvasSourceObs::RegisterSource() {
    s_canvasSourceInfo.id = "aeria_advanceddisplay_canvas_source";
    s_canvasSourceInfo.type = OBS_SOURCE_TYPE_INPUT;
    s_canvasSourceInfo.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_DEPRECATED;
    s_canvasSourceInfo.get_name = CanvasSourceGetName;
    s_canvasSourceInfo.create = CanvasSourceCreate;
    s_canvasSourceInfo.destroy = CanvasSourceDestroy;
    s_canvasSourceInfo.update = CanvasSourceUpdate;
    s_canvasSourceInfo.get_properties = CanvasSourceGetProperties;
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
        s_sourceToCanvasId.clear();
    }
    {
        std::lock_guard<std::mutex> lock(s_cycleLogMutex);
        s_loggedCycles.clear();
    }

    for (auto* src : toRemove) {
        obs_source_remove(src);
        obs_source_release(src);
    }

    obs_enter_graphics();
    DestroyTcLabelTextures();
    for (int i = 0; i < kMaxRenderDepth; ++i) {
        if (s_cropTexRender[i]) {
            gs_texrender_destroy(s_cropTexRender[i]);
            s_cropTexRender[i] = nullptr;
        }
        if (s_canvasFeedTexRender[i]) {
            gs_texrender_destroy(s_canvasFeedTexRender[i]);
            s_canvasFeedTexRender[i] = nullptr;
        }
        if (s_canvasFeedOutTexRender[i]) {
            gs_texrender_destroy(s_canvasFeedOutTexRender[i]);
            s_canvasFeedOutTexRender[i] = nullptr;
        }
        if (s_canvasFeedOutInTexRender[i]) {
            gs_texrender_destroy(s_canvasFeedOutInTexRender[i]);
            s_canvasFeedOutInTexRender[i] = nullptr;
        }
        if (s_outputCompositeTexRender[i]) {
            gs_texrender_destroy(s_outputCompositeTexRender[i]);
            s_outputCompositeTexRender[i] = nullptr;
        }
        if (s_outputMaskTexRender[i]) {
            gs_texrender_destroy(s_outputMaskTexRender[i]);
            s_outputMaskTexRender[i] = nullptr;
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
    if (s_outputMaskEffect) {
        gs_effect_destroy(s_outputMaskEffect);
        s_outputMaskEffect = nullptr;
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
        obs_source_t* redundant = nullptr;
        obs_source_t* activeSrc = src;
        {
            std::lock_guard<std::mutex> lock(s_sourceMapMutex);
            auto it = s_canvasSourceMap.find(canvasId);
            if (it == s_canvasSourceMap.end() || !it->second) {
                s_canvasSourceMap[canvasId] = src;
            } else {
                activeSrc = it->second;
                redundant = src;
            }
        }
        if (redundant) {
            obs_source_remove(redundant);
            obs_source_release(redundant);
        }
        return activeSrc;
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
    if (t_activeCanvasIds.count(canvasId) > 0) return;
    VirtualCanvas canvas;
    if (!DisplayModel::Instance().GetCanvasSnapshot(canvasId, canvas)) {
        return;
    }

    if (!s_fallbackTexRender) {
        s_fallbackTexRender = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
    }
    RenderCanvasWithTexRender(canvas, width, height, s_fallbackTexRender, true);
}

void CanvasSourceObs::RenderCanvasInputPreview(const std::string& canvasId, const gs_rect* clipRect) {
    if (t_activeCanvasIds.count(canvasId) > 0 || s_renderDepth >= kMaxRenderDepth) return;
    VirtualCanvas canvas;
    if (!DisplayModel::Instance().GetCanvasSnapshot(canvasId, canvas)) {
        return;
    }

    ScopedRenderDepth depthGuard(kMaxRenderDepth);
    if (!depthGuard.entered) return;
    ScopedCanvasGuard canvasGuard(canvas.id);
    if (!canvasGuard.inserted) return;

    gs_blend_state_push();
    gs_reset_blend_state();

    auto inputSources = canvas.GetInputSources();
    // Same order as the final composite (index 0 = top of the Sources list, drawn last).
    for (int i = static_cast<int>(inputSources.size()) - 1; i >= 0; --i) {
        auto* src = inputSources[i];
        if (!src) continue;
        if (IsTestCardType(src->type))
            RenderTestCard(*src, canvas.id);
        else
            RenderInputSourceLayer(*src, canvas.id, clipRect);
    }

    gs_blend_state_pop();
}

void CanvasSourceObs::RenderCanvasOutputPreview(const std::string& canvasId, uint32_t width, uint32_t height) {
    if (t_activeCanvasIds.count(canvasId) > 0) return;
    VirtualCanvas canvas;
    if (!DisplayModel::Instance().GetCanvasSnapshot(canvasId, canvas)) {
        return;
    }

    if (!s_previewTexRender) {
        s_previewTexRender = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
    }
    RenderCanvasWithTexRender(canvas, width, height, s_previewTexRender, true);
}

} // namespace AeriaDisplay
