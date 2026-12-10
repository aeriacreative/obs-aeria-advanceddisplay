#include "interactive-viewport.hpp"
#include "core/display-model.hpp"
#include "render/canvas-source-obs.hpp"
#include "render/homography-solver.hpp"
#include "style-constants.hpp"
#include <QContextMenuEvent>
#include <QEvent>
#include <QImage>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPlatformSurfaceEvent>
#include <QWheelEvent>
#include <QWindow>
#include <graphics/graphics.h>
#include <graphics/vec2.h>
#include <graphics/vec4.h>
#include <obs-frontend-api.h>
#include <obs-module.h>
#include <algorithm>
#include <cmath>
#include <limits>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#endif

namespace AeriaDisplay {

namespace {
    constexpr float kDegToRad = 0.017453292519943295f;
    constexpr float kRadToDeg = 57.29577951308232f;
    constexpr float kRotateStalkPx = 22.0f;

    uint32_t ColorToObsAbgr(const QColor& c) {
        return static_cast<uint32_t>(c.red() & 0xFF)
             | (static_cast<uint32_t>(c.green() & 0xFF) << 8)
             | (static_cast<uint32_t>(c.blue() & 0xFF) << 16)
             | (static_cast<uint32_t>(c.alpha() & 0xFF) << 24);
    }

    vec4 ToVec4(const QColor& c, float alphaOverride = -1.0f) {
        vec4 v;
        float a = (alphaOverride >= 0.0f) ? alphaOverride : c.alphaF();
        vec4_set(&v, static_cast<float>(c.redF()), static_cast<float>(c.greenF()),
                 static_cast<float>(c.blueF()), a);
        return v;
    }

    QPointF RotateVec(const QPointF& v, float angleDeg) {
        if (std::fabs(angleDeg) < 0.001f) return v;
        float rad = angleDeg * kDegToRad;
        float c = std::cos(rad);
        float s = std::sin(rad);
        return QPointF(v.x() * c - v.y() * s, v.x() * s + v.y() * c);
    }

    QPointF CanvasToLocalInput(const InputTransform& t, const QPointF& canvasPt) {
        QPointF center(t.x + t.width * 0.5f, t.y + t.height * 0.5f);
        return RotateVec(canvasPt - center, -t.rotation);
    }

    bool IsCornerHandle(int handleInt) {
        return handleInt == 1 || handleInt == 3 || handleInt == 5 || handleInt == 7;
    }

    // Square subdivision (legacy helper)
    bool IsGridCornerIndex(int idx, int sub) {
        int count = sub + 1;
        return idx == 0 || idx == sub || idx == count * sub || idx == (count * count - 1);
    }
    // Asymmetric X/Y subdivision: colPts = sx+1, rowPts = sy+1
    bool IsGridCornerIndexXY(int idx, int sx, int sy) {
        int colPts = sx + 1;
        int rowPts = sy + 1;
        int total = colPts * rowPts;
        (void)total;
        // 4 corner linear indices: TL=0, TR=sx, BL=(sy)*colPts, BR=(sy)*colPts+sx
        return idx == 0 || idx == sx || idx == sy * colPts || idx == sy * colPts + sx;
    }

    void GetSourceNativeSize(const CanvasSource& src, const VirtualCanvas& ownerCanvas, float& outW, float& outH) {
        outW = static_cast<float>(ownerCanvas.width > 0 ? ownerCanvas.width : 1920);
        outH = static_cast<float>(ownerCanvas.height > 0 ? ownerCanvas.height : 1080);
        if (IsFrameType(src.type)) return;

        if (src.type == SourceType::Canvas) {
            if (!src.target_name.empty()) {
                VirtualCanvas subCanvas;
                if (DisplayModel::Instance().GetCanvasSnapshot(src.target_name, subCanvas) &&
                    subCanvas.width > 0 && subCanvas.height > 0) {
                    outW = static_cast<float>(subCanvas.width);
                    outH = static_cast<float>(subCanvas.height);
                }
            }
            return;
        }

        obs_source_t* s = nullptr;
        if (src.type == SourceType::ProgramOut) {
            s = obs_get_output_source(0);
            if (!s) s = obs_frontend_get_current_scene();
        } else if ((src.type == SourceType::Scene || src.type == SourceType::ObsSource) && !src.target_name.empty()) {
            s = obs_get_source_by_name(src.target_name.c_str());
        }
        if (s) {
            uint32_t w = obs_source_get_width(s);
            uint32_t h = obs_source_get_height(s);
            if (w > 0 && h > 0) {
                outW = static_cast<float>(w);
                outH = static_cast<float>(h);
            } else {
                obs_video_info ovi;
                if (obs_get_video_info(&ovi) && ovi.base_width > 0 && ovi.base_height > 0) {
                    outW = static_cast<float>(ovi.base_width);
                    outH = static_cast<float>(ovi.base_height);
                }
            }
            obs_source_release(s);
        }
    }

    void ComputeClampedCrop(const InputTransform& in, float nativeW, float nativeH,
                            float& cropL, float& cropT, float& cropR, float& cropB,
                            float& croppedW, float& croppedH) {
        cropL = std::clamp(in.crop_left, 0.0f, std::max(0.0f, nativeW - 1.0f));
        cropT = std::clamp(in.crop_top, 0.0f, std::max(0.0f, nativeH - 1.0f));
        cropR = std::clamp(in.crop_right, 0.0f, std::max(0.0f, nativeW - cropL - 1.0f));
        cropB = std::clamp(in.crop_bottom, 0.0f, std::max(0.0f, nativeH - cropT - 1.0f));
        croppedW = std::max(1.0f, nativeW - cropL - cropR);
        croppedH = std::max(1.0f, nativeH - cropT - cropB);
    }

    QPolygonF InputSourcePolygon(const InputTransform& in) {
        float cx = in.x + in.width * 0.5f;
        float cy = in.y + in.height * 0.5f;
        float hw = in.width * 0.5f;
        float hh = in.height * 0.5f;
        QPolygonF poly;
        const QPointF locals[4] = {{-hw, -hh}, {hw, -hh}, {hw, hh}, {-hw, hh}};
        for (const auto& lp : locals) {
            poly << (RotateVec(lp, in.rotation) + QPointF(cx, cy));
        }
        return poly;
    }

    QRectF InputSourceBoundingRect(const InputTransform& in) {
        if (std::fabs(in.rotation) < 0.01f) {
            return QRectF(in.x, in.y, in.width, in.height);
        }
        return InputSourcePolygon(in).boundingRect();
    }

    QPolygonF FrameOutputPolygon(const OutputTransform& out) {
        QPolygonF poly;
        for (int i = 0; i < 4; ++i) {
            poly << QPointF(out.corners[i].x, out.corners[i].y);
        }
        return poly;
    }

    // Peta local UV mask [0,1] -> Canvas Output memakai homografi quad yang sama
    // dengan shader, sehingga outline/pin selalu cocok dengan hasil render.
    QPointF OutputMaskLocalToCanvas(const OutputTransform& out, float u, float v) {
        Point2D p = out.HomographyPoint(u, v);
        return QPointF(p.x, p.y);
    }

    QPointF OutputMaskLocalToCanvas(const OutputTransform& out, const Point2D& local) {
        return OutputMaskLocalToCanvas(out, local.x, local.y);
    }

    QPolygonF OutputMaskPolygon(const CanvasSource& src) {
        QPolygonF poly;
        if (src.output_mask.shape == MaskShape::Circle) {
            constexpr int kSegments = 64;
            for (int i = 0; i < kSegments; ++i) {
                float a = static_cast<float>(i) * 2.0f * 3.14159265358979f / kSegments;
                float u = 0.5f + 0.5f * std::cos(a);
                float v = 0.5f + 0.5f * std::sin(a);
                poly << OutputMaskLocalToCanvas(src.output, u, v);
            }
        } else {
            OutputMaskSettings om = src.output_mask;
            om.EnsureValid();
            for (const auto& p : om.points) {
                poly << OutputMaskLocalToCanvas(src.output, p);
            }
        }
        return poly;
    }

    QPolygonF SourceOutputPolygon(const CanvasSource& src) {
        return IsOutputMaskType(src.type) ? OutputMaskPolygon(src) : FrameOutputPolygon(src.output);
    }

    float DistanceToSegment(const QPointF& p, const QPointF& a, const QPointF& b) {
        QPointF ab = b - a;
        double len2 = ab.x() * ab.x() + ab.y() * ab.y();
        double t = 0.0;
        if (len2 > 1e-9) {
            t = ((p.x() - a.x()) * ab.x() + (p.y() - a.y()) * ab.y()) / len2;
            t = std::clamp(t, 0.0, 1.0);
        }
        QPointF proj = a + ab * t;
        return static_cast<float>(std::hypot(p.x() - proj.x(), p.y() - proj.y()));
    }

    bool IsNearPolygonEdge(const QPolygonF& poly, const QPointF& p, float radius) {
        int n = poly.size();
        if (n < 2) return false;
        for (int i = 0; i < n; ++i) {
            if (DistanceToSegment(p, poly[i], poly[(i + 1) % n]) <= radius) return true;
        }
        return false;
    }

    bool IsIdInList(const std::vector<std::string>& ids, const std::string& id) {
        return std::find(ids.begin(), ids.end(), id) != ids.end();
    }

    bool ComputeInputGroupBBox(const VirtualCanvas& canvas,
                               const std::vector<std::string>& ids,
                               bool unlockedOnly,
                               QRectF& outRect,
                               bool& outAllowRotate) {
        bool any = false;
        outAllowRotate = true;
        QRectF united;
        for (const auto& s : canvas.sources) {
            if (!s.visible || (unlockedOnly && s.locked) || !IsIdInList(ids, s.id)) continue;
            if (IsFrameType(s.type)) outAllowRotate = false;
            QRectF br = InputSourceBoundingRect(s.input);
            united = any ? united.united(br) : br;
            any = true;
        }
        if (any) outRect = united;
        return any;
    }

    bool ComputeOutputGroupBBox(const VirtualCanvas& canvas,
                                const std::vector<std::string>& ids,
                                bool unlockedOnly,
                                QRectF& outRect) {
        bool any = false;
        QRectF united;
        for (const auto& s : canvas.sources) {
            if (!s.visible || !IsOutputTransformType(s.type) || (unlockedOnly && s.locked) || !IsIdInList(ids, s.id)) continue;
            QRectF br = SourceOutputPolygon(s).boundingRect();
            united = any ? united.united(br) : br;
            any = true;
        }
        if (any) outRect = united;
        return any;
    }

    struct SnapTargets {
        std::vector<float> x;
        std::vector<float> y;
    };

    SnapTargets CollectSnapTargets(VirtualCanvas* canvas, CanvasViewTab tab, const std::set<std::string>& excludeIds) {
        SnapTargets t;
        if (!canvas) return t;

        float cw = static_cast<float>(canvas->width);
        float ch = static_cast<float>(canvas->height);
        t.x = {0.0f, cw * 0.5f, cw};
        t.y = {0.0f, ch * 0.5f, ch};

        for (const auto& s : canvas->sources) {
            if (excludeIds.count(s.id) || !s.visible) continue;
            if (tab == CanvasViewTab::Input) {
                t.x.push_back(s.input.x);
                t.x.push_back(s.input.x + s.input.width * 0.5f);
                t.x.push_back(s.input.x + s.input.width);
                t.y.push_back(s.input.y);
                t.y.push_back(s.input.y + s.input.height * 0.5f);
                t.y.push_back(s.input.y + s.input.height);
            } else if (IsOutputTransformType(s.type)) {
                QRectF br = SourceOutputPolygon(s).boundingRect();
                t.x.push_back(static_cast<float>(br.left()));
                t.x.push_back(static_cast<float>(br.center().x()));
                t.x.push_back(static_cast<float>(br.right()));
                t.y.push_back(static_cast<float>(br.top()));
                t.y.push_back(static_cast<float>(br.center().y()));
                t.y.push_back(static_cast<float>(br.bottom()));
            }
        }
        return t;
    }

    bool FindBestSnapDelta(const std::vector<float>& anchors,
                           const std::vector<float>& targets,
                           float threshold,
                           float& outDelta,
                           float& outMatchedLine) {
        float bestAbs = threshold;
        bool found = false;
        for (float a : anchors) {
            for (float tgt : targets) {
                float diff = tgt - a;
                float ad = std::fabs(diff);
                if (ad < bestAbs) {
                    bestAbs = ad;
                    outDelta = diff;
                    outMatchedLine = tgt;
                    found = true;
                }
            }
        }
        return found;
    }

    // ─── GPU Vector Overlay Helpers (runs strictly on obs_graphics_thread) ──

    void DrawSolidRectGPU(float x, float y, float w, float h, const QColor& c, float alphaOverride = -1.0f) {
        gs_effect_t* solid = obs_get_base_effect(OBS_EFFECT_SOLID);
        if (!solid) return;
        gs_eparam_t* colorParam = gs_effect_get_param_by_name(solid, "color");
        vec4 col = ToVec4(c, alphaOverride);
        if (colorParam) gs_effect_set_vec4(colorParam, &col);

        while (gs_effect_loop(solid, "Solid")) {
            gs_render_start(true);
            gs_vertex2f(x, y);
            gs_vertex2f(x + w, y);
            gs_vertex2f(x, y + h);

            gs_vertex2f(x + w, y);
            gs_vertex2f(x + w, y + h);
            gs_vertex2f(x, y + h);
            gs_render_stop(GS_TRIS);
        }
    }

    void DrawSolidQuadGPU(const QPointF pts[4], const QColor& c, float alphaOverride = -1.0f) {
        gs_effect_t* solid = obs_get_base_effect(OBS_EFFECT_SOLID);
        if (!solid) return;
        gs_eparam_t* colorParam = gs_effect_get_param_by_name(solid, "color");
        vec4 col = ToVec4(c, alphaOverride);
        if (colorParam) gs_effect_set_vec4(colorParam, &col);

        while (gs_effect_loop(solid, "Solid")) {
            gs_render_start(true);
            gs_vertex2f(static_cast<float>(pts[0].x()), static_cast<float>(pts[0].y()));
            gs_vertex2f(static_cast<float>(pts[1].x()), static_cast<float>(pts[1].y()));
            gs_vertex2f(static_cast<float>(pts[3].x()), static_cast<float>(pts[3].y()));

            gs_vertex2f(static_cast<float>(pts[1].x()), static_cast<float>(pts[1].y()));
            gs_vertex2f(static_cast<float>(pts[2].x()), static_cast<float>(pts[2].y()));
            gs_vertex2f(static_cast<float>(pts[3].x()), static_cast<float>(pts[3].y()));
            gs_render_stop(GS_TRIS);
        }
    }

    void DrawSolidPolygonGPU(const QPolygonF& poly, const QColor& c, float alphaOverride = -1.0f) {
        if (poly.size() < 3) return;
        gs_effect_t* solid = obs_get_base_effect(OBS_EFFECT_SOLID);
        if (!solid) return;
        gs_eparam_t* colorParam = gs_effect_get_param_by_name(solid, "color");
        vec4 col = ToVec4(c, alphaOverride);
        if (colorParam) gs_effect_set_vec4(colorParam, &col);

        while (gs_effect_loop(solid, "Solid")) {
            gs_render_start(true);
            const QPointF& p0 = poly.at(0);
            for (int i = 1; i + 1 < poly.size(); ++i) {
                gs_vertex2f(static_cast<float>(p0.x()), static_cast<float>(p0.y()));
                gs_vertex2f(static_cast<float>(poly.at(i).x()), static_cast<float>(poly.at(i).y()));
                gs_vertex2f(static_cast<float>(poly.at(i + 1).x()), static_cast<float>(poly.at(i + 1).y()));
            }
            gs_render_stop(GS_TRIS);
        }
    }

    void DrawLineGPU(const QPointF& a, const QPointF& b, float thickness, const QColor& c, float alphaOverride = -1.0f) {
        double dx = b.x() - a.x();
        double dy = b.y() - a.y();
        double len = std::hypot(dx, dy);
        if (len < 1e-4) return;

        double nx = (-dy / len) * (thickness * 0.5);
        double ny = (dx / len) * (thickness * 0.5);

        gs_effect_t* solid = obs_get_base_effect(OBS_EFFECT_SOLID);
        if (!solid) return;
        gs_eparam_t* colorParam = gs_effect_get_param_by_name(solid, "color");
        vec4 col = ToVec4(c, alphaOverride);
        if (colorParam) gs_effect_set_vec4(colorParam, &col);

        float x0 = static_cast<float>(a.x() + nx), y0 = static_cast<float>(a.y() + ny);
        float x1 = static_cast<float>(b.x() + nx), y1 = static_cast<float>(b.y() + ny);
        float x2 = static_cast<float>(b.x() - nx), y2 = static_cast<float>(b.y() - ny);
        float x3 = static_cast<float>(a.x() - nx), y3 = static_cast<float>(a.y() - ny);

        while (gs_effect_loop(solid, "Solid")) {
            gs_render_start(true);
            gs_vertex2f(x0, y0);
            gs_vertex2f(x1, y1);
            gs_vertex2f(x3, y3);

            gs_vertex2f(x1, y1);
            gs_vertex2f(x2, y2);
            gs_vertex2f(x3, y3);
            gs_render_stop(GS_TRIS);
        }
    }

    void DrawDashedLineGPU(const QPointF& a, const QPointF& b, float thickness,
                           float dashLen, float gapLen, const QColor& c, float alphaOverride = -1.0f) {
        double dx = b.x() - a.x();
        double dy = b.y() - a.y();
        double total = std::hypot(dx, dy);
        if (total < 1e-4) return;

        double ux = dx / total;
        double uy = dy / total;
        double step = dashLen + gapLen;
        if (step <= 0.1) step = 8.0;

        for (double pos = 0.0; pos < total; pos += step) {
            double endPos = std::min(total, pos + dashLen);
            QPointF p0(a.x() + ux * pos, a.y() + uy * pos);
            QPointF p1(a.x() + ux * endPos, a.y() + uy * endPos);
            DrawLineGPU(p0, p1, thickness, c, alphaOverride);
        }
    }

    // Overlay pratinjau masking Frame di tab Canvas Input.
    // Area yang dipotong oleh mask (di luar rect mask) digelapkan dengan
    // transisi feather, sehingga hasilnya sama seperti yang tampil di Canvas
    // Output. Invert membalik area yang dipotong.
    static const char* kFrameMaskPreviewShader = R"(
uniform float4x4 ViewProj;
uniform float4 mask_rect;
uniform float4 mask_feather; // per-edge: x=left, y=top, z=right, w=bottom
uniform float mask_invert;
uniform float4 overlay_color;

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

float4 PSMaskPreview(VertDataOut v_in) : TARGET
{
    float4 mf = max(mask_feather, float4(1e-5, 1e-5, 1e-5, 1e-5));
    float aL = smoothstep(mask_rect.x - mf.x, mask_rect.x + mf.x, v_in.uv.x);
    float aR = 1.0 - smoothstep(mask_rect.z - mf.z, mask_rect.z + mf.z, v_in.uv.x);
    float aT = smoothstep(mask_rect.y - mf.y, mask_rect.y + mf.y, v_in.uv.y);
    float aB = 1.0 - smoothstep(mask_rect.w - mf.w, mask_rect.w + mf.w, v_in.uv.y);
    float mask = aL * aR * aT * aB;
    if (mask_invert > 0.5) {
        mask = 1.0 - mask;
    }
    float cover = clamp(1.0 - mask, 0.0, 1.0);
    return float4(overlay_color.rgb, overlay_color.a * cover);
}

technique Draw
{
    pass
    {
        vertex_shader = VSDefault(v_in);
        pixel_shader  = PSMaskPreview(v_in);
    }
}
)";

    void DrawFrameMaskPreviewGPU(const QRectF& rect, const InputTransform& input) {
        if (!input.HasFrameMask()) return;
        float w = static_cast<float>(rect.width());
        float h = static_cast<float>(rect.height());
        if (w <= 1.0f || h <= 1.0f) return;

        static gs_effect_t* effect = nullptr;
        if (!effect) {
            char* errStr = nullptr;
            effect = gs_effect_create(kFrameMaskPreviewShader, "frame_mask_preview", &errStr);
            if (!effect && errStr) {
                blog(LOG_WARNING, "[aeria-advanceddisplay] Failed to compile frame_mask_preview shader: %s", errStr);
            }
            if (errStr) bfree(errStr);
        }
        if (!effect) return;

        float ml = std::clamp(input.mask_left, 0.0f, w - 1.0f);
        float mt = std::clamp(input.mask_top, 0.0f, h - 1.0f);
        float mr = std::clamp(input.mask_right, 0.0f, w - ml - 1.0f);
        float mb = std::clamp(input.mask_bottom, 0.0f, h - mt - 1.0f);
        float feather = std::max(0.0f, input.mask_feather);

        vec4 maskRect;
        vec4_set(&maskRect, ml / w, mt / h, 1.0f - mr / w, 1.0f - mb / h);
        // Feather per sisi: hanya sisi yang ter-mask yang melunak.
        vec4 maskFeather;
        vec4_set(&maskFeather,
                 (ml > 0.05f ? feather : 0.0f) / w,
                 (mt > 0.05f ? feather : 0.0f) / h,
                 (mr > 0.05f ? feather : 0.0f) / w,
                 (mb > 0.05f ? feather : 0.0f) / h);
        vec4 overlayColor;
        vec4_set(&overlayColor, 0.02f, 0.02f, 0.03f, 0.82f);

        gs_eparam_t* rectParam = gs_effect_get_param_by_name(effect, "mask_rect");
        gs_eparam_t* featherParam = gs_effect_get_param_by_name(effect, "mask_feather");
        gs_eparam_t* invertParam = gs_effect_get_param_by_name(effect, "mask_invert");
        gs_eparam_t* colorParam = gs_effect_get_param_by_name(effect, "overlay_color");
        if (rectParam) gs_effect_set_vec4(rectParam, &maskRect);
        if (featherParam) gs_effect_set_vec4(featherParam, &maskFeather);
        if (invertParam) gs_effect_set_float(invertParam, input.mask_invert ? 1.0f : 0.0f);
        if (colorParam) gs_effect_set_vec4(colorParam, &overlayColor);

        const float x0 = static_cast<float>(rect.left());
        const float y0 = static_cast<float>(rect.top());
        const float x1 = static_cast<float>(rect.right());
        const float y1 = static_cast<float>(rect.bottom());

        gs_blend_state_push();
        gs_enable_blending(true);
        gs_blend_function(GS_BLEND_SRCALPHA, GS_BLEND_INVSRCALPHA);
        while (gs_effect_loop(effect, "Draw")) {
            gs_render_start(false);
            gs_texcoord(0.0f, 0.0f, 0); gs_vertex2f(x0, y0);
            gs_texcoord(1.0f, 0.0f, 0); gs_vertex2f(x1, y0);
            gs_texcoord(0.0f, 1.0f, 0); gs_vertex2f(x0, y1);
            gs_texcoord(1.0f, 0.0f, 0); gs_vertex2f(x1, y0);
            gs_texcoord(1.0f, 1.0f, 0); gs_vertex2f(x1, y1);
            gs_texcoord(0.0f, 1.0f, 0); gs_vertex2f(x0, y1);
            gs_render_stop(GS_TRIS);
        }
        gs_blend_state_pop();
    }

    void DrawCircleGPU(const QPointF& center, float radius, const QColor& fillCol, const QColor& borderCol, float borderThick) {
        constexpr int kSegs = 18;
        gs_effect_t* solid = obs_get_base_effect(OBS_EFFECT_SOLID);
        if (!solid) return;
        gs_eparam_t* colorParam = gs_effect_get_param_by_name(solid, "color");

        if (borderThick > 0.0f) {
            vec4 bVec = ToVec4(borderCol);
            if (colorParam) gs_effect_set_vec4(colorParam, &bVec);
            float outerR = radius + borderThick * 0.5f;
            while (gs_effect_loop(solid, "Solid")) {
                gs_render_start(true);
                for (int i = 0; i < kSegs; ++i) {
                    float a0 = (2.0f * 3.14159265f * i) / kSegs;
                    float a1 = (2.0f * 3.14159265f * (i + 1)) / kSegs;
                    gs_vertex2f(static_cast<float>(center.x()), static_cast<float>(center.y()));
                    gs_vertex2f(static_cast<float>(center.x()) + std::cos(a0) * outerR,
                                static_cast<float>(center.y()) + std::sin(a0) * outerR);
                    gs_vertex2f(static_cast<float>(center.x()) + std::cos(a1) * outerR,
                                static_cast<float>(center.y()) + std::sin(a1) * outerR);
                }
                gs_render_stop(GS_TRIS);
            }
        }

        vec4 fVec = ToVec4(fillCol);
        if (colorParam) gs_effect_set_vec4(colorParam, &fVec);
        while (gs_effect_loop(solid, "Solid")) {
            gs_render_start(true);
            for (int i = 0; i < kSegs; ++i) {
                float a0 = (2.0f * 3.14159265f * i) / kSegs;
                float a1 = (2.0f * 3.14159265f * (i + 1)) / kSegs;
                gs_vertex2f(static_cast<float>(center.x()), static_cast<float>(center.y()));
                gs_vertex2f(static_cast<float>(center.x()) + std::cos(a0) * radius,
                            static_cast<float>(center.y()) + std::sin(a0) * radius);
                gs_vertex2f(static_cast<float>(center.x()) + std::cos(a1) * radius,
                            static_cast<float>(center.y()) + std::sin(a1) * radius);
            }
            gs_render_stop(GS_TRIS);
        }
    }

    void DrawObsSelectionBoxGPU(const QRectF& rect,
                                const InputTransform* cropInfo,
                                bool locked,
                                bool allowRotate,
                                float pxToCanvas,
                                const QColor& selectRed,
                                const QColor& cropGreen,
                                bool showHandles = true) {
        float cropL = cropInfo ? (cropInfo->flip_h ? cropInfo->crop_right : cropInfo->crop_left) : 0.0f;
        float cropR = cropInfo ? (cropInfo->flip_h ? cropInfo->crop_left : cropInfo->crop_right) : 0.0f;
        float cropT = cropInfo ? (cropInfo->flip_v ? cropInfo->crop_bottom : cropInfo->crop_top) : 0.0f;
        float cropB = cropInfo ? (cropInfo->flip_v ? cropInfo->crop_top : cropInfo->crop_bottom) : 0.0f;

        QColor boxCol = selectRed;
        if (locked) {
            boxCol = QColor(selectRed.red() * 3 / 5, selectRed.green() + 60, selectRed.blue() + 60, 190);
        }

        float lineThick = 1.6f * pxToCanvas;
        float cropThick = 2.2f * pxToCanvas;
        float dashLen = 6.0f * pxToCanvas;
        float gapLen = 4.0f * pxToCanvas;

        // Tepi sumber yang ter-crop ditandai garis hijau putus-putus sebagai
        // penanda crop. Tidak ada garis tambahan di batas crop (tengah).
        auto drawEdge = [&](const QPointF& a, const QPointF& b, bool cropped) {
            if (cropped && !locked) {
                DrawDashedLineGPU(a, b, cropThick, dashLen, gapLen, cropGreen, 1.0f);
            } else if (locked) {
                DrawDashedLineGPU(a, b, lineThick, dashLen, gapLen, boxCol, 0.85f);
            } else {
                DrawLineGPU(a, b, lineThick, boxCol, 1.0f);
            }
        };

        drawEdge(rect.topLeft(), rect.topRight(), cropT > 0.5f);
        drawEdge(rect.topRight(), rect.bottomRight(), cropR > 0.5f);
        drawEdge(rect.bottomRight(), rect.bottomLeft(), cropB > 0.5f);
        drawEdge(rect.bottomLeft(), rect.topLeft(), cropL > 0.5f);

        // Frame masking: kotak merah tetap di ukuran asli Frame, sedangkan
        // batas masking ditandai garis hijau putus-putus yang bergerak ke dalam.
        if (cropInfo && cropInfo->HasFrameMask() && !locked) {
            float ml = std::clamp(cropInfo->mask_left, 0.0f, std::max(0.0f, static_cast<float>(rect.width()) - 1.0f));
            float mt = std::clamp(cropInfo->mask_top, 0.0f, std::max(0.0f, static_cast<float>(rect.height()) - 1.0f));
            float mr = std::clamp(cropInfo->mask_right, 0.0f, std::max(0.0f, static_cast<float>(rect.width()) - ml - 1.0f));
            float mb = std::clamp(cropInfo->mask_bottom, 0.0f, std::max(0.0f, static_cast<float>(rect.height()) - mt - 1.0f));
            QRectF maskRect(rect.left() + ml, rect.top() + mt,
                            std::max(1.0f, static_cast<float>(rect.width()) - ml - mr),
                            std::max(1.0f, static_cast<float>(rect.height()) - mt - mb));
            float maskThick = 1.8f * pxToCanvas;
            // Hanya gambar sisi yang benar-benar ter-mask. Sisi tanpa inset tidak
            // perlu garis hijau karena batasnya tetap di tepi asli Frame.
            if (cropInfo->mask_top > 0.05f)
                DrawDashedLineGPU(maskRect.topLeft(), maskRect.topRight(), maskThick, dashLen, gapLen, cropGreen, 1.0f);
            if (cropInfo->mask_right > 0.05f)
                DrawDashedLineGPU(maskRect.topRight(), maskRect.bottomRight(), maskThick, dashLen, gapLen, cropGreen, 1.0f);
            if (cropInfo->mask_bottom > 0.05f)
                DrawDashedLineGPU(maskRect.bottomRight(), maskRect.bottomLeft(), maskThick, dashLen, gapLen, cropGreen, 1.0f);
            if (cropInfo->mask_left > 0.05f)
                DrawDashedLineGPU(maskRect.bottomLeft(), maskRect.topLeft(), maskThick, dashLen, gapLen, cropGreen, 1.0f);
        }

        if (locked || !showHandles) return;

        float hs = 7.0f * pxToCanvas;
        float bdr = 1.0f * pxToCanvas;
        QColor handleBorder(25, 0, 0);
        auto drawHandle = [&](double x, double y) {
            DrawSolidRectGPU(static_cast<float>(x) - hs * 0.5f - bdr * 0.5f,
                             static_cast<float>(y) - hs * 0.5f - bdr * 0.5f,
                             hs + bdr, hs + bdr, handleBorder, 1.0f);
            DrawSolidRectGPU(static_cast<float>(x) - hs * 0.5f,
                             static_cast<float>(y) - hs * 0.5f,
                             hs, hs, selectRed, 1.0f);
        };

        drawHandle(rect.left(), rect.top());
        drawHandle(rect.center().x(), rect.top());
        drawHandle(rect.right(), rect.top());
        drawHandle(rect.right(), rect.center().y());
        drawHandle(rect.right(), rect.bottom());
        drawHandle(rect.center().x(), rect.bottom());
        drawHandle(rect.left(), rect.bottom());
        drawHandle(rect.left(), rect.center().y());

        if (allowRotate) {
            QPointF topMid(rect.center().x(), rect.top());
            QPointF rotCenter(rect.center().x(), rect.top() - kRotateStalkPx * pxToCanvas);
            DrawLineGPU(topMid, rotCenter, lineThick, selectRed, 1.0f);
            DrawCircleGPU(rotCenter, 4.5f * pxToCanvas, selectRed, handleBorder, bdr);
        }
    }
}

InteractiveViewport::InteractiveViewport(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_PaintOnScreen);
    setAttribute(Qt::WA_NoSystemBackground);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setAttribute(Qt::WA_DontCreateNativeAncestors);
    setAttribute(Qt::WA_NativeWindow);

    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);

    SyncRenderState();

    connect(&DisplayModel::Instance(), &DisplayModel::ActiveCanvasChanged, this, [this](const std::string&) {
        selected_corner_indices_.clear();
        selected_grid_indices_.clear();
        last_point_source_id_.clear();
        ZoomFit();
        SyncRenderState();
    });
    connect(&DisplayModel::Instance(), &DisplayModel::SourceTransformChanged, this, [this](const std::string&) {
        SyncRenderState();
    });
    connect(&DisplayModel::Instance(), &DisplayModel::SourceListChanged, this, [this]() {
        SyncRenderState();
    });
    connect(&DisplayModel::Instance(), &DisplayModel::ConfigChanged, this, [this]() {
        SyncRenderState();
    });
    connect(&DisplayModel::Instance(), &DisplayModel::TabChanged, this, [this](CanvasViewTab) {
        selected_corner_indices_.clear();
        selected_grid_indices_.clear();
        SyncRenderState();
    });
    connect(&DisplayModel::Instance(), &DisplayModel::EditModeChanged, this, [this](OutputEditMode) {
        selected_corner_indices_.clear();
        selected_grid_indices_.clear();
        SyncRenderState();
    });
    connect(&DisplayModel::Instance(), &DisplayModel::SelectedSourceChanged, this, [this](const std::string& sid) {
        if (sid != last_point_source_id_) {
            selected_corner_indices_.clear();
            selected_grid_indices_.clear();
            last_point_source_id_ = sid;
        }
        SyncRenderState();
    });
}

InteractiveViewport::~InteractiveViewport() {
    ShutdownDisplay();
}

void InteractiveViewport::DestroyLabelTexturesLocked() {
    for (auto& kv : label_textures_) {
        if (kv.second.tex) {
            gs_texture_destroy(kv.second.tex);
            kv.second.tex = nullptr;
        }
    }
    label_textures_.clear();
}

void InteractiveViewport::DestroyDisplay() {
    if (display_) {
        obs_display_remove_draw_callback(display_, DrawCallback, this);
        obs_display_destroy(display_);
        display_ = nullptr;
    }

    if (!label_textures_.empty()) {
        obs_enter_graphics();
        DestroyLabelTexturesLocked();
        obs_leave_graphics();
    }
}

void InteractiveViewport::ShutdownDisplay() {
    destroying_ = true;
    if (watched_window_) {
        watched_window_->removeEventFilter(this);
        disconnect(watched_window_, nullptr, this, nullptr);
        watched_window_.clear();
    }
    DestroyDisplay();
}

QSize InteractiveViewport::GetPixelSize() const {
    qreal dpr = devicePixelRatioF();
    return QSize(std::max(1, static_cast<int>(std::round(width() * dpr))),
                 std::max(1, static_cast<int>(std::round(height() * dpr))));
}

void InteractiveViewport::EnsureWindowFilter() {
    if (destroying_) return;

    QWindow* wh = windowHandle();
    if (!wh) {
        winId();
        wh = windowHandle();
    }
    if (!wh || wh == watched_window_) return;

    if (watched_window_) {
        watched_window_->removeEventFilter(this);
        disconnect(watched_window_, nullptr, this, nullptr);
    }
    watched_window_ = wh;
    wh->installEventFilter(this);

    connect(wh, &QWindow::visibleChanged, this, [this](bool visible) {
        if (destroying_) return;
        if (visible && !display_) {
            CreateDisplay();
        } else if (display_) {
            obs_display_set_enabled(display_, visible);
            if (visible && width() > 0 && height() > 0) {
                QSize ps = GetPixelSize();
                obs_display_resize(display_, static_cast<uint32_t>(ps.width()), static_cast<uint32_t>(ps.height()));
                SyncRenderState();
            }
        }
    });
    connect(wh, &QWindow::screenChanged, this, [this](QScreen*) {
        if (destroying_) return;
        if (display_ && width() > 0 && height() > 0) {
            QSize ps = GetPixelSize();
            obs_display_resize(display_, static_cast<uint32_t>(ps.width()), static_cast<uint32_t>(ps.height()));
            obs_display_update_color_space(display_);
        }
        SyncRenderState();
    });
}

void InteractiveViewport::CreateDisplay() {
    if (display_ || destroying_ || !isVisible() || width() <= 0 || height() <= 0) {
        return;
    }

    EnsureWindowFilter();
    QWindow* wh = windowHandle();
    if (!wh || !wh->isExposed()) {
        return;
    }

    WId wid = winId();
    if (!wid) {
        return;
    }

    SyncRenderState();
    uint32_t bgCol = 0;
    {
        std::lock_guard<std::mutex> lock(render_state_mutex_);
        bgCol = ColorToObsAbgr(render_state_.workspaceBg);
    }

    QSize ps = GetPixelSize();
    gs_init_data info = {};
    info.cx = static_cast<uint32_t>(ps.width());
    info.cy = static_cast<uint32_t>(ps.height());
    info.format = GS_BGRA;
    info.zsformat = GS_ZS_NONE;
    info.num_backbuffers = 2;
#ifdef _WIN32
    info.window.hwnd = reinterpret_cast<HWND>(wid);
#elif __APPLE__
    info.window.view = reinterpret_cast<id>(wid);
#else
    info.window.id = wid;
#endif

    display_ = obs_display_create(&info, bgCol);
    if (display_) {
        obs_display_add_draw_callback(display_, DrawCallback, this);
        obs_display_set_enabled(display_, isVisible() && wh->isExposed());
    }
}

void InteractiveViewport::SyncRenderState() {
    const QPalette pal = palette();
    const QColor winCol = pal.color(QPalette::Window);
    const bool isLight = (winCol.lightness() > 128);
    QColor workBg = isLight ? winCol.darker(108) : winCol.darker(125);
    QColor borderCol = pal.color(QPalette::Mid);
    QColor baseCol = pal.color(QPalette::Base);
    QColor badgeBg(baseCol.red(), baseCol.green(), baseCol.blue(), 220);
    QColor badgeText = pal.color(QPalette::Text);

    QColor selRed, cropGreen, pinBlue;
    GetObsAccessibilityColors(selRed, cropGreen, pinBlue);

    bool bgChanged = false;
    uint32_t newBgAbgr = ColorToObsAbgr(workBg);

    {
        std::lock_guard<std::mutex> lock(render_state_mutex_);
        bgChanged = (render_state_.workspaceBg != workBg);
        render_state_.zoom = zoom_;
        render_state_.panX = static_cast<float>(pan_offset_.x());
        render_state_.panY = static_cast<float>(pan_offset_.y());
        render_state_.dpr = static_cast<float>(std::max(1.0, devicePixelRatioF()));
        render_state_.selectedId = DisplayModel::Instance().GetSelectedSourceId();
        render_state_.selectedIds = DisplayModel::Instance().GetSelectedSourceIds();
        if (render_state_.selectedIds.empty() && !render_state_.selectedId.empty()) {
            render_state_.selectedIds.push_back(render_state_.selectedId);
        }
        render_state_.selectedCorners.assign(selected_corner_indices_.begin(), selected_corner_indices_.end());
        render_state_.selectedGridPts.assign(selected_grid_indices_.begin(), selected_grid_indices_.end());
        render_state_.selectedMaskPts.assign(selected_mask_point_indices_.begin(), selected_mask_point_indices_.end());
        render_state_.activePin = active_pin_index_;
        render_state_.activeGrid = active_grid_index_;
        render_state_.activeMaskPoint = active_mask_point_index_;
        render_state_.marqueeActive = marquee_active_;
        render_state_.marqueeRect = marquee_rect_canvas_;
        render_state_.activeTab = DisplayModel::Instance().GetActiveTab();
        render_state_.editMode = DisplayModel::Instance().GetEditMode();
        render_state_.snapEnabled = DisplayModel::Instance().IsSnappingEnabled();
        render_state_.snapX = active_snap_x_;
        render_state_.snapY = active_snap_y_;
        render_state_.workspaceBg = workBg;
        render_state_.canvasBorder = borderCol;
        render_state_.selectRed = selRed;
        render_state_.cropGreen = cropGreen;
        render_state_.pinBlue = pinBlue;
        render_state_.badgeBg = badgeBg;
        render_state_.badgeBorder = borderCol;
        render_state_.badgeText = badgeText;
    }

    if (bgChanged && display_) {
        obs_display_set_background_color(display_, newBgAbgr);
    }
}

void InteractiveViewport::RefreshTheme() {
    {
        std::lock_guard<std::mutex> lock(render_state_mutex_);
        invalidate_label_cache_ = true;
    }
    SyncRenderState();
}

void InteractiveViewport::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    EnsureWindowFilter();
    CreateDisplay();
    if (display_) {
        obs_display_set_enabled(display_, true);
        if (width() > 0 && height() > 0) {
            QSize ps = GetPixelSize();
            obs_display_resize(display_, static_cast<uint32_t>(ps.width()), static_cast<uint32_t>(ps.height()));
        }
    }
    RefreshTheme();
}

void InteractiveViewport::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    if (display_) {
        obs_display_set_enabled(display_, false);
    }
}

void InteractiveViewport::paintEvent(QPaintEvent* event) {
    Q_UNUSED(event);
    EnsureWindowFilter();
    CreateDisplay();
}

void InteractiveViewport::moveEvent(QMoveEvent* event) {
    QWidget::moveEvent(event);
    if (display_) {
        obs_display_update_color_space(display_);
    }
}

void InteractiveViewport::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    EnsureWindowFilter();
    if (!display_) {
        CreateDisplay();
    } else if (isVisible() && width() > 0 && height() > 0) {
        QWindow* wh = windowHandle();
        if (wh && wh->isExposed()) {
            QSize ps = GetPixelSize();
            obs_display_resize(display_, static_cast<uint32_t>(ps.width()), static_cast<uint32_t>(ps.height()));
        }
    }
    if (zoom_ <= 1.0f && drag_mode_ == DragMode::None) {
        ZoomFit();
    } else {
        SyncRenderState();
    }
}

void InteractiveViewport::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange) {
        RefreshTheme();
    }
}

bool InteractiveViewport::eventFilter(QObject* watched, QEvent* event) {
    if (watched == watched_window_ && !destroying_) {
        if (event->type() == QEvent::Expose) {
            if (watched_window_ && watched_window_->isExposed()) {
                if (!display_) {
                    CreateDisplay();
                } else {
                    obs_display_set_enabled(display_, isVisible());
                    if (isVisible() && width() > 0 && height() > 0) {
                        QSize ps = GetPixelSize();
                        obs_display_resize(display_, static_cast<uint32_t>(ps.width()), static_cast<uint32_t>(ps.height()));
                    }
                }
            } else if (display_) {
                obs_display_set_enabled(display_, false);
            }
        } else if (event->type() == QEvent::PlatformSurface) {
            auto* surfEvent = static_cast<QPlatformSurfaceEvent*>(event);
            if (surfEvent->surfaceEventType() == QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed) {
                DestroyDisplay();
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

bool InteractiveViewport::nativeEvent(const QByteArray&, void* message, qintptr* result) {
#ifdef _WIN32
    const MSG* msg = static_cast<const MSG*>(message);
    if (msg) {
        if (msg->message == WM_ERASEBKGND) {
            if (!display_) {
                RECT rc;
                GetClientRect(msg->hwnd, &rc);
                QColor bg;
                {
                    std::lock_guard<std::mutex> lock(render_state_mutex_);
                    bg = render_state_.workspaceBg;
                }
                HBRUSH br = CreateSolidBrush(RGB(bg.red(), bg.green(), bg.blue()));
                if (br) {
                    FillRect(reinterpret_cast<HDC>(msg->wParam), &rc, br);
                    DeleteObject(br);
                }
            }
            if (result) *result = 1;
            return true;
        }
        if (msg->message == WM_DISPLAYCHANGE && display_) {
            obs_display_update_color_space(display_);
        }
    }
#else
    (void)message;
    (void)result;
#endif
    return false;
}

InteractiveViewport::CachedLabelTex& InteractiveViewport::GetOrCreateLabelTexture(
    const std::string& key,
    const QString& text,
    int logicalW,
    int logicalH,
    float dpr,
    const QColor& bg,
    const QColor& border,
    const QColor& fg,
    bool circle)
{
    auto it = label_textures_.find(key);
    if (it != label_textures_.end() && it->second.tex) {
        return it->second;
    }

    uint32_t pw = static_cast<uint32_t>(std::max(4, static_cast<int>(std::round(logicalW * dpr))));
    uint32_t ph = static_cast<uint32_t>(std::max(4, static_cast<int>(std::round(logicalH * dpr))));

    QImage img(static_cast<int>(pw), static_cast<int>(ph), QImage::Format_RGBA8888);
    img.fill(Qt::transparent);

    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    p.scale(dpr, dpr);

    QRectF r(0.75, 0.75, logicalW - 1.5, logicalH - 1.5);
    p.setBrush(bg);
    p.setPen(QPen(border, 1.2));
    if (circle) {
        p.drawEllipse(r);
    } else {
        p.drawRoundedRect(r, 3.0, 3.0);
    }

    p.setPen(fg);
    QFont f = font();
    f.setBold(true);
    f.setPointSizeF(circle ? 7.5 : 8.5);
    p.setFont(f);
    p.drawText(QRectF(0, 0, logicalW, logicalH), Qt::AlignCenter, text);
    p.end();

    const uint8_t* dataPtr = img.constBits();
    CachedLabelTex entry;
    entry.tex = gs_texture_create(pw, ph, GS_RGBA, 1, &dataPtr, 0);
    entry.w = pw;
    entry.h = ph;
    label_textures_[key] = entry;
    return label_textures_[key];
}

void InteractiveViewport::DrawCallback(void* param, uint32_t cx, uint32_t cy) {
    auto* self = static_cast<InteractiveViewport*>(param);
    if (self && !self->destroying_) {
        self->RenderOnGraphicsThread(cx, cy);
    }
}

void InteractiveViewport::RenderOnGraphicsThread(uint32_t cx, uint32_t cy) {
    if (cx == 0 || cy == 0) return;

    RenderState st;
    bool needCacheClear = false;
    {
        std::lock_guard<std::mutex> lock(render_state_mutex_);
        st = render_state_;
        needCacheClear = invalidate_label_cache_;
        invalidate_label_cache_ = false;
    }

    if (needCacheClear) {
        DestroyLabelTexturesLocked();
    }

    gs_ortho(0.0f, static_cast<float>(cx), 0.0f, static_cast<float>(cy), -100.0f, 100.0f);

    gs_blend_state_push();
    gs_reset_blend_state();

    auto* activePtr = DisplayModel::Instance().GetActiveCanvas();
    VirtualCanvas canvas;
    if (!activePtr || !DisplayModel::Instance().GetCanvasSnapshot(activePtr->id, canvas)) {
        auto& emptyTex = GetOrCreateLabelTexture(
            "__no_canvas__", "No Virtual Canvas — Click '+' to create one",
            320, 34, st.dpr, st.badgeBg, st.badgeBorder, st.badgeText, false);
        if (emptyTex.tex) {
            gs_effect_t* defFx = obs_get_base_effect(OBS_EFFECT_DEFAULT);
            if (defFx) {
                gs_matrix_push();
                gs_matrix_translate3f((cx - emptyTex.w) * 0.5f, (cy - emptyTex.h) * 0.5f, 0.0f);
                gs_eparam_t* imgParam = gs_effect_get_param_by_name(defFx, "image");
                if (imgParam) gs_effect_set_texture(imgParam, emptyTex.tex);
                while (gs_effect_loop(defFx, "Draw")) {
                    gs_draw_sprite(emptyTex.tex, 0, emptyTex.w, emptyTex.h);
                }
                gs_matrix_pop();
            }
        }
        gs_blend_state_pop();
        return;
    }

    float cw = static_cast<float>(canvas.width > 0 ? canvas.width : 1920);
    float ch = static_cast<float>(canvas.height > 0 ? canvas.height : 1080);
    float pxToCanvas = 1.0f / std::max(0.05f, st.zoom);
    float invDprZoom = 1.0f / std::max(0.05f, st.zoom * st.dpr);

    auto drawSpriteLabel = [&](const std::string& key, const QString& text, const QPointF& centerCanvas,
                               int logW, int logH, const QColor& bg, const QColor& bdr, const QColor& fg, bool circle) {
        auto& texEntry = GetOrCreateLabelTexture(key, text, logW, logH, st.dpr, bg, bdr, fg, circle);
        if (!texEntry.tex) return;
        gs_effect_t* defFx = obs_get_base_effect(OBS_EFFECT_DEFAULT);
        if (!defFx) return;

        gs_matrix_push();
        gs_matrix_translate3f(static_cast<float>(centerCanvas.x()) - (logW * 0.5f) * pxToCanvas,
                              static_cast<float>(centerCanvas.y()) - (logH * 0.5f) * pxToCanvas, 0.0f);
        gs_matrix_scale3f(invDprZoom, invDprZoom, 1.0f);
        gs_eparam_t* imgParam = gs_effect_get_param_by_name(defFx, "image");
        if (imgParam) gs_effect_set_texture(imgParam, texEntry.tex);
        while (gs_effect_loop(defFx, "Draw")) {
            gs_draw_sprite(texEntry.tex, 0, texEntry.w, texEntry.h);
        }
        gs_matrix_pop();
    };

    gs_matrix_push();
    gs_matrix_translate3f(st.panX * st.dpr, st.panY * st.dpr, 0.0f);
    gs_matrix_scale3f(st.zoom * st.dpr, st.zoom * st.dpr, 1.0f);

    // 1. Pure black canvas background (OBS Preview style)
    DrawSolidRectGPU(0.0f, 0.0f, cw, ch, QColor(0, 0, 0), 1.0f);

    // 2. Render GPU Video Composition via OBS Graphics Pipeline (no CPU readback)
    if (!canvas.sources.empty()) {
        if (st.activeTab == CanvasViewTab::Input) {
            // Clip rendering to canvas bounds so sources don't bleed outside the canvas area
            int scissorX = static_cast<int>(std::floor(st.panX * st.dpr));
            int scissorY = static_cast<int>(std::floor(st.panY * st.dpr));
            int scissorW = static_cast<int>(std::ceil(cw * st.zoom * st.dpr));
            int scissorH = static_cast<int>(std::ceil(ch * st.zoom * st.dpr));
            // Clamp scissor to viewport bounds
            int vpLeft   = std::max(0, scissorX);
            int vpTop    = std::max(0, scissorY);
            int vpRight  = std::min(static_cast<int>(cx), scissorX + scissorW);
            int vpBottom = std::min(static_cast<int>(cy), scissorY + scissorH);
            gs_rect scissor{};
            bool hasScissor = false;
            if (vpRight > vpLeft && vpBottom > vpTop) {
                scissor.x = vpLeft;
                scissor.y = vpTop;
                scissor.cx = static_cast<uint32_t>(vpRight - vpLeft);
                scissor.cy = static_cast<uint32_t>(vpBottom - vpTop);
                gs_set_scissor_rect(&scissor);
                hasScissor = true;
            }
            CanvasSourceObs::RenderCanvasInputPreview(canvas.id, hasScissor ? &scissor : nullptr);
            gs_set_scissor_rect(nullptr); // clear scissor
        } else {
            CanvasSourceObs::RenderCanvasOutputPreview(canvas.id, canvas.width, canvas.height);
        }
    }

    gs_reset_blend_state();

    // 3. Neutral canvas boundary frame (no bright red outer border)
    float bdrThick = 1.0f * pxToCanvas;
    DrawLineGPU(QPointF(0, 0), QPointF(cw, 0), bdrThick, st.canvasBorder, 0.9f);
    DrawLineGPU(QPointF(cw, 0), QPointF(cw, ch), bdrThick, st.canvasBorder, 0.9f);
    DrawLineGPU(QPointF(cw, ch), QPointF(0, ch), bdrThick, st.canvasBorder, 0.9f);
    DrawLineGPU(QPointF(0, ch), QPointF(0, 0), bdrThick, st.canvasBorder, 0.9f);

    // 4. Vector UI Overlays (Frames, OBS Transform Box, Crop Lines, Rotate Handle, Edit Point Pins)
    auto isSelectedId = [&st](const std::string& id) {
        return IsIdInList(st.selectedIds, id) || (!st.selectedId.empty() && st.selectedId == id);
    };

    auto frames = canvas.GetFrames();
    if (st.activeTab == CanvasViewTab::Input) {
        std::vector<const CanvasSource*> selectedInputs;
        std::vector<const CanvasSource*> selectedFrames;
        auto inputs = canvas.GetInputSources();

        for (auto* frame : frames) {
            if (!frame || !frame->visible) continue;
            bool isSel = isSelectedId(frame->id);
            if (isSel) selectedFrames.push_back(frame);
            QRectF fr(frame->input.x, frame->input.y, frame->input.width, frame->input.height);

            DrawSolidRectGPU(static_cast<float>(fr.x()), static_cast<float>(fr.y()),
                             static_cast<float>(fr.width()), static_cast<float>(fr.height()),
                             QColor(255, 255, 255), isSel ? 0.07f : 0.03f);

            // Preview masking: area Frame yang terpotong mask digelapkan di
            // Canvas Input, mengikuti inset + feather + invert dari Output.
            DrawFrameMaskPreviewGPU(fr, frame->input);

            if (!isSel) {
                float ut = 1.2f * pxToCanvas;
                DrawLineGPU(fr.topLeft(), fr.topRight(), ut, st.canvasBorder, 0.95f);
                DrawLineGPU(fr.topRight(), fr.bottomRight(), ut, st.canvasBorder, 0.95f);
                DrawLineGPU(fr.bottomRight(), fr.bottomLeft(), ut, st.canvasBorder, 0.95f);
                DrawLineGPU(fr.bottomLeft(), fr.topLeft(), ut, st.canvasBorder, 0.95f);
            }

            if (isSel) {
                QString labelText = QString::fromStdString(frame->name);
                if (frame->locked) labelText += " *";
                std::string key = "frm_" + frame->id + "_" + labelText.toStdString() + "_s";
                drawSpriteLabel(key, labelText, fr.center(), 108, 24,
                                st.badgeBg, st.selectRed, st.badgeText, false);
            }
        }

        for (auto* src : inputs) {
            // TestCard tidak punya ukuran sendiri, jadi tanpa selection box.
            if (src && src->visible && !IsTestCardType(src->type) && isSelectedId(src->id)) {
                selectedInputs.push_back(src);
            }
        }

        size_t totalSel = selectedFrames.size() + selectedInputs.size();
        bool showIndivHandles = (totalSel == 1);

        for (auto* frame : selectedFrames) {
            QRectF fr(frame->input.x, frame->input.y, frame->input.width, frame->input.height);
            DrawObsSelectionBoxGPU(fr, &frame->input, frame->locked, false, pxToCanvas,
                                   st.selectRed, st.cropGreen, showIndivHandles);
        }

        for (auto* selIn : selectedInputs) {
            gs_matrix_push();
            float cxSrc = selIn->input.x + selIn->input.width * 0.5f;
            float cySrc = selIn->input.y + selIn->input.height * 0.5f;
            gs_matrix_translate3f(cxSrc, cySrc, 0.0f);
            if (std::fabs(selIn->input.rotation) > 0.01f) {
                gs_matrix_rotaa4f(0.0f, 0.0f, 1.0f, RAD(selIn->input.rotation));
            }
            QRectF localRect(-selIn->input.width * 0.5f, -selIn->input.height * 0.5f,
                             selIn->input.width, selIn->input.height);
            DrawObsSelectionBoxGPU(localRect, &selIn->input, selIn->locked, true,
                                   pxToCanvas, st.selectRed, st.cropGreen, showIndivHandles);
            gs_matrix_pop();
            // Penanda crop tidak digambar sebagai garis di tengah (batas crop).
            // Sebagai gantinya, tepi sumber yang ter-crop ditandai garis hijau
            // putus-putus langsung di tepi kotak sumber (lihat DrawObsSelectionBoxGPU).
        }

        if (totalSel > 1) {
            QRectF groupBbox;
            bool allowGroupRotate = false;
            if (ComputeInputGroupBBox(canvas, st.selectedIds, false, groupBbox, allowGroupRotate)) {
                bool anyUnlocked = false;
                for (auto* f : selectedFrames) if (!f->locked) anyUnlocked = true;
                for (auto* s : selectedInputs) if (!s->locked) anyUnlocked = true;
                DrawObsSelectionBoxGPU(groupBbox, nullptr, !anyUnlocked, allowGroupRotate,
                                       pxToCanvas, st.selectRed, st.cropGreen, true);
            }
        }

        // TestCard: label & pola kini dirender langsung ke komposit (RenderTestCard),
        // jadi tidak ada overlay label tambahan di viewport.
    } else {
        // Canvas Output overlays
        std::vector<const CanvasSource*> selectedOutFrames;
        std::vector<const CanvasSource*> selectedOutMasks;
        std::vector<const CanvasSource*> selectedOutputs;
        for (auto* frame : frames) {
            if (!frame || !frame->visible) continue;
            bool isSel = isSelectedId(frame->id);
            if (isSel) {
                selectedOutFrames.push_back(frame);
                selectedOutputs.push_back(frame);
            }

            QPointF cPts[4];
            QPointF center(0, 0);
            float minX = frame->output.corners[0].x, maxX = minX;
            float minY = frame->output.corners[0].y, maxY = minY;
            for (int i = 0; i < 4; ++i) {
                cPts[i] = QPointF(frame->output.corners[i].x, frame->output.corners[i].y);
                center += cPts[i];
                minX = std::min(minX, frame->output.corners[i].x);
                maxX = std::max(maxX, frame->output.corners[i].x);
                minY = std::min(minY, frame->output.corners[i].y);
                maxY = std::max(maxY, frame->output.corners[i].y);
            }
            center *= 0.25;

            DrawSolidQuadGPU(cPts, QColor(255, 255, 255), isSel ? 0.05f : 0.025f);

            QColor outlineCol = isSel ? st.selectRed : st.canvasBorder;
            float outThick = (isSel ? 1.8f : 1.2f) * pxToCanvas;
            for (int i = 0; i < 4; ++i) {
                if (frame->locked && isSel) {
                    DrawDashedLineGPU(cPts[i], cPts[(i + 1) % 4], outThick, 6.0f * pxToCanvas, 4.0f * pxToCanvas, outlineCol, 0.85f);
                } else {
                    DrawLineGPU(cPts[i], cPts[(i + 1) % 4], outThick, outlineCol, 1.0f);
                }
            }

            if (frame->output.subdivisionX > 1 || frame->output.subdivisionY > 1) {
                int sx = std::max(1, frame->output.subdivisionX);
                int sy = std::max(1, frame->output.subdivisionY);
                int colPts = sx + 1;
                int rowPts = sy + 1;
                if (static_cast<int>(frame->output.grid_points.size()) == colPts * rowPts) {
                    float gThick = 1.0f * pxToCanvas;
                    float gd = 5.0f * pxToCanvas, gg = 4.0f * pxToCanvas;
                    for (int r = 0; r < rowPts; ++r) {
                        for (int c = 0; c < colPts - 1; ++c) {
                            QPointF p1(frame->output.grid_points[r * colPts + c].x, frame->output.grid_points[r * colPts + c].y);
                            QPointF p2(frame->output.grid_points[r * colPts + c + 1].x, frame->output.grid_points[r * colPts + c + 1].y);
                            DrawDashedLineGPU(p1, p2, gThick, gd, gg, st.badgeText, 0.45f);
                        }
                    }
                    for (int c = 0; c < colPts; ++c) {
                        for (int r = 0; r < rowPts - 1; ++r) {
                            QPointF p1(frame->output.grid_points[r * colPts + c].x, frame->output.grid_points[r * colPts + c].y);
                            QPointF p2(frame->output.grid_points[(r + 1) * colPts + c].x, frame->output.grid_points[(r + 1) * colPts + c].y);
                            DrawDashedLineGPU(p1, p2, gThick, gd, gg, st.badgeText, 0.45f);
                        }
                    }
                }
            }

            if (isSel) {
                QString labelText = QString::fromStdString(frame->name);
                if (frame->locked) labelText += " *";
                std::string key = "out_" + frame->id + "_" + labelText.toStdString() + "_s";
                drawSpriteLabel(key, labelText, center, 108, 24,
                                st.badgeBg, st.selectRed, st.badgeText, false);
            }
        }

        // Output Masking (MSK): gambar bentuk mask di ruang Canvas Output.
        auto outputMasks = canvas.GetOutputMasks();
        for (auto* mask : outputMasks) {
            if (!mask || !mask->visible) continue;
            bool isSel = isSelectedId(mask->id);
            if (isSel) {
                selectedOutMasks.push_back(mask);
                selectedOutputs.push_back(mask);
            }

            QPolygonF poly = OutputMaskPolygon(*mask);
            if (poly.size() < 2) continue;

            if (poly.size() >= 3) {
                DrawSolidPolygonGPU(poly, QColor(255, 190, 60), isSel ? 0.06f : 0.025f);
            }

            QColor maskOutline = isSel ? st.selectRed : QColor(255, 190, 60);
            float maskThick = (isSel ? 1.8f : 1.3f) * pxToCanvas;
            int n = static_cast<int>(poly.size());
            for (int i = 0; i < n; ++i) {
                if (mask->locked && isSel) {
                    DrawDashedLineGPU(poly.at(i), poly.at((i + 1) % n), maskThick,
                                      6.0f * pxToCanvas, 4.0f * pxToCanvas, maskOutline, 0.9f);
                } else {
                    DrawLineGPU(poly.at(i), poly.at((i + 1) % n), maskThick, maskOutline, 0.95f);
                }
            }

            if (isSel) {
                QRectF br = poly.boundingRect();
                QString labelText = "MSK - " + QString::fromStdString(mask->name);
                if (mask->locked) labelText += " *";
                if (mask->output_mask.invert) labelText += " (invert)";
                std::string key = "msk_" + mask->id + "_" + labelText.toStdString() + "_s";
                drawSpriteLabel(key, labelText, br.center(), 132, 24,
                                st.badgeBg, QColor(255, 190, 60), st.badgeText, false);
            }
        }

        if (st.editMode == OutputEditMode::EditPoint) {
            for (auto* frame : selectedOutFrames) {
                if (frame->id != st.selectedId || frame->locked) continue;
                QPointF cPts[4];
                for (int i = 0; i < 4; ++i) {
                    cPts[i] = QPointF(frame->output.corners[i].x, frame->output.corners[i].y);
                }
                if (frame->output.subdivisionX > 1 || frame->output.subdivisionY > 1) {
                    int sx = std::max(1, frame->output.subdivisionX);
                    int sy = std::max(1, frame->output.subdivisionY);
                    int total = static_cast<int>(frame->output.grid_points.size());
                    for (int idx = 0; idx < total; ++idx) {
                        if (IsGridCornerIndexXY(idx, sx, sy)) continue;
                        QPointF gpt(frame->output.grid_points[idx].x, frame->output.grid_points[idx].y);
                        bool isGridSel = (st.activeGrid == idx) ||
                                         (std::find(st.selectedGridPts.begin(), st.selectedGridPts.end(), idx) != st.selectedGridPts.end());
                        if (isGridSel) {
                            DrawCircleGPU(gpt, 5.0f * pxToCanvas, QColor(255, 255, 255), st.pinBlue, 1.4f * pxToCanvas);
                        } else {
                            DrawCircleGPU(gpt, 4.5f * pxToCanvas, st.badgeBg, st.badgeText, 1.2f * pxToCanvas);
                        }
                    }
                }
                for (int i = 0; i < 4; ++i) {
                    bool isCornerSel = (st.activePin == i) ||
                                       (std::find(st.selectedCorners.begin(), st.selectedCorners.end(), i) != st.selectedCorners.end());
                    if (isCornerSel) {
                        DrawCircleGPU(cPts[i], 5.5f * pxToCanvas, QColor(255, 255, 255), st.pinBlue, 1.5f * pxToCanvas);
                    } else {
                        DrawCircleGPU(cPts[i], 5.0f * pxToCanvas, st.pinBlue, QColor(235, 242, 255), 1.2f * pxToCanvas);
                    }
                }
            }

            // MSK edit point pins.
            for (auto* mask : selectedOutMasks) {
                if (mask->id != st.selectedId || mask->locked) continue;
                if (mask->output_mask.shape != MaskShape::Circle) {
                    int nPts = static_cast<int>(mask->output_mask.points.size());
                    for (int i = 0; i < nPts; ++i) {
                        QPointF pt = OutputMaskLocalToCanvas(mask->output, mask->output_mask.points[i]);
                        bool isPtSel = (st.activeMaskPoint == i) ||
                                       (std::find(st.selectedMaskPts.begin(), st.selectedMaskPts.end(), i) != st.selectedMaskPts.end());
                        if (isPtSel) {
                            DrawCircleGPU(pt, 5.5f * pxToCanvas, QColor(255, 255, 255),
                                          QColor(255, 190, 60), 1.5f * pxToCanvas);
                        } else {
                            DrawCircleGPU(pt, 5.0f * pxToCanvas, QColor(255, 190, 60),
                                          QColor(255, 245, 220), 1.2f * pxToCanvas);
                        }
                    }
                } else {
                    for (int i = 0; i < 4; ++i) {
                        QPointF pt(mask->output.corners[i].x, mask->output.corners[i].y);
                        bool isCornerSel = (st.activePin == i);
                        if (isCornerSel) {
                            DrawCircleGPU(pt, 5.5f * pxToCanvas, QColor(255, 255, 255),
                                          QColor(255, 190, 60), 1.5f * pxToCanvas);
                        } else {
                            DrawCircleGPU(pt, 5.0f * pxToCanvas, QColor(255, 190, 60),
                                          QColor(255, 245, 220), 1.2f * pxToCanvas);
                        }
                    }
                }
            }
        } else if (!selectedOutputs.empty()) {
            bool anyUnlocked = false;
            for (auto* s : selectedOutputs) {
                if (!s->locked) anyUnlocked = true;
            }
            if (selectedOutputs.size() == 1) {
                auto* src = selectedOutputs[0];
                QRectF bbox = SourceOutputPolygon(*src).boundingRect();
                DrawObsSelectionBoxGPU(bbox, nullptr, src->locked, true, pxToCanvas, st.selectRed, st.cropGreen, true);
            } else {
                QRectF groupBbox;
                if (ComputeOutputGroupBBox(canvas, st.selectedIds, false, groupBbox)) {
                    DrawObsSelectionBoxGPU(groupBbox, nullptr, !anyUnlocked, true, pxToCanvas, st.selectRed, st.cropGreen, true);
                }
            }
        }
    }

    // 5. Smart Snap Guides across visible viewport area
    if (st.snapEnabled && (!st.snapX.empty() || !st.snapY.empty())) {
        float visMinX = -st.panX * pxToCanvas;
        float visMaxX = visMinX + (static_cast<float>(cx) / st.dpr) * pxToCanvas;
        float visMinY = -st.panY * pxToCanvas;
        float visMaxY = visMinY + (static_cast<float>(cy) / st.dpr) * pxToCanvas;
        float sThick = 1.2f * pxToCanvas;
        float sDash = 6.0f * pxToCanvas;
        float sGap = 4.0f * pxToCanvas;

        for (float sx : st.snapX) {
            DrawDashedLineGPU(QPointF(sx, visMinY), QPointF(sx, visMaxY), sThick, sDash, sGap, st.selectRed, 0.9f);
        }
        for (float sy : st.snapY) {
            DrawDashedLineGPU(QPointF(visMinX, sy), QPointF(visMaxX, sy), sThick, sDash, sGap, st.selectRed, 0.9f);
        }
    }

    // 5.5 Drag Selection Marquee Box
    if (st.marqueeActive && (st.marqueeRect.width() > 0.5 || st.marqueeRect.height() > 0.5)) {
        float mx = static_cast<float>(st.marqueeRect.x());
        float my = static_cast<float>(st.marqueeRect.y());
        float mw = static_cast<float>(st.marqueeRect.width());
        float mh = static_cast<float>(st.marqueeRect.height());
        QColor mqFill(59, 130, 246);
        QColor mqBorder(96, 165, 250);
        DrawSolidRectGPU(mx, my, mw, mh, mqFill, 0.22f);
        float mt = 1.3f * pxToCanvas;
        DrawLineGPU(st.marqueeRect.topLeft(), st.marqueeRect.topRight(), mt, mqBorder, 0.95f);
        DrawLineGPU(st.marqueeRect.topRight(), st.marqueeRect.bottomRight(), mt, mqBorder, 0.95f);
        DrawLineGPU(st.marqueeRect.bottomRight(), st.marqueeRect.bottomLeft(), mt, mqBorder, 0.95f);
        DrawLineGPU(st.marqueeRect.bottomLeft(), st.marqueeRect.topLeft(), mt, mqBorder, 0.95f);
    }

    gs_matrix_pop();
    gs_blend_state_pop();
}

void InteractiveViewport::SetZoom(float zoom) {
    zoom_ = std::clamp(zoom, 0.05f, 10.0f);
    emit ZoomChanged(zoom_);
    SyncRenderState();
}

void InteractiveViewport::ZoomFit() {
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!canvas || canvas->width == 0 || canvas->height == 0) return;

    float padding = 32.0f;
    float availW = std::max(50.0f, static_cast<float>(width()) - padding * 2.0f);
    float availH = std::max(50.0f, static_cast<float>(height()) - padding * 2.0f);

    float scaleX = availW / static_cast<float>(canvas->width);
    float scaleY = availH / static_cast<float>(canvas->height);
    zoom_ = std::clamp(std::min(scaleX, scaleY), 0.05f, 10.0f);

    float drawnW = static_cast<float>(canvas->width) * zoom_;
    float drawnH = static_cast<float>(canvas->height) * zoom_;
    pan_offset_ = QPointF((width() - drawnW) * 0.5f, (height() - drawnH) * 0.5f);

    emit ZoomChanged(zoom_);
    SyncRenderState();
}

void InteractiveViewport::SetPresetScale(const QString& preset) {
    if (preset == "fit") {
        ZoomFit();
        return;
    }

    float targetZoom = 1.0f;
    if (preset == "50%") targetZoom = 0.5f;
    else if (preset == "100%") targetZoom = 1.0f;
    else if (preset == "200%") targetZoom = 2.0f;

    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (canvas) {
        float drawnW = static_cast<float>(canvas->width) * targetZoom;
        float drawnH = static_cast<float>(canvas->height) * targetZoom;
        pan_offset_ = QPointF((width() - drawnW) * 0.5f, (height() - drawnH) * 0.5f);
    }
    SetZoom(targetZoom);
}

void InteractiveViewport::SetHandToolActive(bool active) {
    is_hand_tool_mode_ = active;
    setCursor(active ? Qt::OpenHandCursor : Qt::ArrowCursor);
}

QPointF InteractiveViewport::CanvasToWidget(const QPointF& pt) const {
    return QPointF(pt.x() * zoom_ + pan_offset_.x(), pt.y() * zoom_ + pan_offset_.y());
}

QPointF InteractiveViewport::WidgetToCanvas(const QPointF& pt) const {
    return QPointF((pt.x() - pan_offset_.x()) / zoom_, (pt.y() - pan_offset_.y()) / zoom_);
}

InteractiveViewport::HandleType InteractiveViewport::HitTestHandles(
    const QRectF& rect, const QPointF& canvasPos, float handleSize, bool allowRotate) const
{
    float hs = handleSize / std::max(0.1f, zoom_);
    if (allowRotate) {
        QPointF rotCenter(rect.center().x(), rect.top() - kRotateStalkPx / std::max(0.1f, zoom_));
        float r = (handleSize * 0.7f) / std::max(0.1f, zoom_);
        double dx = canvasPos.x() - rotCenter.x();
        double dy = canvasPos.y() - rotCenter.y();
        if (dx * dx + dy * dy <= r * r) {
            return HandleType::Rotate;
        }
    }

    auto inHandle = [&](double x, double y) {
        return QRectF(x - hs * 0.5, y - hs * 0.5, hs, hs).contains(canvasPos);
    };

    if (inHandle(rect.left(), rect.top())) return HandleType::TL;
    if (inHandle(rect.center().x(), rect.top())) return HandleType::T;
    if (inHandle(rect.right(), rect.top())) return HandleType::TR;
    if (inHandle(rect.right(), rect.center().y())) return HandleType::R;
    if (inHandle(rect.right(), rect.bottom())) return HandleType::BR;
    if (inHandle(rect.center().x(), rect.bottom())) return HandleType::B;
    if (inHandle(rect.left(), rect.bottom())) return HandleType::BL;
    if (inHandle(rect.left(), rect.center().y())) return HandleType::L;

    return HandleType::None;
}

InteractiveViewport::HandleType InteractiveViewport::HitTestInputHandles(
    const InputTransform& t, const QPointF& canvasPos, float handleSize, bool allowRotate) const
{
    QPointF local = CanvasToLocalInput(t, canvasPos);
    QRectF localRect(-t.width * 0.5f, -t.height * 0.5f, t.width, t.height);
    return HitTestHandles(localRect, local, handleSize, allowRotate);
}

int InteractiveViewport::HitTestCorners(const Point2D corners[4], const QPointF& canvasPos, float handleRadius) const {
    float r = handleRadius / std::max(0.1f, zoom_);
    float r2 = r * r;

    for (int i = 0; i < 4; ++i) {
        float dx = corners[i].x - static_cast<float>(canvasPos.x());
        float dy = corners[i].y - static_cast<float>(canvasPos.y());
        if (dx * dx + dy * dy <= r2) {
            return i;
        }
    }
    return -1;
}

int InteractiveViewport::HitTestGridPoints(
    const std::vector<Point2D>& pts, int sx, int sy, const QPointF& canvasPos, float handleRadius) const
{
    float r = handleRadius / std::max(0.1f, zoom_);
    float r2 = r * r;
    for (int i = 0; i < static_cast<int>(pts.size()); ++i) {
        // IsGridCornerIndexXY handles asymmetric grids (1x2, 2x1, 3x1 etc.) correctly.
        if (IsGridCornerIndexXY(i, sx, sy)) continue;
        float dx = pts[i].x - static_cast<float>(canvasPos.x());
        float dy = pts[i].y - static_cast<float>(canvasPos.y());
        if (dx * dx + dy * dy <= r2) {
            return i;
        }
    }
    return -1;
}

int InteractiveViewport::HitTestMaskPenPoints(const CanvasSource& src, const QPointF& canvasPos,
                                              float handleRadius) const {
    float r = handleRadius / std::max(0.1f, zoom_);
    float r2 = r * r;
    for (int i = 0; i < static_cast<int>(src.output_mask.points.size()); ++i) {
        QPointF pt = OutputMaskLocalToCanvas(src.output, src.output_mask.points[i]);
        float dx = static_cast<float>(pt.x() - canvasPos.x());
        float dy = static_cast<float>(pt.y() - canvasPos.y());
        if (dx * dx + dy * dy <= r2) {
            return i;
        }
    }
    return -1;
}

void InteractiveViewport::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Space && !event->isAutoRepeat()) {
        is_space_down_ = true;
        setCursor(Qt::OpenHandCursor);
        event->accept();
        return;
    }

    if (event->key() == Qt::Key_Escape) {
        if (drag_mode_ != DragMode::None) {
            drag_mode_ = DragMode::None;
            active_handle_ = HandleType::None;
            active_pin_index_ = -1;
            active_grid_index_ = -1;
            active_mask_point_index_ = -1;
            marquee_active_ = false;
            active_snap_x_.clear();
            active_snap_y_.clear();
            setCursor((is_space_down_ || is_hand_tool_mode_) ? Qt::OpenHandCursor : Qt::ArrowCursor);
            SyncRenderState();
        } else if (!selected_corner_indices_.empty() || !selected_grid_indices_.empty() ||
                   !selected_mask_point_indices_.empty()) {
            selected_corner_indices_.clear();
            selected_grid_indices_.clear();
            selected_mask_point_indices_.clear();
            SyncRenderState();
        } else {
            DisplayModel::Instance().ClearSelection();
        }
        event->accept();
        return;
    }

    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    auto* selSrc = DisplayModel::Instance().GetSelectedSource();
    const auto& selIds = DisplayModel::Instance().GetSelectedSourceIds();
    bool ctrl = (event->modifiers() & Qt::ControlModifier);

    if (canvas) {
        if (ctrl && event->key() == Qt::Key_V && DisplayModel::Instance().HasCopiedSource()) {
            DisplayModel::Instance().PasteSource(canvas->id);
            event->accept();
            return;
        }
        if ((event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) && !selIds.empty()) {
            if (selIds.size() > 1) {
                DisplayModel::Instance().RemoveSelectedSources(canvas->id);
                event->accept();
                return;
            }
        }
        if (!selIds.empty()) {
            float step = (event->modifiers() & Qt::ShiftModifier) ? 10.0f : 1.0f;
            float ndx = 0.0f, ndy = 0.0f;
            if (event->key() == Qt::Key_Left) ndx = -step;
            else if (event->key() == Qt::Key_Right) ndx = step;
            else if (event->key() == Qt::Key_Up) ndy = -step;
            else if (event->key() == Qt::Key_Down) ndy = step;

            if ((ndx != 0.0f || ndy != 0.0f) && selIds.size() > 1) {
                if (DisplayModel::Instance().GetActiveTab() == CanvasViewTab::Input) {
                    std::vector<std::pair<std::string, InputTransform>> batch;
                    for (const auto& id : selIds) {
                        auto* s = DisplayModel::Instance().GetSourceById(canvas->id, id);
                        if (!s || s->locked) continue;
                        InputTransform t = s->input;
                        t.x += ndx;
                        t.y += ndy;
                        batch.emplace_back(id, t);
                    }
                    if (!batch.empty()) {
                        DisplayModel::Instance().PushUndoState("Move Sources");
                        DisplayModel::Instance().UpdateSourceInputsBatch(canvas->id, batch);
                    }
                } else {
                    std::vector<std::pair<std::string, OutputTransform>> batch;
                    for (const auto& id : selIds) {
                        auto* s = DisplayModel::Instance().GetSourceById(canvas->id, id);
                        if (!s || s->locked || !IsOutputTransformType(s->type)) continue;
                        OutputTransform ot = s->output;
                        for (int i = 0; i < 4; ++i) {
                            ot.corners[i].x += ndx;
                            ot.corners[i].y += ndy;
                        }
                        for (auto& gp : ot.grid_points) {
                            gp.x += ndx;
                            gp.y += ndy;
                        }
                        ot.UpdateDerivedTransform();
                        batch.emplace_back(id, ot);
                    }
                    if (!batch.empty()) {
                        DisplayModel::Instance().PushUndoState("Move Frames");
                        DisplayModel::Instance().UpdateSourceOutputsBatch(canvas->id, batch);
                    }
                }
                event->accept();
                return;
            }
        }
        if (selSrc) {
            if (ctrl && event->key() == Qt::Key_C) {
                DisplayModel::Instance().CopySource(canvas->id, selSrc->id);
                event->accept();
                return;
            }
            if (ctrl && event->key() == Qt::Key_D) {
                DisplayModel::Instance().DuplicateSource(canvas->id, selSrc->id);
                event->accept();
                return;
            }
            if (!selSrc->locked) {
                if (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) {
                    DisplayModel::Instance().RemoveSource(canvas->id, selSrc->id);
                    event->accept();
                    return;
                }
                if (ctrl && event->key() == Qt::Key_R) {
                    DisplayModel::Instance().ResetSourceTransform(canvas->id, selSrc->id);
                    event->accept();
                    return;
                }
                if (ctrl && event->key() == Qt::Key_F) {
                    DisplayModel::Instance().FitSourceToCanvas(canvas->id, selSrc->id, false);
                    event->accept();
                    return;
                }
                if (ctrl && event->key() == Qt::Key_E) {
                    DisplayModel::Instance().CenterSourceInCanvas(canvas->id, selSrc->id);
                    event->accept();
                    return;
                }

                float step = (event->modifiers() & Qt::ShiftModifier) ? 10.0f : 1.0f;
                float ndx = 0.0f, ndy = 0.0f;
                if (event->key() == Qt::Key_Left) ndx = -step;
                else if (event->key() == Qt::Key_Right) ndx = step;
                else if (event->key() == Qt::Key_Up) ndy = -step;
                else if (event->key() == Qt::Key_Down) ndy = step;

                if (ndx != 0.0f || ndy != 0.0f) {
                    if (DisplayModel::Instance().GetActiveTab() == CanvasViewTab::Input) {
                        InputTransform t = selSrc->input;
                        t.x += ndx;
                        t.y += ndy;
                        DisplayModel::Instance().PushUndoState("Move Source");
                        DisplayModel::Instance().UpdateSourceInput(canvas->id, selSrc->id, t);
                    } else if (IsOutputTransformType(selSrc->type)) {
                        OutputTransform ot = selSrc->output;
                        for (int i = 0; i < 4; ++i) {
                            ot.corners[i].x += ndx;
                            ot.corners[i].y += ndy;
                        }
                        for (auto& gp : ot.grid_points) {
                            gp.x += ndx;
                            gp.y += ndy;
                        }
                        ot.UpdateDerivedTransform();
                        DisplayModel::Instance().PushUndoState("Move Frame");
                        DisplayModel::Instance().UpdateSourceOutput(canvas->id, selSrc->id, ot);
                    }
                    event->accept();
                    return;
                }
            }
        }
    }

    QWidget::keyPressEvent(event);
}

void InteractiveViewport::keyReleaseEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Space && !event->isAutoRepeat()) {
        is_space_down_ = false;
        if (drag_mode_ != DragMode::Pan) {
            setCursor(is_hand_tool_mode_ ? Qt::OpenHandCursor : Qt::ArrowCursor);
        }
        event->accept();
        return;
    }
    QWidget::keyReleaseEvent(event);
}

void InteractiveViewport::mousePressEvent(QMouseEvent* event) {
    drag_start_widget_ = event->position();
    drag_start_canvas_ = WidgetToCanvas(drag_start_widget_);
    active_snap_x_.clear();
    active_snap_y_.clear();
    drag_undo_pushed_ = false;
    drag_moved_ = false;
    marquee_active_ = false;
    marquee_additive_ = false;
    marquee_toggle_ = false;
    pending_click_deselect_id_.clear();
    pending_click_switch_id_.clear();
    pending_click_deselect_corner_ = -1;
    pending_click_deselect_grid_ = -1;
    orig_multi_inputs_.clear();
    orig_multi_outputs_.clear();

    if (is_space_down_ || is_hand_tool_mode_ || event->button() == Qt::MiddleButton) {
        drag_mode_ = DragMode::Pan;
        setCursor(Qt::ClosedHandCursor);
        event->accept();
        return;
    }

    if (event->button() != Qt::LeftButton) return;

    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!canvas) return;

    CanvasViewTab activeTab = DisplayModel::Instance().GetActiveTab();
    std::vector<std::string> selIds = DisplayModel::Instance().GetSelectedSourceIds();
    auto* selSrc = DisplayModel::Instance().GetSelectedSource();
    if (selIds.empty() && selSrc) {
        selIds.push_back(selSrc->id);
    }

    bool shiftDown = (event->modifiers() & Qt::ShiftModifier) != 0;
    bool ctrlDown = (event->modifiers() & Qt::ControlModifier) != 0;

    auto snapshotMultiInputs = [&](const std::vector<std::string>& ids) {
        orig_multi_inputs_.clear();
        for (const auto& s : canvas->sources) {
            if (s.visible && !s.locked && IsIdInList(ids, s.id)) {
                orig_multi_inputs_.emplace_back(s.id, s.input);
            }
        }
    };
    auto snapshotMultiOutputs = [&](const std::vector<std::string>& ids) {
        orig_multi_outputs_.clear();
        for (const auto& s : canvas->sources) {
            if (s.visible && !s.locked && IsOutputTransformType(s.type) && IsIdInList(ids, s.id)) {
                orig_multi_outputs_.emplace_back(s.id, s.output);
            }
        }
    };

    if (activeTab == CanvasViewTab::Input) {
        if (selIds.size() > 1) {
            QRectF groupBbox;
            bool allowRot = false;
            if (ComputeInputGroupBBox(*canvas, selIds, true, groupBbox, allowRot)) {
                HandleType ht = HitTestHandles(groupBbox, drag_start_canvas_, 12.0f, allowRot);
                if (ht != HandleType::None) {
                    snapshotMultiInputs(selIds);
                    if (!orig_multi_inputs_.empty()) {
                        orig_group_bbox_ = groupBbox;
                        drag_mode_ = DragMode::ResizeHandle;
                        active_handle_ = ht;
                        if (ht == HandleType::Rotate) {
                            drag_rotate_center_ = groupBbox.center();
                            drag_start_angle_ = static_cast<float>(std::atan2(
                                drag_start_canvas_.y() - drag_rotate_center_.y(),
                                drag_start_canvas_.x() - drag_rotate_center_.x()) * kRadToDeg);
                        }
                        return;
                    }
                }
            }
        } else if (selSrc && selSrc->visible && !selSrc->locked) {
            bool allowRotate = !IsFrameType(selSrc->type);
            HandleType ht = allowRotate
                ? HitTestInputHandles(selSrc->input, drag_start_canvas_, 12.0f, true)
                : HitTestHandles(QRectF(selSrc->input.x, selSrc->input.y, selSrc->input.width, selSrc->input.height),
                                 drag_start_canvas_, 12.0f, false);
            if (ht != HandleType::None) {
                drag_mode_ = DragMode::ResizeHandle;
                active_handle_ = ht;
                orig_input_ = selSrc->input;
                if (ht == HandleType::Rotate) {
                    drag_rotate_center_ = QPointF(orig_input_.x + orig_input_.width * 0.5f,
                                                  orig_input_.y + orig_input_.height * 0.5f);
                    drag_start_angle_ = static_cast<float>(std::atan2(
                        drag_start_canvas_.y() - drag_rotate_center_.y(),
                        drag_start_canvas_.x() - drag_rotate_center_.x()) * kRadToDeg);
                }
                return;
            }
        }

        const CanvasSource* hitSrc = nullptr;
        auto frames = canvas->GetFrames();
        for (auto it = frames.rbegin(); it != frames.rend(); ++it) {
            auto* f = *it;
            if (!f || !f->visible || f->locked) continue;
            if (QRectF(f->input.x, f->input.y, f->input.width, f->input.height).contains(drag_start_canvas_)) {
                hitSrc = f;
                break;
            }
        }
        if (!hitSrc) {
            auto inputs = canvas->GetInputSources();
            for (auto it = inputs.rbegin(); it != inputs.rend(); ++it) {
                auto* in = *it;
                if (!in || !in->visible || in->locked) continue;
                QPointF local = CanvasToLocalInput(in->input, drag_start_canvas_);
                QRectF localRect(-in->input.width * 0.5f, -in->input.height * 0.5f,
                                 in->input.width, in->input.height);
                if (localRect.contains(local)) {
                    hitSrc = in;
                    break;
                }
            }
        }

        // OBS-style layer preservation: if cursor is inside an already-selected unlocked object,
        // dragging moves the selected object(s) rather than stealing focus to an overlapping upper layer.
        if (!(shiftDown || ctrlDown) && !selIds.empty()) {
            auto inputContains = [&](const CanvasSource& s) -> bool {
                if (!s.visible || s.locked) return false;
                if (IsFrameType(s.type)) {
                    return QRectF(s.input.x, s.input.y, s.input.width, s.input.height).contains(drag_start_canvas_);
                }
                QPointF local = CanvasToLocalInput(s.input, drag_start_canvas_);
                return QRectF(-s.input.width * 0.5f, -s.input.height * 0.5f,
                              s.input.width, s.input.height).contains(local);
            };
            bool cursorInsideSelected = false;
            for (const auto& s : canvas->sources) {
                if (IsIdInList(selIds, s.id) && inputContains(s)) {
                    cursorInsideSelected = true;
                    break;
                }
            }
            if (cursorInsideSelected) {
                if (selIds.size() > 1) {
                    bool dummyRot = false;
                    ComputeInputGroupBBox(*canvas, selIds, true, orig_group_bbox_, dummyRot);
                    snapshotMultiInputs(selIds);
                    if (!orig_multi_inputs_.empty()) {
                        drag_mode_ = DragMode::MoveSource;
                        if (hitSrc) {
                            if (IsIdInList(selIds, hitSrc->id)) pending_click_deselect_id_ = hitSrc->id;
                            else pending_click_switch_id_ = hitSrc->id;
                        }
                        return;
                    }
                } else if (selSrc && !selSrc->locked) {
                    drag_mode_ = DragMode::MoveSource;
                    orig_input_ = selSrc->input;
                    if (hitSrc && hitSrc->id != selSrc->id) {
                        pending_click_switch_id_ = hitSrc->id;
                    }
                    return;
                }
            }
        }

        if (hitSrc) {
            if (shiftDown || ctrlDown) {
                if (IsIdInList(selIds, hitSrc->id)) {
                    selIds.erase(std::remove(selIds.begin(), selIds.end(), hitSrc->id), selIds.end());
                    if (selIds.empty()) DisplayModel::Instance().ClearSelection();
                    else DisplayModel::Instance().SetSelectedSources(selIds);
                    SyncRenderState();
                    return;
                }
                selIds.push_back(hitSrc->id);
                DisplayModel::Instance().SetSelectedSources(selIds, hitSrc->id);
                if (!hitSrc->locked) {
                    drag_mode_ = DragMode::MoveSource;
                    if (selIds.size() > 1) {
                        bool dummyRot = false;
                        ComputeInputGroupBBox(*canvas, selIds, true, orig_group_bbox_, dummyRot);
                        snapshotMultiInputs(selIds);
                    } else {
                        orig_input_ = hitSrc->input;
                    }
                }
                SyncRenderState();
                return;
            }

            if (IsIdInList(selIds, hitSrc->id) && selIds.size() > 1) {
                pending_click_deselect_id_ = hitSrc->id;
                bool dummyRot = false;
                ComputeInputGroupBBox(*canvas, selIds, true, orig_group_bbox_, dummyRot);
                snapshotMultiInputs(selIds);
                if (!orig_multi_inputs_.empty()) {
                    drag_mode_ = DragMode::MoveSource;
                }
                return;
            }

            DisplayModel::Instance().SelectSource(hitSrc->id);
            if (!hitSrc->locked) {
                drag_mode_ = DragMode::MoveSource;
                orig_input_ = hitSrc->input;
            }
            return;
        }

        drag_mode_ = DragMode::MarqueeSelect;
        marquee_active_ = true;
        marquee_additive_ = (shiftDown || ctrlDown);
        marquee_toggle_ = (ctrlDown && !shiftDown);
        marquee_orig_ids_ = selIds;
        marquee_rect_canvas_ = QRectF(drag_start_canvas_, drag_start_canvas_);
        if (!marquee_additive_) {
            DisplayModel::Instance().ClearSelection();
        }
        SyncRenderState();
    } else {
        OutputEditMode mode = DisplayModel::Instance().GetEditMode();
        if (mode == OutputEditMode::EditPoint) {
            if (selSrc && IsFrameType(selSrc->type) && selSrc->visible && !selSrc->locked) {
                QPolygonF poly = FrameOutputPolygon(selSrc->output);
                int pinIdx = HitTestCorners(selSrc->output.corners, drag_start_canvas_, 14.0f);
                if (pinIdx >= 0) {
                    if (shiftDown || ctrlDown) {
                        if (selected_corner_indices_.count(pinIdx)) {
                            selected_corner_indices_.erase(pinIdx);
                            SyncRenderState();
                            return;
                        }
                        selected_corner_indices_.insert(pinIdx);
                    } else {
                        if (selected_corner_indices_.count(pinIdx) &&
                            (selected_corner_indices_.size() + selected_grid_indices_.size() > 1)) {
                            pending_click_deselect_corner_ = pinIdx;
                        } else {
                            selected_corner_indices_.clear();
                            selected_grid_indices_.clear();
                            selected_corner_indices_.insert(pinIdx);
                        }
                    }
                    drag_mode_ = DragMode::MovePoints;
                    active_pin_index_ = pinIdx;
                    active_grid_index_ = -1;
                    orig_output_ = selSrc->output;
                    SyncRenderState();
                    return;
                }

                if (selSrc->output.subdivisionX > 1 || selSrc->output.subdivisionY > 1) {
                    int gIdx = HitTestGridPoints(selSrc->output.grid_points, selSrc->output.subdivisionX, selSrc->output.subdivisionY, drag_start_canvas_, 14.0f);
                    if (gIdx >= 0) {
                        if (shiftDown || ctrlDown) {
                            if (selected_grid_indices_.count(gIdx)) {
                                selected_grid_indices_.erase(gIdx);
                                SyncRenderState();
                                return;
                            }
                            selected_grid_indices_.insert(gIdx);
                        } else {
                            if (selected_grid_indices_.count(gIdx) &&
                                (selected_corner_indices_.size() + selected_grid_indices_.size() > 1)) {
                                pending_click_deselect_grid_ = gIdx;
                            } else {
                                selected_corner_indices_.clear();
                                selected_grid_indices_.clear();
                                selected_grid_indices_.insert(gIdx);
                            }
                        }
                        drag_mode_ = DragMode::MovePoints;
                        active_grid_index_ = gIdx;
                        active_pin_index_ = -1;
                        orig_output_ = selSrc->output;
                        // Push undo immediately at press so EVERY grid-point drag is recorded
                        // as its own undo step (not only on release).
                        DisplayModel::Instance().PushUndoState("Move Mesh Point");
                        drag_undo_pushed_ = true;
                        SyncRenderState();
                        return;
                    }
                }

                if (poly.containsPoint(drag_start_canvas_, Qt::OddEvenFill)) {
                    if (shiftDown) {
                        // Allow Shift+drag marquee inside active frame to pick interior subdivision points
                        drag_mode_ = DragMode::MarqueeSelect;
                        marquee_active_ = true;
                        marquee_additive_ = true;
                        marquee_toggle_ = false;
                        marquee_orig_ids_ = selIds;
                        marquee_orig_corners_ = selected_corner_indices_;
                        marquee_orig_grid_ = selected_grid_indices_;
                        marquee_rect_canvas_ = QRectF(drag_start_canvas_, drag_start_canvas_);
                        SyncRenderState();
                        return;
                    }
                    if (!ctrlDown) {
                        selected_corner_indices_.clear();
                        selected_grid_indices_.clear();
                        drag_mode_ = DragMode::MoveSource;
                        orig_output_ = selSrc->output;
                        SyncRenderState();
                        return;
                    }
                }
            } else if (selSrc && IsOutputMaskType(selSrc->type) && selSrc->visible && !selSrc->locked) {
                // MSK Edit Point: titik polygon (Rectangle) atau corner quad (Circle).
                if (selSrc->output_mask.shape != MaskShape::Circle) {
                    int mIdx = HitTestMaskPenPoints(*selSrc, drag_start_canvas_, 14.0f);
                    if (mIdx >= 0) {
                        if (shiftDown || ctrlDown) {
                            if (selected_mask_point_indices_.count(mIdx)) {
                                selected_mask_point_indices_.erase(mIdx);
                                if (active_mask_point_index_ == mIdx) active_mask_point_index_ = -1;
                                SyncRenderState();
                                return;
                            }
                            selected_mask_point_indices_.insert(mIdx);
                        } else {
                            selected_mask_point_indices_.clear();
                            selected_mask_point_indices_.insert(mIdx);
                        }
                        drag_mode_ = DragMode::MovePoints;
                        active_mask_point_index_ = mIdx;
                        active_pin_index_ = -1;
                        active_grid_index_ = -1;
                        orig_output_mask_ = selSrc->output_mask;
                        orig_output_ = selSrc->output;
                        DisplayModel::Instance().PushUndoState("Move Mask Point");
                        drag_undo_pushed_ = true;
                        SyncRenderState();
                        return;
                    }
                } else {
                    int mIdx = HitTestCorners(selSrc->output.corners, drag_start_canvas_, 14.0f);
                    if (mIdx >= 0) {
                        drag_mode_ = DragMode::MovePoints;
                        active_mask_point_index_ = mIdx;
                        active_pin_index_ = mIdx;
                        active_grid_index_ = -1;
                        selected_mask_point_indices_.clear();
                        orig_output_mask_ = selSrc->output_mask;
                        orig_output_ = selSrc->output;
                        SyncRenderState();
                        return;
                    }
                }

                if (OutputMaskPolygon(*selSrc).containsPoint(drag_start_canvas_, Qt::OddEvenFill)) {
                    if (!ctrlDown) {
                        selected_mask_point_indices_.clear();
                        drag_mode_ = DragMode::MoveSource;
                        orig_output_ = selSrc->output;
                        SyncRenderState();
                        return;
                    }
                }
            }
        } else {
            if (selIds.size() > 1) {
                QRectF groupBbox;
                if (ComputeOutputGroupBBox(*canvas, selIds, true, groupBbox)) {
                    HandleType ht = HitTestHandles(groupBbox, drag_start_canvas_, 12.0f, true);
                    if (ht != HandleType::None) {
                        snapshotMultiOutputs(selIds);
                        if (!orig_multi_outputs_.empty()) {
                            orig_group_bbox_ = groupBbox;
                            drag_mode_ = DragMode::ResizeHandle;
                            active_handle_ = ht;
                            if (ht == HandleType::Rotate) {
                                drag_rotate_center_ = groupBbox.center();
                                drag_start_angle_ = static_cast<float>(std::atan2(
                                    drag_start_canvas_.y() - drag_rotate_center_.y(),
                                    drag_start_canvas_.x() - drag_rotate_center_.x()) * kRadToDeg);
                            }
                            return;
                        }
                    }
                }
            } else if (selSrc && IsOutputTransformType(selSrc->type) && selSrc->visible && !selSrc->locked) {
                QRectF bbox = SourceOutputPolygon(*selSrc).boundingRect();
                HandleType ht = HitTestHandles(bbox, drag_start_canvas_, 12.0f, true);
                if (ht != HandleType::None) {
                    drag_mode_ = DragMode::ResizeHandle;
                    active_handle_ = ht;
                    orig_output_ = selSrc->output;
                    if (ht == HandleType::Rotate) {
                        drag_rotate_center_ = bbox.center();
                        drag_start_angle_ = static_cast<float>(std::atan2(
                            drag_start_canvas_.y() - drag_rotate_center_.y(),
                            drag_start_canvas_.x() - drag_rotate_center_.x()) * kRadToDeg);
                    }
                    return;
                }
            }
        }

        const CanvasSource* hitFrame = nullptr;
        auto frames = canvas->GetFrames();
        for (auto it = frames.rbegin(); it != frames.rend(); ++it) {
            auto* f = *it;
            if (!f || !f->visible || f->locked) continue;
            if (FrameOutputPolygon(f->output).containsPoint(drag_start_canvas_, Qt::OddEvenFill)) {
                hitFrame = f;
                break;
            }
        }

        // MSK selalu bisa dipilih lewat tepinya, walau berada di bawah Frame.
        // Interior mask tidak memblokir pemilihan Frame (mask full-canvas tetap
        // bisa dipilih dari tepi atau dari daftar sumber).
        const CanvasSource* hitMaskEdge = nullptr;
        const CanvasSource* hitMask = nullptr;
        {
            auto masks = canvas->GetOutputMasks();
            float edgeRadius = 12.0f / std::max(0.1f, zoom_);
            for (auto it = masks.rbegin(); it != masks.rend(); ++it) {
                auto* m = *it;
                if (!m || !m->visible || m->locked) continue;
                QPolygonF poly = OutputMaskPolygon(*m);
                if (poly.containsPoint(drag_start_canvas_, Qt::OddEvenFill)) {
                    if (!hitMask) hitMask = m;
                }
                if (!hitMaskEdge && IsNearPolygonEdge(poly, drag_start_canvas_, edgeRadius)) {
                    hitMaskEdge = m;
                }
            }
        }
        if (hitMaskEdge && !(shiftDown || ctrlDown)) {
            hitFrame = hitMaskEdge;
        } else if (!hitFrame && hitMask) {
            hitFrame = hitMask;
        }

        // OBS-style layer preservation in Canvas Output Transform mode
        if (!hitMaskEdge && !(shiftDown || ctrlDown) && !selIds.empty() && mode == OutputEditMode::Transform) {
            bool cursorInsideSelected = false;
            for (const auto& s : canvas->sources) {
                if (s.visible && !s.locked && IsOutputTransformType(s.type) && IsIdInList(selIds, s.id)) {
                    if (SourceOutputPolygon(s).containsPoint(drag_start_canvas_, Qt::OddEvenFill)) {
                        cursorInsideSelected = true;
                        break;
                    }
                }
            }
            if (cursorInsideSelected) {
                if (selIds.size() > 1) {
                    ComputeOutputGroupBBox(*canvas, selIds, true, orig_group_bbox_);
                    snapshotMultiOutputs(selIds);
                    if (!orig_multi_outputs_.empty()) {
                        drag_mode_ = DragMode::MoveSource;
                        if (hitFrame) {
                            if (IsIdInList(selIds, hitFrame->id)) pending_click_deselect_id_ = hitFrame->id;
                            else pending_click_switch_id_ = hitFrame->id;
                        }
                        return;
                    }
                } else if (selSrc && IsOutputTransformType(selSrc->type) && !selSrc->locked) {
                    drag_mode_ = DragMode::MoveSource;
                    orig_output_ = selSrc->output;
                    if (hitFrame && hitFrame->id != selSrc->id) {
                        pending_click_switch_id_ = hitFrame->id;
                    }
                    return;
                }
            }
        }

        if (hitFrame) {
            if (shiftDown || ctrlDown) {
                if (IsIdInList(selIds, hitFrame->id)) {
                    selIds.erase(std::remove(selIds.begin(), selIds.end(), hitFrame->id), selIds.end());
                    if (selIds.empty()) DisplayModel::Instance().ClearSelection();
                    else DisplayModel::Instance().SetSelectedSources(selIds);
                    SyncRenderState();
                    return;
                }
                selIds.push_back(hitFrame->id);
                DisplayModel::Instance().SetSelectedSources(selIds, hitFrame->id);
                if (!hitFrame->locked) {
                    drag_mode_ = DragMode::MoveSource;
                    if (selIds.size() > 1) {
                        ComputeOutputGroupBBox(*canvas, selIds, true, orig_group_bbox_);
                        snapshotMultiOutputs(selIds);
                    } else {
                        orig_output_ = hitFrame->output;
                    }
                }
                SyncRenderState();
                return;
            }

            if (IsIdInList(selIds, hitFrame->id) && selIds.size() > 1) {
                pending_click_deselect_id_ = hitFrame->id;
                ComputeOutputGroupBBox(*canvas, selIds, true, orig_group_bbox_);
                snapshotMultiOutputs(selIds);
                if (!orig_multi_outputs_.empty()) {
                    drag_mode_ = DragMode::MoveSource;
                }
                return;
            }

            DisplayModel::Instance().SelectSource(hitFrame->id);
            if (!hitFrame->locked) {
                drag_mode_ = DragMode::MoveSource;
                orig_output_ = hitFrame->output;
            }
            return;
        }

        drag_mode_ = DragMode::MarqueeSelect;
        marquee_active_ = true;
        marquee_additive_ = (shiftDown || ctrlDown);
        marquee_toggle_ = (ctrlDown && !shiftDown);
        marquee_orig_ids_ = selIds;
        marquee_orig_corners_ = selected_corner_indices_;
        marquee_orig_grid_ = selected_grid_indices_;
        marquee_rect_canvas_ = QRectF(drag_start_canvas_, drag_start_canvas_);

        if (!marquee_additive_) {
            selected_corner_indices_.clear();
            selected_grid_indices_.clear();
            if (!(mode == OutputEditMode::EditPoint && selSrc && IsOutputTransformType(selSrc->type) && !selSrc->locked)) {
                DisplayModel::Instance().ClearSelection();
            }
        }
        SyncRenderState();
    }
}

void InteractiveViewport::mouseMoveEvent(QMouseEvent* event) {
    QPointF currentWidget = event->position();
    QPointF currentCanvas = WidgetToCanvas(currentWidget);

    if (drag_mode_ == DragMode::Pan) {
        pan_offset_ += (currentWidget - drag_start_widget_);
        drag_start_widget_ = currentWidget;
        SyncRenderState();
        return;
    }

    if (drag_mode_ != DragMode::None && !drag_moved_) {
        if ((currentWidget - drag_start_widget_).manhattanLength() >= 4.0) {
            drag_moved_ = true;
        }
    }

    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!canvas) return;

    CanvasViewTab activeTab = DisplayModel::Instance().GetActiveTab();
    const auto& selIds = DisplayModel::Instance().GetSelectedSourceIds();
    auto* selSrc = DisplayModel::Instance().GetSelectedSource();

    if (drag_mode_ == DragMode::None) {
        if (is_space_down_ || is_hand_tool_mode_) {
            setCursor(Qt::OpenHandCursor);
            return;
        }

        bool handleHovered = false;
        auto applyCursorForHandle = [&](HandleType ht) {
            if (ht == HandleType::Rotate) { setCursor(Qt::PointingHandCursor); handleHovered = true; }
            else if (ht == HandleType::TL || ht == HandleType::BR) { setCursor(Qt::SizeFDiagCursor); handleHovered = true; }
            else if (ht == HandleType::TR || ht == HandleType::BL) { setCursor(Qt::SizeBDiagCursor); handleHovered = true; }
            else if (ht == HandleType::L || ht == HandleType::R) { setCursor(Qt::SizeHorCursor); handleHovered = true; }
            else if (ht == HandleType::T || ht == HandleType::B) { setCursor(Qt::SizeVerCursor); handleHovered = true; }
        };

        if (selIds.size() > 1) {
            if (activeTab == CanvasViewTab::Input) {
                QRectF groupBbox;
                bool allowRot = false;
                if (ComputeInputGroupBBox(*canvas, selIds, true, groupBbox, allowRot)) {
                    applyCursorForHandle(HitTestHandles(groupBbox, currentCanvas, 12.0f, allowRot));
                }
            } else if (DisplayModel::Instance().GetEditMode() == OutputEditMode::Transform) {
                QRectF groupBbox;
                if (ComputeOutputGroupBBox(*canvas, selIds, true, groupBbox)) {
                    applyCursorForHandle(HitTestHandles(groupBbox, currentCanvas, 12.0f, true));
                }
            }
        } else if (selSrc && selSrc->visible && !selSrc->locked) {
            if (activeTab == CanvasViewTab::Input) {
                bool allowRotate = !IsFrameType(selSrc->type);
                HandleType ht = allowRotate
                    ? HitTestInputHandles(selSrc->input, currentCanvas, 12.0f, true)
                    : HitTestHandles(QRectF(selSrc->input.x, selSrc->input.y, selSrc->input.width, selSrc->input.height),
                                     currentCanvas, 12.0f, false);
                applyCursorForHandle(ht);
            } else if (IsOutputTransformType(selSrc->type)) {
                OutputEditMode mode = DisplayModel::Instance().GetEditMode();
                if (mode == OutputEditMode::Transform) {
                    applyCursorForHandle(HitTestHandles(SourceOutputPolygon(*selSrc).boundingRect(), currentCanvas, 12.0f, true));
                } else if (IsOutputMaskType(selSrc->type)) {
                    int mIdx = (selSrc->output_mask.shape != MaskShape::Circle)
                        ? HitTestMaskPenPoints(*selSrc, currentCanvas, 14.0f)
                        : HitTestCorners(selSrc->output.corners, currentCanvas, 14.0f);
                    if (mIdx >= 0) {
                        setCursor(Qt::CrossCursor);
                        handleHovered = true;
                    }
                } else {
                    int pinIdx = HitTestCorners(selSrc->output.corners, currentCanvas, 14.0f);
                    if (pinIdx >= 0) {
                        setCursor(Qt::CrossCursor);
                        handleHovered = true;
                    } else if ((selSrc->output.subdivisionX > 1 || selSrc->output.subdivisionY > 1) &&
                               HitTestGridPoints(selSrc->output.grid_points, selSrc->output.subdivisionX, selSrc->output.subdivisionY, currentCanvas, 14.0f) >= 0) {
                        setCursor(Qt::CrossCursor);
                        handleHovered = true;
                    }
                }
            }
        }
        if (!handleHovered) {
            setCursor(Qt::ArrowCursor);
        }
        return;
    }

    if (drag_mode_ == DragMode::MarqueeSelect) {
        marquee_rect_canvas_ = QRectF(drag_start_canvas_, currentCanvas).normalized();
        marquee_active_ = true;

        OutputEditMode mode = DisplayModel::Instance().GetEditMode();
        if (activeTab == CanvasViewTab::Output && mode == OutputEditMode::EditPoint &&
            selSrc && IsFrameType(selSrc->type) && !selSrc->locked) {
            if (!drag_moved_) {
                SyncRenderState();
                return;
            }
            std::set<int> nextCorners = (marquee_additive_) ? marquee_orig_corners_ : std::set<int>{};
            std::set<int> nextGrid = (marquee_additive_) ? marquee_orig_grid_ : std::set<int>{};

            for (int i = 0; i < 4; ++i) {
                QPointF pt(selSrc->output.corners[i].x, selSrc->output.corners[i].y);
                if (marquee_rect_canvas_.contains(pt)) {
                    if (marquee_toggle_ && marquee_orig_corners_.count(i)) nextCorners.erase(i);
                    else nextCorners.insert(i);
                }
            }
            if (selSrc->output.subdivisionX > 1 || selSrc->output.subdivisionY > 1) {
                int sxM = std::max(1, selSrc->output.subdivisionX);
                int syM = std::max(1, selSrc->output.subdivisionY);
                for (int idx = 0; idx < static_cast<int>(selSrc->output.grid_points.size()); ++idx) {
                    if (IsGridCornerIndexXY(idx, sxM, syM)) continue; // Fix asymmetric grid
                    QPointF pt(selSrc->output.grid_points[idx].x, selSrc->output.grid_points[idx].y);
                    if (marquee_rect_canvas_.contains(pt)) {
                        if (marquee_toggle_ && marquee_orig_grid_.count(idx)) nextGrid.erase(idx);
                        else nextGrid.insert(idx);
                    }
                }
            }
            selected_corner_indices_ = std::move(nextCorners);
            selected_grid_indices_ = std::move(nextGrid);
            SyncRenderState();
            return;
        }

        if (!drag_moved_) {
            SyncRenderState();
            return;
        }

        std::vector<std::string> hitIds;
        QPolygonF marqueePoly(marquee_rect_canvas_);
        if (activeTab == CanvasViewTab::Input) {
            for (const auto& s : canvas->sources) {
                if (!s.visible || s.locked) continue;
                bool hit = IsFrameType(s.type)
                    ? QRectF(s.input.x, s.input.y, s.input.width, s.input.height).intersects(marquee_rect_canvas_)
                    : InputSourcePolygon(s.input).intersects(marqueePoly);
                if (hit) hitIds.push_back(s.id);
            }
        } else {
            for (const auto& s : canvas->sources) {
                if (!s.visible || s.locked || !IsOutputTransformType(s.type)) continue;
                if (SourceOutputPolygon(s).intersects(marqueePoly)) {
                    hitIds.push_back(s.id);
                }
            }
        }

        std::vector<std::string> nextIds;
        if (marquee_toggle_) {
            nextIds = marquee_orig_ids_;
            for (const auto& hid : hitIds) {
                if (IsIdInList(nextIds, hid)) {
                    nextIds.erase(std::remove(nextIds.begin(), nextIds.end(), hid), nextIds.end());
                } else {
                    nextIds.push_back(hid);
                }
            }
        } else if (marquee_additive_) {
            nextIds = marquee_orig_ids_;
            for (const auto& hid : hitIds) {
                if (!IsIdInList(nextIds, hid)) nextIds.push_back(hid);
            }
        } else {
            nextIds = std::move(hitIds);
        }

        if (nextIds != DisplayModel::Instance().GetSelectedSourceIds()) {
            if (nextIds.empty()) DisplayModel::Instance().ClearSelection();
            else DisplayModel::Instance().SetSelectedSources(nextIds, nextIds.front());
        }
        SyncRenderState();
        return;
    }

    if (!selSrc) return;
    bool isMultiDrag = (!orig_multi_inputs_.empty() || !orig_multi_outputs_.empty());
    if (!isMultiDrag && selSrc->locked) return;
    if (!drag_moved_ && (!pending_click_deselect_id_.empty() ||
                         pending_click_deselect_corner_ >= 0 ||
                         pending_click_deselect_grid_ >= 0)) {
        return;
    }

    // Canvas Output in Edit Point mode: freeze frames so a body drag does not
    // move them while editing points. Transform mode still allows moving.
    if (activeTab == CanvasViewTab::Output &&
        DisplayModel::Instance().GetEditMode() == OutputEditMode::EditPoint &&
        drag_mode_ == DragMode::MoveSource) {
        active_snap_x_.clear();
        active_snap_y_.clear();
        SyncRenderState();
        return;
    }

    if (!drag_undo_pushed_) {
        std::string undoLabel = "Edit Transform";
        if (drag_mode_ == DragMode::MoveSource) undoLabel = isMultiDrag ? "Move Sources" : "Move Source";
        else if (drag_mode_ == DragMode::MovePoints) {
            undoLabel = IsOutputMaskType(selSrc->type) ? "Move Mask Point"
                        : (active_pin_index_ >= 0) ? "Move Corner Pin" : "Move Mesh Point";
        }
        else if (active_handle_ == HandleType::Rotate) undoLabel = "Rotate Source";
        else if (event->modifiers() & Qt::AltModifier) {
            auto* undoFrame = DisplayModel::Instance().GetSelectedSource();
            undoLabel = (undoFrame && IsOutputMaskType(undoFrame->type))
                ? "Edit Output Mask"
                : (undoFrame && IsFrameType(undoFrame->type)) ? "Mask Frame" : "Crop Source";
        }
        DisplayModel::Instance().PushUndoState(undoLabel);
        drag_undo_pushed_ = true;
    }

    active_snap_x_.clear();
    active_snap_y_.clear();

    bool snapActive = DisplayModel::Instance().IsSnappingEnabled() &&
                      !(event->modifiers() & Qt::ControlModifier);
    float snapThresh = std::clamp(
        DisplayModel::Instance().GetConfig().snap_distance / std::max(0.2f, zoom_),
        4.0f, 40.0f);

    std::set<std::string> excludeIds;
    if (!orig_multi_inputs_.empty()) {
        for (const auto& p : orig_multi_inputs_) excludeIds.insert(p.first);
    } else if (!orig_multi_outputs_.empty()) {
        for (const auto& p : orig_multi_outputs_) excludeIds.insert(p.first);
    } else {
        excludeIds.insert(selSrc->id);
    }
    SnapTargets snapTargets = snapActive ? CollectSnapTargets(canvas, activeTab, excludeIds) : SnapTargets{};

    QPointF delta = currentCanvas - drag_start_canvas_;

    if (drag_mode_ == DragMode::MoveSource) {
        if (!orig_multi_inputs_.empty()) {
            float dx = static_cast<float>(delta.x());
            float dy = static_cast<float>(delta.y());
            if (snapActive) {
                float lx = static_cast<float>(orig_group_bbox_.left()) + dx;
                float cxG = static_cast<float>(orig_group_bbox_.center().x()) + dx;
                float rx = static_cast<float>(orig_group_bbox_.right()) + dx;
                float ty = static_cast<float>(orig_group_bbox_.top()) + dy;
                float cyG = static_cast<float>(orig_group_bbox_.center().y()) + dy;
                float by = static_cast<float>(orig_group_bbox_.bottom()) + dy;
                float ds = 0.0f, line = 0.0f;
                if (FindBestSnapDelta({lx, cxG, rx}, snapTargets.x, snapThresh, ds, line)) {
                    dx += ds; active_snap_x_.push_back(line);
                }
                if (FindBestSnapDelta({ty, cyG, by}, snapTargets.y, snapThresh, ds, line)) {
                    dy += ds; active_snap_y_.push_back(line);
                }
            }
            std::vector<std::pair<std::string, InputTransform>> batch;
            batch.reserve(orig_multi_inputs_.size());
            for (const auto& p : orig_multi_inputs_) {
                InputTransform t = p.second;
                t.x += dx;
                t.y += dy;
                batch.emplace_back(p.first, t);
            }
            DisplayModel::Instance().UpdateSourceInputsBatch(canvas->id, batch);
            SyncRenderState();
            return;
        }
        if (!orig_multi_outputs_.empty()) {
            float dx = static_cast<float>(delta.x());
            float dy = static_cast<float>(delta.y());
            if (snapActive) {
                float lx = static_cast<float>(orig_group_bbox_.left()) + dx;
                float cxG = static_cast<float>(orig_group_bbox_.center().x()) + dx;
                float rx = static_cast<float>(orig_group_bbox_.right()) + dx;
                float ty = static_cast<float>(orig_group_bbox_.top()) + dy;
                float cyG = static_cast<float>(orig_group_bbox_.center().y()) + dy;
                float by = static_cast<float>(orig_group_bbox_.bottom()) + dy;
                float ds = 0.0f, line = 0.0f;
                if (FindBestSnapDelta({lx, cxG, rx}, snapTargets.x, snapThresh, ds, line)) {
                    dx += ds; active_snap_x_.push_back(line);
                }
                if (FindBestSnapDelta({ty, cyG, by}, snapTargets.y, snapThresh, ds, line)) {
                    dy += ds; active_snap_y_.push_back(line);
                }
            }
            std::vector<std::pair<std::string, OutputTransform>> batch;
            batch.reserve(orig_multi_outputs_.size());
            for (const auto& p : orig_multi_outputs_) {
                OutputTransform ot = p.second;
                for (int i = 0; i < 4; ++i) {
                    ot.corners[i].x += dx;
                    ot.corners[i].y += dy;
                }
                for (auto& gp : ot.grid_points) {
                    gp.x += dx;
                    gp.y += dy;
                }
                ot.UpdateDerivedTransform();
                batch.emplace_back(p.first, ot);
            }
            DisplayModel::Instance().UpdateSourceOutputsBatch(canvas->id, batch);
            SyncRenderState();
            return;
        }

        if (activeTab == CanvasViewTab::Input) {
            float newX = orig_input_.x + static_cast<float>(delta.x());
            float newY = orig_input_.y + static_cast<float>(delta.y());

            if (snapActive) {
                float dxSnap = 0.0f, dySnap = 0.0f, lineX = 0.0f, lineY = 0.0f;
                if (FindBestSnapDelta({newX, newX + orig_input_.width * 0.5f, newX + orig_input_.width},
                                      snapTargets.x, snapThresh, dxSnap, lineX)) {
                    newX += dxSnap;
                    active_snap_x_.push_back(lineX);
                }
                if (FindBestSnapDelta({newY, newY + orig_input_.height * 0.5f, newY + orig_input_.height},
                                      snapTargets.y, snapThresh, dySnap, lineY)) {
                    newY += dySnap;
                    active_snap_y_.push_back(lineY);
                }
            }

            InputTransform updated = orig_input_;
            updated.x = newX;
            updated.y = newY;
            DisplayModel::Instance().UpdateSourceInput(canvas->id, selSrc->id, updated);
        } else {
            float dx = static_cast<float>(delta.x());
            float dy = static_cast<float>(delta.y());

            if (snapActive) {
                float minX = orig_output_.corners[0].x, maxX = minX;
                float minY = orig_output_.corners[0].y, maxY = minY;
                std::vector<float> ax, ay;
                for (int i = 0; i < 4; ++i) {
                    float cx = orig_output_.corners[i].x + dx;
                    float cy = orig_output_.corners[i].y + dy;
                    ax.push_back(cx);
                    ay.push_back(cy);
                    minX = std::min(minX, cx); maxX = std::max(maxX, cx);
                    minY = std::min(minY, cy); maxY = std::max(maxY, cy);
                }
                ax.push_back((minX + maxX) * 0.5f);
                ay.push_back((minY + maxY) * 0.5f);

                float dxSnap = 0.0f, dySnap = 0.0f, lineX = 0.0f, lineY = 0.0f;
                if (FindBestSnapDelta(ax, snapTargets.x, snapThresh, dxSnap, lineX)) {
                    dx += dxSnap;
                    active_snap_x_.push_back(lineX);
                }
                if (FindBestSnapDelta(ay, snapTargets.y, snapThresh, dySnap, lineY)) {
                    dy += dySnap;
                    active_snap_y_.push_back(lineY);
                }
            }

            OutputTransform updated = orig_output_;
            for (int i = 0; i < 4; ++i) {
                updated.corners[i].x = orig_output_.corners[i].x + dx;
                updated.corners[i].y = orig_output_.corners[i].y + dy;
            }
            for (size_t i = 0; i < updated.grid_points.size() && i < orig_output_.grid_points.size(); ++i) {
                updated.grid_points[i].x = orig_output_.grid_points[i].x + dx;
                updated.grid_points[i].y = orig_output_.grid_points[i].y + dy;
            }
            updated.UpdateDerivedTransform();
            DisplayModel::Instance().UpdateSourceOutput(canvas->id, selSrc->id, updated);
        }
        SyncRenderState();
    } else if (drag_mode_ == DragMode::ResizeHandle) {
        bool shiftDown = (event->modifiers() & Qt::ShiftModifier);
        bool altDown = (event->modifiers() & Qt::AltModifier);

        if (!orig_multi_inputs_.empty()) {
            if (active_handle_ == HandleType::Rotate) {
                float curAngle = static_cast<float>(std::atan2(
                    currentCanvas.y() - drag_rotate_center_.y(),
                    currentCanvas.x() - drag_rotate_center_.x()) * kRadToDeg);
                float angleDelta = curAngle - drag_start_angle_;
                if (shiftDown) angleDelta = std::round(angleDelta / 15.0f) * 15.0f;
                std::vector<std::pair<std::string, InputTransform>> batch;
                batch.reserve(orig_multi_inputs_.size());
                for (const auto& p : orig_multi_inputs_) {
                    InputTransform t = p.second;
                    QPointF c(t.x + t.width * 0.5f - drag_rotate_center_.x(),
                              t.y + t.height * 0.5f - drag_rotate_center_.y());
                    QPointF rc = RotateVec(c, angleDelta);
                    t.x = static_cast<float>(drag_rotate_center_.x() + rc.x()) - t.width * 0.5f;
                    t.y = static_cast<float>(drag_rotate_center_.y() + rc.y()) - t.height * 0.5f;
                    t.rotation += angleDelta;
                    batch.emplace_back(p.first, t);
                }
                DisplayModel::Instance().UpdateSourceInputsBatch(canvas->id, batch);
                SyncRenderState();
                return;
            }

            float minX = static_cast<float>(orig_group_bbox_.left());
            float maxX = static_cast<float>(orig_group_bbox_.right());
            float minY = static_cast<float>(orig_group_bbox_.top());
            float maxY = static_cast<float>(orig_group_bbox_.bottom());
            float origW = std::max(1.0f, maxX - minX);
            float origH = std::max(1.0f, maxY - minY);
            bool hasL = (active_handle_ == HandleType::L || active_handle_ == HandleType::TL || active_handle_ == HandleType::BL);
            bool hasR = (active_handle_ == HandleType::R || active_handle_ == HandleType::TR || active_handle_ == HandleType::BR);
            bool hasT = (active_handle_ == HandleType::T || active_handle_ == HandleType::TL || active_handle_ == HandleType::TR);
            bool hasB = (active_handle_ == HandleType::B || active_handle_ == HandleType::BL || active_handle_ == HandleType::BR);
            float dx = static_cast<float>(delta.x());
            float dy = static_cast<float>(delta.y());
            if (snapActive) {
                float ds = 0.0f, line = 0.0f;
                if (hasL && FindBestSnapDelta({minX + dx}, snapTargets.x, snapThresh, ds, line)) {
                    dx += ds; active_snap_x_.push_back(line);
                } else if (hasR && FindBestSnapDelta({maxX + dx}, snapTargets.x, snapThresh, ds, line)) {
                    dx += ds; active_snap_x_.push_back(line);
                }
                if (hasT && FindBestSnapDelta({minY + dy}, snapTargets.y, snapThresh, ds, line)) {
                    dy += ds; active_snap_y_.push_back(line);
                } else if (hasB && FindBestSnapDelta({maxY + dy}, snapTargets.y, snapThresh, ds, line)) {
                    dy += ds; active_snap_y_.push_back(line);
                }
            }
            float anchorX = hasL ? maxX : minX;
            float anchorY = hasT ? maxY : minY;
            float newW = hasR ? std::max(10.0f, origW + dx) : (hasL ? std::max(10.0f, origW - dx) : origW);
            float newH = hasB ? std::max(10.0f, origH + dy) : (hasT ? std::max(10.0f, origH - dy) : origH);
            if (IsCornerHandle(static_cast<int>(active_handle_)) && !shiftDown) {
                float sx = newW / origW, sy = newH / origH;
                float s = (std::fabs(sx - 1.0f) >= std::fabs(sy - 1.0f)) ? sx : sy;
                s = std::max(s, 10.0f / std::min(origW, origH));
                newW = origW * s;
                newH = origH * s;
            }
            float scaleX = newW / origW, scaleY = newH / origH;
            std::vector<std::pair<std::string, InputTransform>> batch;
            batch.reserve(orig_multi_inputs_.size());
            for (const auto& p : orig_multi_inputs_) {
                InputTransform t = p.second;
                float cxI = t.x + t.width * 0.5f;
                float cyI = t.y + t.height * 0.5f;
                float nCx = anchorX + (cxI - anchorX) * scaleX;
                float nCy = anchorY + (cyI - anchorY) * scaleY;
                t.width = std::max(4.0f, t.width * scaleX);
                t.height = std::max(4.0f, t.height * scaleY);
                t.x = nCx - t.width * 0.5f;
                t.y = nCy - t.height * 0.5f;
                batch.emplace_back(p.first, t);
            }
            DisplayModel::Instance().UpdateSourceInputsBatch(canvas->id, batch);
            SyncRenderState();
            return;
        }

        if (!orig_multi_outputs_.empty()) {
            if (active_handle_ == HandleType::Rotate) {
                float curAngle = static_cast<float>(std::atan2(
                    currentCanvas.y() - drag_rotate_center_.y(),
                    currentCanvas.x() - drag_rotate_center_.x()) * kRadToDeg);
                float angleDelta = curAngle - drag_start_angle_;
                if (shiftDown) angleDelta = std::round(angleDelta / 15.0f) * 15.0f;
                std::vector<std::pair<std::string, OutputTransform>> batch;
                batch.reserve(orig_multi_outputs_.size());
                for (const auto& p : orig_multi_outputs_) {
                    OutputTransform ot = p.second;
                    for (int i = 0; i < 4; ++i) {
                        QPointF rel(p.second.corners[i].x - drag_rotate_center_.x(),
                                    p.second.corners[i].y - drag_rotate_center_.y());
                        QPointF rot = RotateVec(rel, angleDelta);
                        ot.corners[i].x = static_cast<float>(drag_rotate_center_.x() + rot.x());
                        ot.corners[i].y = static_cast<float>(drag_rotate_center_.y() + rot.y());
                    }
                    for (size_t i = 0; i < ot.grid_points.size() && i < p.second.grid_points.size(); ++i) {
                        QPointF rel(p.second.grid_points[i].x - drag_rotate_center_.x(),
                                    p.second.grid_points[i].y - drag_rotate_center_.y());
                        QPointF rot = RotateVec(rel, angleDelta);
                        ot.grid_points[i].x = static_cast<float>(drag_rotate_center_.x() + rot.x());
                        ot.grid_points[i].y = static_cast<float>(drag_rotate_center_.y() + rot.y());
                    }
                    ot.rotation = p.second.rotation + angleDelta;
                    ot.UpdateDerivedTransform();
                    batch.emplace_back(p.first, ot);
                }
                DisplayModel::Instance().UpdateSourceOutputsBatch(canvas->id, batch);
                SyncRenderState();
                return;
            }

            float minX = static_cast<float>(orig_group_bbox_.left());
            float maxX = static_cast<float>(orig_group_bbox_.right());
            float minY = static_cast<float>(orig_group_bbox_.top());
            float maxY = static_cast<float>(orig_group_bbox_.bottom());
            float origW = std::max(1.0f, maxX - minX);
            float origH = std::max(1.0f, maxY - minY);
            bool hasL = (active_handle_ == HandleType::L || active_handle_ == HandleType::TL || active_handle_ == HandleType::BL);
            bool hasR = (active_handle_ == HandleType::R || active_handle_ == HandleType::TR || active_handle_ == HandleType::BR);
            bool hasT = (active_handle_ == HandleType::T || active_handle_ == HandleType::TL || active_handle_ == HandleType::TR);
            bool hasB = (active_handle_ == HandleType::B || active_handle_ == HandleType::BL || active_handle_ == HandleType::BR);
            float dx = static_cast<float>(delta.x());
            float dy = static_cast<float>(delta.y());
            if (snapActive) {
                float ds = 0.0f, line = 0.0f;
                if (hasL && FindBestSnapDelta({minX + dx}, snapTargets.x, snapThresh, ds, line)) {
                    dx += ds; active_snap_x_.push_back(line);
                } else if (hasR && FindBestSnapDelta({maxX + dx}, snapTargets.x, snapThresh, ds, line)) {
                    dx += ds; active_snap_x_.push_back(line);
                }
                if (hasT && FindBestSnapDelta({minY + dy}, snapTargets.y, snapThresh, ds, line)) {
                    dy += ds; active_snap_y_.push_back(line);
                } else if (hasB && FindBestSnapDelta({maxY + dy}, snapTargets.y, snapThresh, ds, line)) {
                    dy += ds; active_snap_y_.push_back(line);
                }
            }
            float anchorX = hasL ? maxX : minX;
            float anchorY = hasT ? maxY : minY;
            float newW = hasR ? std::max(10.0f, origW + dx) : (hasL ? std::max(10.0f, origW - dx) : origW);
            float newH = hasB ? std::max(10.0f, origH + dy) : (hasT ? std::max(10.0f, origH - dy) : origH);
            if (IsCornerHandle(static_cast<int>(active_handle_)) && !shiftDown) {
                float sx = newW / origW, sy = newH / origH;
                float s = (std::fabs(sx - 1.0f) >= std::fabs(sy - 1.0f)) ? sx : sy;
                s = std::max(s, 10.0f / std::min(origW, origH));
                newW = origW * s;
                newH = origH * s;
            }
            float scaleX = newW / origW, scaleY = newH / origH;
            std::vector<std::pair<std::string, OutputTransform>> batch;
            batch.reserve(orig_multi_outputs_.size());
            for (const auto& p : orig_multi_outputs_) {
                OutputTransform ot = p.second;
                for (int i = 0; i < 4; ++i) {
                    ot.corners[i].x = anchorX + (p.second.corners[i].x - anchorX) * scaleX;
                    ot.corners[i].y = anchorY + (p.second.corners[i].y - anchorY) * scaleY;
                }
                for (size_t i = 0; i < ot.grid_points.size() && i < p.second.grid_points.size(); ++i) {
                    ot.grid_points[i].x = anchorX + (p.second.grid_points[i].x - anchorX) * scaleX;
                    ot.grid_points[i].y = anchorY + (p.second.grid_points[i].y - anchorY) * scaleY;
                }
                ot.UpdateDerivedTransform();
                batch.emplace_back(p.first, ot);
            }
            DisplayModel::Instance().UpdateSourceOutputsBatch(canvas->id, batch);
            SyncRenderState();
            return;
        }

        if (activeTab == CanvasViewTab::Input) {
            if (active_handle_ == HandleType::Rotate) {
                float curAngle = static_cast<float>(std::atan2(
                    currentCanvas.y() - drag_rotate_center_.y(),
                    currentCanvas.x() - drag_rotate_center_.x()) * kRadToDeg);
                float newRot = orig_input_.rotation + (curAngle - drag_start_angle_);
                if (shiftDown) {
                    newRot = std::round(newRot / 15.0f) * 15.0f;
                }
                InputTransform updated = orig_input_;
                updated.rotation = newRot;
                DisplayModel::Instance().UpdateSourceInput(canvas->id, selSrc->id, updated);
                SyncRenderState();
                return;
            }

            QPointF ld = RotateVec(delta, -orig_input_.rotation);
            bool hasL = (active_handle_ == HandleType::L || active_handle_ == HandleType::TL || active_handle_ == HandleType::BL);
            bool hasR = (active_handle_ == HandleType::R || active_handle_ == HandleType::TR || active_handle_ == HandleType::BR);
            bool hasT = (active_handle_ == HandleType::T || active_handle_ == HandleType::TL || active_handle_ == HandleType::TR);
            bool hasB = (active_handle_ == HandleType::B || active_handle_ == HandleType::BL || active_handle_ == HandleType::BR);

            float dLeft = hasL ? static_cast<float>(ld.x()) : 0.0f;
            float dRight = hasR ? static_cast<float>(ld.x()) : 0.0f;
            float dTop = hasT ? static_cast<float>(ld.y()) : 0.0f;
            float dBottom = hasB ? static_cast<float>(ld.y()) : 0.0f;

            if (snapActive && std::fabs(orig_input_.rotation) < 0.01f &&
                !(altDown && IsFrameType(selSrc->type))) {
                float lineX = 0.0f, lineY = 0.0f, ds = 0.0f;
                if (hasL && FindBestSnapDelta({orig_input_.x + dLeft}, snapTargets.x, snapThresh, ds, lineX)) {
                    dLeft += ds;
                    active_snap_x_.push_back(lineX);
                } else if (hasR && FindBestSnapDelta({orig_input_.x + orig_input_.width + dRight}, snapTargets.x, snapThresh, ds, lineX)) {
                    dRight += ds;
                    active_snap_x_.push_back(lineX);
                }
                if (hasT && FindBestSnapDelta({orig_input_.y + dTop}, snapTargets.y, snapThresh, ds, lineY)) {
                    dTop += ds;
                    active_snap_y_.push_back(lineY);
                } else if (hasB && FindBestSnapDelta({orig_input_.y + orig_input_.height + dBottom}, snapTargets.y, snapThresh, ds, lineY)) {
                    dBottom += ds;
                    active_snap_y_.push_back(lineY);
                }
            }

            InputTransform updated = orig_input_;
            float origW = std::max(1.0f, orig_input_.width);
            float origH = std::max(1.0f, orig_input_.height);

            if (altDown && !IsFrameType(selSrc->type)) {
                float nativeW = 1920.0f, nativeH = 1080.0f;
                GetSourceNativeSize(*selSrc, *canvas, nativeW, nativeH);
                float cropL, cropT, cropR, cropB, origCroppedW, origCroppedH;
                ComputeClampedCrop(orig_input_, nativeW, nativeH, cropL, cropT, cropR, cropB, origCroppedW, origCroppedH);

                float pxPerCanvasX = origCroppedW / origW;
                float pxPerCanvasY = origCroppedH / origH;
                float& targetCropL = orig_input_.flip_h ? cropR : cropL;
                float& targetCropR = orig_input_.flip_h ? cropL : cropR;
                float& targetCropT = orig_input_.flip_v ? cropB : cropT;
                float& targetCropB = orig_input_.flip_v ? cropT : cropB;

                if (hasL) {
                    float dNat = std::clamp(dLeft * pxPerCanvasX, -targetCropL, origCroppedW - 8.0f);
                    targetCropL += dNat;
                    dLeft = dNat / pxPerCanvasX;
                }
                if (hasR) {
                    float dNat = std::clamp(-dRight * pxPerCanvasX, -targetCropR, origCroppedW - 8.0f);
                    targetCropR += dNat;
                    dRight = -dNat / pxPerCanvasX;
                }
                if (hasT) {
                    float dNat = std::clamp(dTop * pxPerCanvasY, -targetCropT, origCroppedH - 8.0f);
                    targetCropT += dNat;
                    dTop = dNat / pxPerCanvasY;
                }
                if (hasB) {
                    float dNat = std::clamp(-dBottom * pxPerCanvasY, -targetCropB, origCroppedH - 8.0f);
                    targetCropB += dNat;
                    dBottom = -dNat / pxPerCanvasY;
                }

                updated.crop_left = cropL;
                updated.crop_top = cropT;
                updated.crop_right = cropR;
                updated.crop_bottom = cropB;
            } else if (altDown && IsFrameType(selSrc->type)) {
                // Alt + drag pada Frame mengatur masking (crop di dalam Frame),
                // bukan mengubah ukuran Frame. Kotak merah tetap di ukuran asli.
                float leftEdge = orig_input_.mask_left;
                float rightEdge = origW - orig_input_.mask_right;
                float topEdge = orig_input_.mask_top;
                float bottomEdge = origH - orig_input_.mask_bottom;

                if (hasL) leftEdge = std::clamp(leftEdge + dLeft, 0.0f, std::max(0.0f, rightEdge - 1.0f));
                if (hasR) rightEdge = std::clamp(rightEdge + dRight, std::min(origW, leftEdge + 1.0f), origW);
                if (hasT) topEdge = std::clamp(topEdge + dTop, 0.0f, std::max(0.0f, bottomEdge - 1.0f));
                if (hasB) bottomEdge = std::clamp(bottomEdge + dBottom, std::min(origH, topEdge + 1.0f), origH);

                updated.mask_left = leftEdge;
                updated.mask_right = std::max(0.0f, origW - rightEdge);
                updated.mask_top = topEdge;
                updated.mask_bottom = std::max(0.0f, origH - bottomEdge);

                // Netralkan delta agar blok geometri di bawah tidak mengubah Frame.
                dLeft = dRight = dTop = dBottom = 0.0f;
            } else if (IsCornerHandle(static_cast<int>(active_handle_)) && !shiftDown) {
                float rawW = origW + dRight - dLeft;
                float rawH = origH + dBottom - dTop;
                float sx = rawW / origW;
                float sy = rawH / origH;
                float s = (std::fabs(sx - 1.0f) >= std::fabs(sy - 1.0f)) ? sx : sy;
                s = std::max(s, 10.0f / std::min(origW, origH));

                float newW = origW * s;
                float newH = origH * s;
                if (hasL) dLeft = origW - newW; else dRight = newW - origW;
                if (hasT) dTop = origH - newH; else dBottom = newH - origH;
            } else {
                if (hasL) dLeft = std::min(dLeft, origW - 10.0f);
                if (hasR) dRight = std::max(dRight, -(origW - 10.0f));
                if (hasT) dTop = std::min(dTop, origH - 10.0f);
                if (hasB) dBottom = std::max(dBottom, -(origH - 10.0f));
            }

            float finalW = std::max(4.0f, origW + dRight - dLeft);
            float finalH = std::max(4.0f, origH + dBottom - dTop);
            QPointF worldShift = RotateVec(QPointF((dLeft + dRight) * 0.5f, (dTop + dBottom) * 0.5f), orig_input_.rotation);
            float newCx = (orig_input_.x + origW * 0.5f) + static_cast<float>(worldShift.x());
            float newCy = (orig_input_.y + origH * 0.5f) + static_cast<float>(worldShift.y());

            updated.x = newCx - finalW * 0.5f;
            updated.y = newCy - finalH * 0.5f;
            updated.width = finalW;
            updated.height = finalH;

            DisplayModel::Instance().UpdateSourceInput(canvas->id, selSrc->id, updated);
            SyncRenderState();
        } else {
            if (active_handle_ == HandleType::Rotate) {
                float curAngle = static_cast<float>(std::atan2(
                    currentCanvas.y() - drag_rotate_center_.y(),
                    currentCanvas.x() - drag_rotate_center_.x()) * kRadToDeg);
                float angleDelta = curAngle - drag_start_angle_;
                if (shiftDown) {
                    angleDelta = std::round(angleDelta / 15.0f) * 15.0f;
                }

                OutputTransform updated = orig_output_;
                for (int i = 0; i < 4; ++i) {
                    QPointF rel(orig_output_.corners[i].x - drag_rotate_center_.x(),
                                orig_output_.corners[i].y - drag_rotate_center_.y());
                    QPointF rot = RotateVec(rel, angleDelta);
                    updated.corners[i].x = static_cast<float>(drag_rotate_center_.x() + rot.x());
                    updated.corners[i].y = static_cast<float>(drag_rotate_center_.y() + rot.y());
                }
                for (size_t i = 0; i < updated.grid_points.size() && i < orig_output_.grid_points.size(); ++i) {
                    QPointF rel(orig_output_.grid_points[i].x - drag_rotate_center_.x(),
                                orig_output_.grid_points[i].y - drag_rotate_center_.y());
                    QPointF rot = RotateVec(rel, angleDelta);
                    updated.grid_points[i].x = static_cast<float>(drag_rotate_center_.x() + rot.x());
                    updated.grid_points[i].y = static_cast<float>(drag_rotate_center_.y() + rot.y());
                }
                updated.rotation = orig_output_.rotation + angleDelta;
                updated.UpdateDerivedTransform();
                DisplayModel::Instance().UpdateSourceOutput(canvas->id, selSrc->id, updated);
                SyncRenderState();
                return;
            }

            float minX = orig_output_.corners[0].x, maxX = minX;
            float minY = orig_output_.corners[0].y, maxY = minY;
            for (int i = 1; i < 4; ++i) {
                minX = std::min(minX, orig_output_.corners[i].x);
                maxX = std::max(maxX, orig_output_.corners[i].x);
                minY = std::min(minY, orig_output_.corners[i].y);
                maxY = std::max(maxY, orig_output_.corners[i].y);
            }
            float origW = std::max(1.0f, maxX - minX);
            float origH = std::max(1.0f, maxY - minY);

            bool hasL = (active_handle_ == HandleType::L || active_handle_ == HandleType::TL || active_handle_ == HandleType::BL);
            bool hasR = (active_handle_ == HandleType::R || active_handle_ == HandleType::TR || active_handle_ == HandleType::BR);
            bool hasT = (active_handle_ == HandleType::T || active_handle_ == HandleType::TL || active_handle_ == HandleType::TR);
            bool hasB = (active_handle_ == HandleType::B || active_handle_ == HandleType::BL || active_handle_ == HandleType::BR);

            float dx = static_cast<float>(delta.x());
            float dy = static_cast<float>(delta.y());

            if (snapActive) {
                float ds = 0.0f, line = 0.0f;
                if (hasL && FindBestSnapDelta({minX + dx}, snapTargets.x, snapThresh, ds, line)) {
                    dx += ds; active_snap_x_.push_back(line);
                } else if (hasR && FindBestSnapDelta({maxX + dx}, snapTargets.x, snapThresh, ds, line)) {
                    dx += ds; active_snap_x_.push_back(line);
                }
                if (hasT && FindBestSnapDelta({minY + dy}, snapTargets.y, snapThresh, ds, line)) {
                    dy += ds; active_snap_y_.push_back(line);
                } else if (hasB && FindBestSnapDelta({maxY + dy}, snapTargets.y, snapThresh, ds, line)) {
                    dy += ds; active_snap_y_.push_back(line);
                }
            }

            float anchorX = hasL ? maxX : minX;
            float anchorY = hasT ? maxY : minY;
            float newW = origW;
            float newH = origH;

            if (hasR) newW = std::max(10.0f, origW + dx);
            else if (hasL) newW = std::max(10.0f, origW - dx);

            if (hasB) newH = std::max(10.0f, origH + dy);
            else if (hasT) newH = std::max(10.0f, origH - dy);

            if (IsCornerHandle(static_cast<int>(active_handle_)) && !shiftDown) {
                float sx = newW / origW;
                float sy = newH / origH;
                float s = (std::fabs(sx - 1.0f) >= std::fabs(sy - 1.0f)) ? sx : sy;
                s = std::max(s, 10.0f / std::min(origW, origH));
                newW = origW * s;
                newH = origH * s;
            }

            float scaleX = newW / origW;
            float scaleY = newH / origH;

            OutputTransform updated = orig_output_;
            for (int i = 0; i < 4; ++i) {
                updated.corners[i].x = anchorX + (orig_output_.corners[i].x - anchorX) * scaleX;
                updated.corners[i].y = anchorY + (orig_output_.corners[i].y - anchorY) * scaleY;
            }
            for (size_t i = 0; i < updated.grid_points.size() && i < orig_output_.grid_points.size(); ++i) {
                updated.grid_points[i].x = anchorX + (orig_output_.grid_points[i].x - anchorX) * scaleX;
                updated.grid_points[i].y = anchorY + (orig_output_.grid_points[i].y - anchorY) * scaleY;
            }
            updated.UpdateDerivedTransform();
            DisplayModel::Instance().UpdateSourceOutput(canvas->id, selSrc->id, updated);
            SyncRenderState();
        }
    } else if (drag_mode_ == DragMode::MovePoints) {
        bool shiftDown = (event->modifiers() & Qt::ShiftModifier) != 0;

        // MSK: tarik titik polygon (local UV) atau corner quad bentuk Circle.
        if (IsOutputMaskType(selSrc->type) && active_mask_point_index_ >= 0) {
            float dx = static_cast<float>(delta.x());
            float dy = static_cast<float>(delta.y());
            if (shiftDown) {
                if (std::fabs(dx) >= std::fabs(dy)) dy = 0.0f;
                else dx = 0.0f;
            }

            if (selSrc->output_mask.shape != MaskShape::Circle) {
                Matrix3x3 invH;
                if (HomographySolver::FindInverseHomography(orig_output_.corners, 1.0f, 1.0f, invH)) {
                    Point2D startLocal = invH.Transform(
                        Point2D(static_cast<float>(drag_start_canvas_.x()),
                                static_cast<float>(drag_start_canvas_.y())));
                    Point2D nowLocal = invH.Transform(
                        Point2D(static_cast<float>(drag_start_canvas_.x()) + dx,
                                static_cast<float>(drag_start_canvas_.y()) + dy));
                    float dlu = nowLocal.x - startLocal.x;
                    float dlv = nowLocal.y - startLocal.y;

                    std::set<int> moveSet = selected_mask_point_indices_;
                    if (moveSet.empty()) moveSet.insert(active_mask_point_index_);

                    OutputMaskSettings updated = orig_output_mask_;
                    bool any = false;
                    for (int idx : moveSet) {
                        if (idx < 0 || idx >= static_cast<int>(updated.points.size())) continue;
                        // Titik polygon mask bebas keluar dari kotak transform
                        // (UV [0,1]) supaya bentuk bisa dibuat melebihi quad.
                        updated.points[idx].x = orig_output_mask_.points[idx].x + dlu;
                        updated.points[idx].y = orig_output_mask_.points[idx].y + dlv;
                        any = true;
                    }
                    if (any) {
                        DisplayModel::Instance().UpdateOutputMaskSettings(canvas->id, selSrc->id, updated);
                    }
                }
            } else {
                OutputTransform updated = orig_output_;
                if (active_mask_point_index_ >= 0 && active_mask_point_index_ < 4) {
                    updated.corners[active_mask_point_index_].x =
                        orig_output_.corners[active_mask_point_index_].x + dx;
                    updated.corners[active_mask_point_index_].y =
                        orig_output_.corners[active_mask_point_index_].y + dy;
                    updated.UpdateDerivedTransform();
                    DisplayModel::Instance().UpdateSourceOutput(canvas->id, selSrc->id, updated);
                }
            }
            SyncRenderState();
            return;
        }

        OutputTransform updated = orig_output_;
        int subX = std::max(1, updated.subdivisionX);
        int subY = std::max(1, updated.subdivisionY);
        int colPts = subX + 1;
        int rowPts = subY + 1;
        if ((subX > 1 || subY > 1) && static_cast<int>(updated.grid_points.size()) != colPts * rowPts) {
            updated.RebuildGridPoints();
            orig_output_.grid_points = updated.grid_points;
        }

        bool onlyGridPoints = selected_corner_indices_.empty() && !selected_grid_indices_.empty();
        if (onlyGridPoints && (subX > 1 || subY > 1) && shiftDown) {
            // Shift+drag: titik bergerak mengikuti bilinear iso-line perspektif
            // (bukan parallel shift, tapi geser sepanjang garis kurva perspektif).
            QPointF tl(orig_output_.corners[0].x, orig_output_.corners[0].y);
            QPointF tr(orig_output_.corners[1].x, orig_output_.corners[1].y);
            QPointF br(orig_output_.corners[2].x, orig_output_.corners[2].y);
            QPointF bl(orig_output_.corners[3].x, orig_output_.corners[3].y);

            // Hitung anchor UV (titik yang sedang di-drag)
            int anchorIdx = (active_grid_index_ >= 0 && selected_grid_indices_.count(active_grid_index_))
                                ? active_grid_index_
                                : *selected_grid_indices_.begin();
            int r0 = anchorIdx / colPts;
            int c0 = anchorIdx % colPts;
            double u0 = static_cast<double>(c0) / static_cast<double>(std::max(1, subX));
            double v0 = static_cast<double>(r0) / static_cast<double>(std::max(1, subY));

            // Tangent direction di anchor untuk menentukan axis dominan
            QPointF dirU0 = (tr - tl) * (1.0 - v0) + (br - bl) * v0;
            QPointF dirV0 = (bl - tl) * (1.0 - u0) + (br - tr) * u0;
            double lenU0 = std::hypot(dirU0.x(), dirU0.y());
            double lenV0 = std::hypot(dirV0.x(), dirV0.y());
            QPointF unitU0 = (lenU0 > 1.0) ? (dirU0 / lenU0) : QPointF(1.0, 0.0);
            QPointF unitV0 = (lenV0 > 1.0) ? (dirV0 / lenV0) : QPointF(0.0, 1.0);

            double projU = QPointF::dotProduct(delta, unitU0);
            double projV = QPointF::dotProduct(delta, unitV0);
            bool lockHorizontal = (std::fabs(projU) >= std::fabs(projV));

            // t: fraksi pergeseran UV (normalized 0-1 relatif terhadap total edge)
            // lockHorizontal: geser sepanjang u-axis (baris tetap, kolom bergerak)
            // !lockHorizontal: geser sepanjang v-axis (kolom tetap, baris bergerak)
            if (lockHorizontal) {
                // t = delta UV dalam u-direction pada baris anchor
                double lenUAnchor = std::hypot(dirU0.x(), dirU0.y());
                double t = (lenUAnchor > 1.0) ? (projU / lenUAnchor) : (projU / 100.0);
                // u baru anchor setelah geser
                double uAnchorNew = std::clamp(u0 + t, 0.0, 1.0);
                double uDelta = uAnchorNew - u0;
                for (int idx : selected_grid_indices_) {
                    if (idx < 0 || idx >= static_cast<int>(updated.grid_points.size())) continue;
                    int r = idx / colPts;
                    int c = idx % colPts;
                    double vk = static_cast<double>(r) / static_cast<double>(std::max(1, subY));
                    double uk = static_cast<double>(c) / static_cast<double>(std::max(1, subX));
                    double ukNew = std::clamp(uk + uDelta, 0.0, 1.0);
                    // Posisi bilinear di iso-line v=vk, u=ukNew (titik di garis perspektif)
                    QPointF bilinearPos = tl * (1.0-ukNew) * (1.0-vk)
                                       + tr *       ukNew  * (1.0-vk)
                                       + bl * (1.0-ukNew) *       vk
                                       + br *       ukNew  *       vk;
                    // Offset warp dari posisi bilinear awal (preserve user deformation)
                    double ukOrig = static_cast<double>(c) / static_cast<double>(std::max(1, subX));
                    QPointF bilinearOrig = tl * (1.0-ukOrig) * (1.0-vk)
                                        + tr *       ukOrig  * (1.0-vk)
                                        + bl * (1.0-ukOrig) *       vk
                                        + br *       ukOrig  *       vk;
                    QPointF warp(orig_output_.grid_points[idx].x - static_cast<float>(bilinearOrig.x()),
                                 orig_output_.grid_points[idx].y - static_cast<float>(bilinearOrig.y()));
                    updated.grid_points[idx].x = static_cast<float>(bilinearPos.x()) + warp.x();
                    updated.grid_points[idx].y = static_cast<float>(bilinearPos.y()) + warp.y();
                }
            } else {
                // Geser sepanjang v-axis (kolom tetap, baris bergerak)
                double lenVAnchor = std::hypot(dirV0.x(), dirV0.y());
                double t = (lenVAnchor > 1.0) ? (projV / lenVAnchor) : (projV / 100.0);
                double vAnchorNew = std::clamp(v0 + t, 0.0, 1.0);
                double vDelta = vAnchorNew - v0;
                for (int idx : selected_grid_indices_) {
                    if (idx < 0 || idx >= static_cast<int>(updated.grid_points.size())) continue;
                    int r = idx / colPts;
                    int c = idx % colPts;
                    double uk = static_cast<double>(c) / static_cast<double>(std::max(1, subX));
                    double vk = static_cast<double>(r) / static_cast<double>(std::max(1, subY));
                    double vkNew = std::clamp(vk + vDelta, 0.0, 1.0);
                    // Posisi bilinear di iso-line u=uk, v=vkNew
                    QPointF bilinearPos = tl * (1.0-uk) * (1.0-vkNew)
                                       + tr *       uk  * (1.0-vkNew)
                                       + bl * (1.0-uk) *       vkNew
                                       + br *       uk  *       vkNew;
                    // Offset warp dari posisi bilinear awal (preserve user deformation)
                    double vkOrig = static_cast<double>(r) / static_cast<double>(std::max(1, subY));
                    QPointF bilinearOrig = tl * (1.0-uk) * (1.0-vkOrig)
                                        + tr *       uk  * (1.0-vkOrig)
                                        + bl * (1.0-uk) *       vkOrig
                                        + br *       uk  *       vkOrig;
                    QPointF warp(orig_output_.grid_points[idx].x - static_cast<float>(bilinearOrig.x()),
                                 orig_output_.grid_points[idx].y - static_cast<float>(bilinearOrig.y()));
                    updated.grid_points[idx].x = static_cast<float>(bilinearPos.x()) + warp.x();
                    updated.grid_points[idx].y = static_cast<float>(bilinearPos.y()) + warp.y();
                }
            }
            DisplayModel::Instance().UpdateSourceOutput(canvas->id, selSrc->id, updated);
            SyncRenderState();
            return;
        }

        float dx = static_cast<float>(delta.x());
        float dy = static_cast<float>(delta.y());
        if (shiftDown) {
            if (std::fabs(dx) >= std::fabs(dy)) dy = 0.0f;
            else dx = 0.0f;
        } else if (snapActive) {
            float anchorX = 0.0f, anchorY = 0.0f;
            bool hasAnchor = false;
            if (active_pin_index_ >= 0 && active_pin_index_ < 4) {
                anchorX = orig_output_.corners[active_pin_index_].x + dx;
                anchorY = orig_output_.corners[active_pin_index_].y + dy;
                hasAnchor = true;
            } else if (active_grid_index_ >= 0 && active_grid_index_ < static_cast<int>(orig_output_.grid_points.size())) {
                anchorX = orig_output_.grid_points[active_grid_index_].x + dx;
                anchorY = orig_output_.grid_points[active_grid_index_].y + dy;
                hasAnchor = true;
            }
            if (hasAnchor) {
                float ds = 0.0f, line = 0.0f;
                if (FindBestSnapDelta({anchorX}, snapTargets.x, snapThresh, ds, line)) {
                    dx += ds;
                    active_snap_x_.push_back(line);
                }
                if (FindBestSnapDelta({anchorY}, snapTargets.y, snapThresh, ds, line)) {
                    dy += ds;
                    active_snap_y_.push_back(line);
                }
            }
        }

        for (int ci : selected_corner_indices_) {
            if (ci >= 0 && ci < 4) {
                updated.corners[ci].x = orig_output_.corners[ci].x + dx;
                updated.corners[ci].y = orig_output_.corners[ci].y + dy;
            }
        }

        if ((subX > 1 || subY > 1) && static_cast<int>(updated.grid_points.size()) == colPts * rowPts) {
            float dcx[4], dcy[4];
            for (int i = 0; i < 4; ++i) {
                dcx[i] = updated.corners[i].x - orig_output_.corners[i].x;
                dcy[i] = updated.corners[i].y - orig_output_.corners[i].y;
            }
            for (int r = 0; r < rowPts; ++r) {
                float v = static_cast<float>(r) / static_cast<float>(std::max(1, subY));
                for (int c = 0; c < colPts; ++c) {
                    int idx = r * colPts + c;
                    if (selected_grid_indices_.count(idx)) {
                        updated.grid_points[idx].x = orig_output_.grid_points[idx].x + dx;
                        updated.grid_points[idx].y = orig_output_.grid_points[idx].y + dy;
                    } else if (!selected_corner_indices_.empty()) {
                        float u = static_cast<float>(c) / static_cast<float>(std::max(1, subX));
                        float w0 = (1.0f - u) * (1.0f - v);
                        float w1 = u * (1.0f - v);
                        float w2 = u * v;
                        float w3 = (1.0f - u) * v;
                        updated.grid_points[idx].x = orig_output_.grid_points[idx].x + w0 * dcx[0] + w1 * dcx[1] + w2 * dcx[2] + w3 * dcx[3];
                        updated.grid_points[idx].y = orig_output_.grid_points[idx].y + w0 * dcy[0] + w1 * dcy[1] + w2 * dcy[2] + w3 * dcy[3];
                    }
                }
            }
        }

        if (!selected_corner_indices_.empty()) {
            updated.UpdateDerivedTransform();
        }
        DisplayModel::Instance().UpdateSourceOutput(canvas->id, selSrc->id, updated);
        SyncRenderState();
    }
}

void InteractiveViewport::mouseReleaseEvent(QMouseEvent*) {
    if (!drag_moved_) {
        if (!pending_click_switch_id_.empty()) {
            selected_mask_point_indices_.clear();
            DisplayModel::Instance().SelectSource(pending_click_switch_id_);
        } else if (!pending_click_deselect_id_.empty()) {
            selected_mask_point_indices_.clear();
            DisplayModel::Instance().SelectSource(pending_click_deselect_id_);
        } else if (pending_click_deselect_corner_ >= 0) {
            selected_corner_indices_.clear();
            selected_grid_indices_.clear();
            selected_corner_indices_.insert(pending_click_deselect_corner_);
        } else if (pending_click_deselect_grid_ >= 0) {
            selected_corner_indices_.clear();
            selected_grid_indices_.clear();
            selected_grid_indices_.insert(pending_click_deselect_grid_);
        } else if (marquee_active_ && !marquee_additive_) {
            selected_corner_indices_.clear();
            selected_grid_indices_.clear();
            selected_mask_point_indices_.clear();
            DisplayModel::Instance().ClearSelection();
        }
    } else if (marquee_active_ && !marquee_additive_) {
        auto* canvas = DisplayModel::Instance().GetActiveCanvas();
        auto* selSrc = DisplayModel::Instance().GetSelectedSource();
        if (canvas && DisplayModel::Instance().GetActiveTab() == CanvasViewTab::Output &&
            DisplayModel::Instance().GetEditMode() == OutputEditMode::EditPoint &&
            selSrc && selected_corner_indices_.empty() && selected_grid_indices_.empty()) {
            QPolygonF marqueePoly(marquee_rect_canvas_);
            std::vector<std::string> hitFrames;
            for (const auto& s : canvas->sources) {
                if (s.visible && !s.locked && IsOutputTransformType(s.type) && SourceOutputPolygon(s).intersects(marqueePoly)) {
                    hitFrames.push_back(s.id);
                }
            }
            if (hitFrames.empty()) {
                DisplayModel::Instance().ClearSelection();
            } else {
                DisplayModel::Instance().SetSelectedSources(hitFrames, hitFrames.front());
            }
        }
    }

    drag_mode_ = DragMode::None;
    active_handle_ = HandleType::None;
    active_pin_index_ = -1;
    active_grid_index_ = -1;
    active_mask_point_index_ = -1;
    marquee_active_ = false;
    marquee_additive_ = false;
    marquee_toggle_ = false;
    drag_undo_pushed_ = false;
    drag_moved_ = false;
    pending_click_deselect_id_.clear();
    pending_click_switch_id_.clear();
    pending_click_switch_id_.clear();
    pending_click_deselect_corner_ = -1;
    pending_click_deselect_grid_ = -1;
    orig_multi_inputs_.clear();
    orig_multi_outputs_.clear();
    active_snap_x_.clear();
    active_snap_y_.clear();
    setCursor((is_space_down_ || is_hand_tool_mode_) ? Qt::OpenHandCursor : Qt::ArrowCursor);
    SyncRenderState();
}

void InteractiveViewport::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) return;

    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    auto* selSrc = DisplayModel::Instance().GetSelectedSource();
    if (!canvas || !selSrc || selSrc->locked) return;
    if (DisplayModel::Instance().GetActiveTab() != CanvasViewTab::Output) return;
    if (DisplayModel::Instance().GetEditMode() != OutputEditMode::EditPoint) return;

    // Output Masking: double-click di dekat garis tepi polygon menambah titik
    // baru pada sisi tersebut. Titik hasil tambahan bebas digeser ke mana saja.
    if (IsOutputMaskType(selSrc->type)) {
        if (selSrc->output_mask.shape == MaskShape::Circle) return;
        OutputMaskSettings omBase = selSrc->output_mask;
        omBase.EnsureValid();
        const auto& pts = omBase.points;
        const int n = static_cast<int>(pts.size());
        if (n < 3 || n >= 64) return;

        QPointF canvasPt = WidgetToCanvas(QPointF(event->pos()));
        Matrix3x3 invH;
        if (!HomographySolver::FindInverseHomography(selSrc->output.corners, 1.0f, 1.0f, invH)) return;

        float bestDist2 = std::numeric_limits<float>::max();
        int bestEdge = -1;
        QPointF bestProj;
        for (int i = 0; i < n; ++i) {
            QPointF a = OutputMaskLocalToCanvas(selSrc->output, pts[i]);
            QPointF b = OutputMaskLocalToCanvas(selSrc->output, pts[(i + 1) % n]);
            QPointF ab = b - a;
            double len2 = ab.x() * ab.x() + ab.y() * ab.y();
            double t = 0.0;
            if (len2 > 1e-9) {
                t = ((canvasPt.x() - a.x()) * ab.x() + (canvasPt.y() - a.y()) * ab.y()) / len2;
                t = std::clamp(t, 0.0, 1.0);
            }
            QPointF proj = a + ab * t;
            float dx = static_cast<float>(proj.x() - canvasPt.x());
            float dy = static_cast<float>(proj.y() - canvasPt.y());
            float d2 = dx * dx + dy * dy;
            if (d2 < bestDist2) {
                bestDist2 = d2;
                bestEdge = i;
                bestProj = proj;
            }
        }

        float hitRadius = 14.0f / std::max(0.1f, zoom_);
        if (bestEdge < 0 || bestDist2 > hitRadius * hitRadius) return;

        Point2D local = invH.Transform(Point2D(static_cast<float>(bestProj.x()),
                                               static_cast<float>(bestProj.y())));
        OutputMaskSettings om = selSrc->output_mask;
        om.EnsureValid();
        Point2D inserted(local.x, local.y);
        om.points.insert(om.points.begin() + bestEdge + 1, inserted);

        DisplayModel::Instance().PushUndoState("Add Mask Point");
        DisplayModel::Instance().UpdateOutputMaskSettings(canvas->id, selSrc->id, om);
        SyncRenderState();
        event->accept();
        return;
    }

    if (!IsFrameType(selSrc->type)) return;

    // Check if double-click landed on a grid mesh point (not a corner pin).
    QPointF canvasPt = WidgetToCanvas(QPointF(event->pos()));
    int sx = std::max(1, selSrc->output.subdivisionX);
    int sy = std::max(1, selSrc->output.subdivisionY);
    if (sx <= 1 && sy <= 1) return; // no interior mesh points

    int gIdx = HitTestGridPoints(selSrc->output.grid_points, selSrc->output.subdivisionX, selSrc->output.subdivisionY, canvasPt, 14.0f);
    if (gIdx < 0) return;

    // Compute the projective "home" position for this grid point from the 4 corners.
    int colPts = sx + 1;
    int row = gIdx / colPts;
    int col = gIdx % colPts;
    float u = (sx > 0) ? static_cast<float>(col) / sx : 0.0f;
    float v = (sy > 0) ? static_cast<float>(row) / sy : 0.0f;
    Point2D homePos = selSrc->output.HomographyPoint(u, v);

    // Check if already at home position (avoid unnecessary undo entry).
    OutputTransform ot = selSrc->output;
    float dx = ot.grid_points[gIdx].x - homePos.x;
    float dy = ot.grid_points[gIdx].y - homePos.y;
    if (dx*dx + dy*dy < 0.01f) return; // already at home

    DisplayModel::Instance().PushUndoState("Reset Mesh Point");
    ot.grid_points[gIdx] = homePos;
    DisplayModel::Instance().UpdateSourceOutput(canvas->id, selSrc->id, ot);
    SyncRenderState();
    event->accept();
}

void InteractiveViewport::contextMenuEvent(QContextMenuEvent* event) {
    auto* canvas = DisplayModel::Instance().GetActiveCanvas();
    if (!canvas) return;

    QPointF canvasPt = WidgetToCanvas(QPointF(event->pos()));
    CanvasViewTab activeTab = DisplayModel::Instance().GetActiveTab();
    const auto& curSelIds = DisplayModel::Instance().GetSelectedSourceIds();
    int rightClickMaskPoint = -1;

    auto selectHitOrPreserve = [&](const std::string& hitId) {
        if (IsIdInList(curSelIds, hitId) && curSelIds.size() > 1) {
            DisplayModel::Instance().SetSelectedSources(curSelIds, hitId);
        } else {
            DisplayModel::Instance().SelectSource(hitId);
        }
    };

    if (activeTab == CanvasViewTab::Input) {
        bool selectedUnderCursor = false;
        auto frames = canvas->GetFrames();
        for (auto it = frames.rbegin(); it != frames.rend(); ++it) {
            auto* f = *it;
            if (!f || !f->visible || f->locked) continue;
            if (QRectF(f->input.x, f->input.y, f->input.width, f->input.height).contains(canvasPt)) {
                selectHitOrPreserve(f->id);
                selectedUnderCursor = true;
                break;
            }
        }
        if (!selectedUnderCursor) {
            auto inputs = canvas->GetInputSources();
            for (auto it = inputs.rbegin(); it != inputs.rend(); ++it) {
                auto* in = *it;
                if (!in || !in->visible || in->locked) continue;
                QPointF local = CanvasToLocalInput(in->input, canvasPt);
                if (QRectF(-in->input.width * 0.5f, -in->input.height * 0.5f, in->input.width, in->input.height).contains(local)) {
                    selectHitOrPreserve(in->id);
                    break;
                }
            }
        }
    } else {
        auto frames = canvas->GetFrames();
        bool hitAny = false;

        // 1. Mask point under the cursor always wins, even over a Frame. This is
        //    what makes MSK editable/selectable when it sits below a Frame.
        {
            auto masks = canvas->GetOutputMasks();
            for (auto it = masks.rbegin(); it != masks.rend(); ++it) {
                auto* m = *it;
                if (!m || !m->visible || m->locked) continue;
                if (m->output_mask.shape == MaskShape::Circle) continue;
                int idx = HitTestMaskPenPoints(*m, canvasPt, 14.0f);
                if (idx >= 0) {
                    selectHitOrPreserve(m->id);
                    if (!selected_mask_point_indices_.count(idx) ||
                        DisplayModel::Instance().GetSelectedSourceId() != m->id) {
                        selected_mask_point_indices_.clear();
                        selected_mask_point_indices_.insert(idx);
                    }
                    active_mask_point_index_ = idx;
                    rightClickMaskPoint = idx;
                    hitAny = true;
                    break;
                }
            }
        }

        // 2. Keep an already-selected mask when right-clicking inside it.
        if (!hitAny) {
            auto* sel = DisplayModel::Instance().GetSelectedSource();
            if (sel && IsOutputMaskType(sel->type) && sel->visible && !sel->locked &&
                OutputMaskPolygon(*sel).containsPoint(canvasPt, Qt::OddEvenFill)) {
                hitAny = true;
            }
        }

        // 3. Frames.
        if (!hitAny) {
            for (auto it = frames.rbegin(); it != frames.rend(); ++it) {
                auto* f = *it;
                if (!f || !f->visible || f->locked) continue;
                if (FrameOutputPolygon(f->output).containsPoint(canvasPt, Qt::OddEvenFill)) {
                    selectHitOrPreserve(f->id);
                    hitAny = true;
                    break;
                }
            }
        }

        // 4. Mask interiors (when no frame is under the cursor).
        if (!hitAny) {
            auto masks = canvas->GetOutputMasks();
            for (auto it = masks.rbegin(); it != masks.rend(); ++it) {
                auto* m = *it;
                if (!m || !m->visible || m->locked) continue;
                if (OutputMaskPolygon(*m).containsPoint(canvasPt, Qt::OddEvenFill)) {
                    selectHitOrPreserve(m->id);
                    break;
                }
            }
        }
    }

    auto* selSrc = DisplayModel::Instance().GetSelectedSource();
    std::vector<std::string> selIds = DisplayModel::Instance().GetSelectedSourceIds();
    QMenu menu(window() ? window() : this);

    if (selSrc) {
        std::string cid = canvas->id;
        std::string sid = selSrc->id;
        bool editable = !selSrc->locked;

        // Right-click on a mask point (or a multi-point selection) offers delete.
        if (activeTab == CanvasViewTab::Output && IsOutputMaskType(selSrc->type) &&
            selSrc->output_mask.shape != MaskShape::Circle && !selSrc->locked) {
            std::vector<int> delPts;
            if (rightClickMaskPoint >= 0) {
                if (selected_mask_point_indices_.count(rightClickMaskPoint)) {
                    delPts.assign(selected_mask_point_indices_.begin(), selected_mask_point_indices_.end());
                } else {
                    delPts.push_back(rightClickMaskPoint);
                }
            } else if (!selected_mask_point_indices_.empty()) {
                delPts.assign(selected_mask_point_indices_.begin(), selected_mask_point_indices_.end());
            }
            if (!delPts.empty()) {
                QString label = delPts.size() > 1
                    ? QString("Delete %1 Points").arg(delPts.size())
                    : QString("Delete Point");
                QAction* actDelPt = menu.addAction(label, [cid, sid, delPts]() {
                    auto* s = DisplayModel::Instance().GetSourceById(cid, sid);
                    if (!s || s->locked) return;
                    OutputMaskSettings om = s->output_mask;
                    om.EnsureValid();
                    std::vector<int> sorted(delPts.rbegin(), delPts.rend());
                    bool changed = false;
                    for (int idx : sorted) {
                        if (om.points.size() <= 3) break;
                        if (idx >= 0 && idx < static_cast<int>(om.points.size())) {
                            om.points.erase(om.points.begin() + idx);
                            changed = true;
                        }
                    }
                    if (changed) {
                        DisplayModel::Instance().PushUndoState("Delete Mask Point");
                        DisplayModel::Instance().UpdateOutputMaskSettings(cid, sid, om);
                    }
                });
                actDelPt->setEnabled(true);
                menu.addSeparator();
            }
        }

        if (activeTab == CanvasViewTab::Output && IsFrameType(selSrc->type)) {
            std::vector<std::string> targets = selIds.empty() ? std::vector<std::string>{sid} : selIds;
            bool anyUnlockedFrame = false;
            for (const auto& tId : targets) {
                auto* s = DisplayModel::Instance().GetSourceById(cid, tId);
                if (s && IsFrameType(s->type) && !s->locked) anyUnlockedFrame = true;
            }
            QAction* actMatchTop = menu.addAction("Match Input", [cid, targets]() {
                for (const auto& tId : targets) {
                    auto* s = DisplayModel::Instance().GetSourceById(cid, tId);
                    if (s && IsFrameType(s->type) && !s->locked) {
                        DisplayModel::Instance().MatchFrameOutputToInput(cid, tId);
                    }
                }
            });
            actMatchTop->setEnabled(anyUnlockedFrame);
            menu.addSeparator();
        }

        auto* transformMenu = menu.addMenu("Transform");
        QAction* actReset = transformMenu->addAction("Reset Transform (Ctrl+R)", [cid, sid]() {
            DisplayModel::Instance().ResetSourceTransform(cid, sid);
        });
        actReset->setEnabled(editable);

        QAction* actFit = transformMenu->addAction("Fit to Screen (Ctrl+F)", [cid, sid]() {
            DisplayModel::Instance().FitSourceToCanvas(cid, sid, false);
        });
        actFit->setEnabled(editable);

        QAction* actStretch = transformMenu->addAction("Stretch to Screen", [cid, sid]() {
            DisplayModel::Instance().FitSourceToCanvas(cid, sid, true);
        });
        actStretch->setEnabled(editable);

        QAction* actCenter = transformMenu->addAction("Center to Screen (Ctrl+E)", [cid, sid]() {
            DisplayModel::Instance().CenterSourceInCanvas(cid, sid);
        });
        actCenter->setEnabled(editable);

        transformMenu->addSeparator();
        QAction* actFlipH = transformMenu->addAction("Flip Horizontal", [cid, sid]() {
            auto* s = DisplayModel::Instance().GetSourceById(cid, sid);
            if (!s || s->locked) return;
            DisplayModel::Instance().PushUndoState("Flip Horizontal");
            InputTransform t = s->input;
            t.flip_h = !t.flip_h;
            DisplayModel::Instance().UpdateSourceInput(cid, sid, t);
        });
        actFlipH->setCheckable(true);
        actFlipH->setChecked(selSrc->input.flip_h);
        actFlipH->setEnabled(editable);

        QAction* actFlipV = transformMenu->addAction("Flip Vertical", [cid, sid]() {
            auto* s = DisplayModel::Instance().GetSourceById(cid, sid);
            if (!s || s->locked) return;
            DisplayModel::Instance().PushUndoState("Flip Vertical");
            InputTransform t = s->input;
            t.flip_v = !t.flip_v;
            DisplayModel::Instance().UpdateSourceInput(cid, sid, t);
        });
        actFlipV->setCheckable(true);
        actFlipV->setChecked(selSrc->input.flip_v);
        actFlipV->setEnabled(editable);

        if (activeTab == CanvasViewTab::Output && IsFrameType(selSrc->type)) {
            transformMenu->addSeparator();
            QAction* actResetPersp = transformMenu->addAction("Reset Perspective", [cid, sid]() {
                auto* c = DisplayModel::Instance().GetCanvasById(cid);
                auto* s = DisplayModel::Instance().GetSourceById(cid, sid);
                if (!c || !s || s->locked) return;
                DisplayModel::Instance().PushUndoState("Reset Perspective");
                OutputTransform ot = s->output;
                ot.ResetCorners(static_cast<float>(c->width), static_cast<float>(c->height));
                DisplayModel::Instance().UpdateSourceOutput(cid, sid, ot);
            });
            actResetPersp->setEnabled(editable);
        }

        auto* orderMenu = menu.addMenu("Order");
        orderMenu->addAction("Move Up", [cid, sid]() { DisplayModel::Instance().MoveSource(cid, sid, -1); });
        orderMenu->addAction("Move Down", [cid, sid]() { DisplayModel::Instance().MoveSource(cid, sid, 1); });

        menu.addSeparator();
        menu.addAction("Duplicate (Ctrl+D)", [cid, sid]() { DisplayModel::Instance().DuplicateSource(cid, sid); });
        menu.addAction("Copy (Ctrl+C)", [cid, sid]() { DisplayModel::Instance().CopySource(cid, sid); });
        QAction* actPaste = menu.addAction("Paste (Ctrl+V)", [cid]() { DisplayModel::Instance().PasteSource(cid); });
        actPaste->setEnabled(DisplayModel::Instance().HasCopiedSource());

        menu.addSeparator();
        menu.addAction(selSrc->visible ? "Hide" : "Show", [cid, sid, vis = !selSrc->visible]() {
            DisplayModel::Instance().SetSourceVisible(cid, sid, vis);
        });
        menu.addAction(selSrc->locked ? "Unlock" : "Lock", [cid, sid, lck = !selSrc->locked]() {
            DisplayModel::Instance().SetSourceLocked(cid, sid, lck);
        });

        menu.addSeparator();
        QAction* actDel = menu.addAction("Remove (Del)", [cid, sid, selIds]() {
            if (selIds.size() > 1) {
                DisplayModel::Instance().RemoveSelectedSources(cid);
            } else {
                DisplayModel::Instance().RemoveSource(cid, sid);
            }
        });
        actDel->setEnabled(editable || selIds.size() > 1);
    } else {
        QAction* actPaste = menu.addAction("Paste (Ctrl+V)", [cid = canvas->id]() {
            DisplayModel::Instance().PasteSource(cid);
        });
        actPaste->setEnabled(DisplayModel::Instance().HasCopiedSource());
    }

    menu.addSeparator();
    menu.addAction("Scale to Window", this, &InteractiveViewport::ZoomFit);
    menu.exec(event->globalPos());
}

void InteractiveViewport::wheelEvent(QWheelEvent* event) {
    float numDegrees = event->angleDelta().y() / 8.0f;
    float numSteps = numDegrees / 15.0f;
    float factor = std::pow(1.15f, numSteps);

    QPointF mousePos = event->position();
    QPointF canvasPosBefore = WidgetToCanvas(mousePos);

    SetZoom(zoom_ * factor);

    QPointF canvasPosAfter = WidgetToCanvas(mousePos);
    pan_offset_ += (canvasPosAfter - canvasPosBefore) * zoom_;
    SyncRenderState();
}

} // namespace AeriaDisplay
