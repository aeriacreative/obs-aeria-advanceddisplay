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
    std::vector<obs_source_t*> toRelease;
    std::vector<std::pair<std::string, obs_source_t*>> toAcquire;

    {
        std::lock_guard<std::mutex> lock(sources_mutex_);

        // 1. Collect sources no longer needed (release outside mutex)
        for (auto it = active_sources_.begin(); it != active_sources_.end(); ) {
            bool stillNeeded = std::find(sourceNames.begin(), sourceNames.end(), it->first) != sourceNames.end();
            if (!stillNeeded) {
                if (it->second) {
                    toRelease.push_back(it->second);
                }
                it = active_sources_.erase(it);
            } else {
                ++it;
            }
        }

        // 2. Determine missing source names
        for (const auto& name : sourceNames) {
            if (name.empty()) continue;
            if (active_sources_.find(name) == active_sources_.end()) {
                toAcquire.emplace_back(name, nullptr);
            }
        }
    }

    for (obs_source_t* src : toRelease) {
        obs_source_dec_showing(src);
        obs_source_dec_active(src);
        obs_source_release(src);
    }

    // 3. Acquire and activate outside mutex
    std::vector<std::pair<std::string, obs_source_t*>> acquired;
    for (auto& entry : toAcquire) {
        obs_source_t* source = obs_get_source_by_name(entry.first.c_str());
        if (source) {
            obs_source_inc_showing(source);
            obs_source_inc_active(source);
            acquired.emplace_back(entry.first, source);
        }
    }

    if (!acquired.empty()) {
        std::vector<obs_source_t*> extraRelease;
        {
            std::lock_guard<std::mutex> lock(sources_mutex_);
            for (auto& item : acquired) {
                if (active_sources_.find(item.first) == active_sources_.end()) {
                    active_sources_[item.first] = item.second;
                } else {
                    extraRelease.push_back(item.second);
                }
            }
        }
        for (obs_source_t* src : extraRelease) {
            obs_source_dec_showing(src);
            obs_source_dec_active(src);
            obs_source_release(src);
        }
    }
}

void VideoFeedCapture::ReleaseAllActiveSources() {
    std::unordered_map<std::string, obs_source_t*> localCopy;
    {
        std::lock_guard<std::mutex> lock(sources_mutex_);
        localCopy.swap(active_sources_);
    }
    for (auto& pair : localCopy) {
        if (pair.second) {
            obs_source_dec_showing(pair.second);
            obs_source_dec_active(pair.second);
            obs_source_release(pair.second);
        }
    }
}

void VideoFeedCapture::ReleaseResources() {
    ReleaseAllActiveSources();
}

} // namespace AeriaDisplay
