#include "video-feed-capture.hpp"
#include <graphics/graphics.h>
#include <graphics/vec4.h>
#include <obs-frontend-api.h>
#include <QImage>

namespace AeriaDisplay {

VideoFeedCapture& VideoFeedCapture::Instance() {
    static VideoFeedCapture s_instance;
    return s_instance;
}

VideoFeedCapture::VideoFeedCapture() = default;

VideoFeedCapture::~VideoFeedCapture() {
    ReleaseResources();
}

void VideoFeedCapture::SetActiveShowingSource(obs_source_t* source) {
    if (active_showing_source_ == source) return;

    if (active_showing_source_) {
        obs_source_dec_showing(active_showing_source_);
        obs_source_release(active_showing_source_);
        active_showing_source_ = nullptr;
    }

    if (source) {
        active_showing_source_ = obs_source_get_ref(source);
        obs_source_inc_showing(active_showing_source_);
    }
}

void VideoFeedCapture::ReleaseResources() {
    SetActiveShowingSource(nullptr);

    obs_enter_graphics();
    if (stagesurf_) {
        gs_stagesurface_destroy(stagesurf_);
        stagesurf_ = nullptr;
    }
    if (texrender_) {
        gs_texrender_destroy(texrender_);
        texrender_ = nullptr;
    }
    obs_leave_graphics();
    current_w_ = 0;
    current_h_ = 0;
}

QPixmap VideoFeedCapture::CaptureProgramOut(int targetW, int targetH) {
    // Primary: Channel 0 is always the true Program Out (both in Studio and standard mode)
    obs_source_t* progSource = obs_get_output_source(0);
    if (!progSource) {
        // Fallback to current scene
        progSource = obs_frontend_get_current_scene();
    }
    if (!progSource) {
        return QPixmap();
    }

    QPixmap result = CaptureSourceInternal(progSource, targetW, targetH);
    obs_source_release(progSource);
    return result;
}

QPixmap VideoFeedCapture::CaptureSourceByName(const std::string& name, int targetW, int targetH) {
    if (name.empty()) return QPixmap();

    obs_source_t* source = obs_get_source_by_name(name.c_str());
    if (!source) return QPixmap();

    QPixmap result = CaptureSourceInternal(source, targetW, targetH);
    obs_source_release(source);
    return result;
}

QPixmap VideoFeedCapture::CaptureSourceInternal(obs_source_t* source, int targetW, int targetH) {
    if (!source || targetW <= 0 || targetH <= 0) return QPixmap();

    // Keep source showing continuously so media decoders stay active and ticking
    SetActiveShowingSource(source);

    uint32_t srcW = obs_source_get_width(source);
    uint32_t srcH = obs_source_get_height(source);
    if (srcW == 0 || srcH == 0) {
        obs_video_info ovi;
        if (obs_get_video_info(&ovi)) {
            srcW = ovi.base_width;
            srcH = ovi.base_height;
        }
    }
    if (srcW == 0 || srcH == 0) return QPixmap();

    QPixmap result;

    obs_enter_graphics();

    // Recreate staging surfaces if size changed
    if (current_w_ != targetW || current_h_ != targetH || !texrender_ || !stagesurf_) {
        if (stagesurf_) gs_stagesurface_destroy(stagesurf_);
        if (texrender_) gs_texrender_destroy(texrender_);
        texrender_ = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
        stagesurf_ = gs_stagesurface_create(targetW, targetH, GS_RGBA);
        current_w_ = targetW;
        current_h_ = targetH;
    }

    if (texrender_ && stagesurf_) {
        if (gs_texrender_begin(texrender_, targetW, targetH)) {
            vec4 clearColor;
            vec4_set(&clearColor, 0.0f, 0.0f, 0.0f, 0.0f);
            gs_clear(GS_CLEAR_COLOR, &clearColor, 0.0f, 0);
            gs_ortho(0.0f, static_cast<float>(targetW), 0.0f, static_cast<float>(targetH), -100.0f, 100.0f);

            gs_blend_state_push();
            gs_blend_function(GS_BLEND_ONE, GS_BLEND_ZERO);

            float scaleX = static_cast<float>(targetW) / static_cast<float>(srcW);
            float scaleY = static_cast<float>(targetH) / static_cast<float>(srcH);

            gs_matrix_push();
            gs_matrix_scale3f(scaleX, scaleY, 1.0f);
            obs_source_video_render(source);
            gs_matrix_pop();

            gs_blend_state_pop();
            gs_texrender_end(texrender_);

            gs_stage_texture(stagesurf_, gs_texrender_get_texture(texrender_));
        }

        uint8_t* videoData = nullptr;
        uint32_t videoLinesize = 0;
        if (gs_stagesurface_map(stagesurf_, &videoData, &videoLinesize)) {
            QImage image(targetW, targetH, QImage::Format_RGBX8888);
            int linesize = image.bytesPerLine();
            for (int y = 0; y < targetH; ++y) {
                memcpy(image.scanLine(y), videoData + (y * videoLinesize), linesize);
            }
            gs_stagesurface_unmap(stagesurf_);
            result = QPixmap::fromImage(image);
        }
    }

    obs_leave_graphics();
    return result;
}

} // namespace AeriaDisplay
