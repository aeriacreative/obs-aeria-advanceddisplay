#pragma once

#include <string>
#include <vector>
#include <unordered_map>
#include <mutex>
#include <obs.h>

namespace AeriaDisplay {

// Keeps persistent showing/active references for sources previewed in the editor
// without touching obs_enter_graphics() or performing CPU readbacks.
class VideoFeedCapture {
public:
    static VideoFeedCapture& Instance();

    void SyncActiveSources(const std::vector<std::string>& sourceNames);
    void ReleaseAllActiveSources();
    void ReleaseResources();

private:
    VideoFeedCapture();
    ~VideoFeedCapture();

    std::unordered_map<std::string, obs_source_t*> active_sources_;
    std::mutex sources_mutex_;
};

} // namespace AeriaDisplay
