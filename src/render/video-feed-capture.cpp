#include "video-feed-capture.hpp"
#include <graphics/graphics.h>
#include <graphics/vec4.h>
#include <obs-frontend-api.h>
#include <QImage>
#include <algorithm>

namespace AeriaDisplay {

VideoFeedCapture& VideoFeedCapture::Instance() {
    static VideoFeedCapture s_instance;
    return s_instance;
}

VideoFeedCapture::VideoFeedCapture() = default;

VideoFeedCapture::~VideoFeedCapture() {
    ReleaseResources();
}

void VideoFeedCapture::SyncActiveSources(const std::vector<std::string>& sourceNames) {
    std::lock_guard<std::mutex> lock(sources_mutex_);

    // 1. Untrack sources that are no longer in sourceNames
    for (auto it = active_sources_.begin(); it != active_sources_.end(); ) {
        bool stillNeeded = false;
        for (const auto& name : sourceNames) {
            if (it->first == name) {
                stillNeeded = true;
                break;
            }
        }
        if (!stillNeeded) {
            if (it->second) {
                obs_source_dec_showing(it->second);
                obs_source_dec_active(it->second);
                obs_source_release(it->second);
            }
            it = active_sources_.erase(it);
        } else {
            ++it;
        }
    }

    // 2. Track new sources that are in sourceNames
    for (const auto& name : sourceNames) {
        if (name.empty()) continue;
        if (active_sources_.find(name) == active_sources_.end()) {
            obs_source_t* source = obs_get_source_by_name(name.c_str());
            if (source) {
                obs_source_inc_showing(source);
                obs_source_inc_active(source);
                active_sources_[name] = source;
            }
        }
    }
}

void VideoFeedCapture::ReleaseAllActiveSources() {
    std::lock_guard<std::mutex> lock(sources_mutex_);
    for (auto& pair : active_sources_) {
        if (pair.second) {
            obs_source_dec_showing(pair.second);
            obs_source_dec_active(pair.second);
            obs_source_release(pair.second);
        }
    }
    active_sources_.clear();
}

void VideoFeedCapture::ReleaseResources() {
    ReleaseAllActiveSources();

    obs_enter_graphics();
    for (auto& kv : targets_) {
        if (kv.second.stagesurf) {
            gs_stagesurface_destroy(kv.second.stagesurf);
            kv.second.stagesurf = nullptr;
        }
        if (kv.second.texrender) {
            gs_texrender_destroy(kv.second.texrender);
            kv.second.texrender = nullptr;
        }
    }
    targets_.clear();
    obs_leave_graphics();
}

QPixmap VideoFeedCapture::CaptureProgramOut(int targetW, int targetH) {
    obs_source_t* progSource = obs_get_output_source(0);
    if (!progSource) {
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

    obs_source_t* source = nullptr;
    {
        std::lock_guard<std::mutex> lock(sources_mutex_);
        auto it = active_sources_.find(name);
        if (it != active_sources_.end() && it->second) {
            source = obs_source_get_ref(it->second);
        }
    }

    if (!source) {
        source = obs_get_source_by_name(name.c_str());
        if (source) {
            std::lock_guard<std::mutex> lock(sources_mutex_);
            if (active_sources_.find(name) == active_sources_.end()) {
                obs_source_inc_showing(source);
                obs_source_inc_active(source);
                active_sources_[name] = obs_source_get_ref(source);
            }
        }
    }

    if (!source) return QPixmap();

    QPixmap result = CaptureSourceInternal(source, targetW, targetH);
    obs_source_release(source);
    return result;
}

QPixmap VideoFeedCapture::CaptureSourceInternal(obs_source_t* source, int targetW, int targetH) {
    if (!source || targetW <= 0 || targetH <= 0) return QPixmap();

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

    int capW = std::clamp(targetW, 64, 960);
    int capH = std::clamp(targetH, 64, 540);
    uint64_t key = (static_cast<uint64_t>(capW) << 32) | static_cast<uint32_t>(capH);

    QPixmap result;

    obs_enter_graphics();

    if (targets_.find(key) == targets_.end() && targets_.size() >= 10) {
        uint64_t oldestKey = 0;
        uint64_t oldestFrame = UINT64_MAX;
        for (const auto& kv : targets_) {
            if (kv.second.last_used_frame < oldestFrame) {
                oldestFrame = kv.second.last_used_frame;
                oldestKey = kv.first;
            }
        }
        auto oldIt = targets_.find(oldestKey);
        if (oldIt != targets_.end()) {
            if (oldIt->second.stagesurf) gs_stagesurface_destroy(oldIt->second.stagesurf);
            if (oldIt->second.texrender) gs_texrender_destroy(oldIt->second.texrender);
            targets_.erase(oldIt);
        }
    }

    CaptureTarget& target = targets_[key];
    if (!target.texrender) target.texrender = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
    if (!target.stagesurf) target.stagesurf = gs_stagesurface_create(capW, capH, GS_RGBA);
    target.last_used_frame = ++frame_counter_;

    if (target.texrender && target.stagesurf) {
        // Reset rendered flag every frame so gs_texrender_begin actually renders new video!
        gs_texrender_reset(target.texrender);

        bool staged = false;
        if (gs_texrender_begin(target.texrender, capW, capH)) {
            vec4 clearColor;
            vec4_set(&clearColor, 0.0f, 0.0f, 0.0f, 0.0f);
            gs_clear(GS_CLEAR_COLOR, &clearColor, 0.0f, 0);
            gs_ortho(0.0f, static_cast<float>(capW), 0.0f, static_cast<float>(capH), -100.0f, 100.0f);

            gs_blend_state_push();
            gs_reset_blend_state();

            float scaleX = static_cast<float>(capW) / static_cast<float>(srcW);
            float scaleY = static_cast<float>(capH) / static_cast<float>(srcH);

            gs_matrix_push();
            gs_matrix_scale3f(scaleX, scaleY, 1.0f);
            obs_source_inc_showing(source);
            obs_source_video_render(source);
            obs_source_dec_showing(source);
            gs_matrix_pop();

            gs_blend_state_pop();
            gs_texrender_end(target.texrender);

            gs_stage_texture(target.stagesurf, gs_texrender_get_texture(target.texrender));
            staged = true;
        }

        if (staged) {
            uint8_t* videoData = nullptr;
            uint32_t videoLinesize = 0;
            if (gs_stagesurface_map(target.stagesurf, &videoData, &videoLinesize)) {
                QImage image(capW, capH, QImage::Format_RGBA8888_Premultiplied);
                int linesize = image.bytesPerLine();
                for (int y = 0; y < capH; ++y) {
                    memcpy(image.scanLine(y), videoData + (y * videoLinesize), linesize);
                }
                gs_stagesurface_unmap(target.stagesurf);
                result = QPixmap::fromImage(image);
            }
        }
    }

    obs_leave_graphics();
    return result;
}

} // namespace AeriaDisplay
