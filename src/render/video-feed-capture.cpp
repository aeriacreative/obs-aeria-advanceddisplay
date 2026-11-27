#include "video-feed-capture.hpp"
#include <algorithm>

namespace AeriaDisplay {

VideoFeedCapture& VideoFeedCapture::Instance() {
    static VideoFeedCapture s_instance;
    return s_instance;
}

VideoFeedCapture::VideoFeedCapture() = default;

VideoFeedCapture::~VideoFeedCapture() {
    // Only clear bookkeeping if OBS already tore down; ReleaseResources() is
    // called explicitly during OBS_FRONTEND_EVENT_EXIT and obs_module_unload().
    std::lock_guard<std::mutex> lock(sources_mutex_);
    active_sources_.clear();
}

void VideoFeedCapture::SyncActiveSources(const std::vector<std::string>& sourceNames) {
    std::lock_guard<std::mutex> lock(sources_mutex_);

    // 1. Untrack sources that are no longer needed
    for (auto it = active_sources_.begin(); it != active_sources_.end(); ) {
        bool stillNeeded = std::find(sourceNames.begin(), sourceNames.end(), it->first) != sourceNames.end();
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

    // 2. Track new sources so their internal frames/playback stay active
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
}

} // namespace AeriaDisplay
