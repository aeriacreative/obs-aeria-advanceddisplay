#pragma once

#include <QPixmap>
#include <string>
#include <vector>
#include <unordered_map>
#include <mutex>
#include <obs.h>

namespace AeriaDisplay {

class VideoFeedCapture {
public:
    static VideoFeedCapture& Instance();

    // Captures the live Program Out feed (or current scene)
    QPixmap CaptureProgramOut(int targetW = 640, int targetH = 360);

    // Captures a specific Scene or Source by name
    QPixmap CaptureSourceByName(const std::string& name, int targetW = 640, int targetH = 360);

    // Synchronize which sources are kept active/showing for live playback
    void SyncActiveSources(const std::vector<std::string>& sourceNames);

    // Release all active tracked sources
    void ReleaseAllActiveSources();

    // Cleans up persistent graphics resources on exit
    void ReleaseResources();

private:
    VideoFeedCapture();
    ~VideoFeedCapture();

    QPixmap CaptureSourceInternal(obs_source_t* source, int targetW, int targetH);

    struct CaptureTarget {
        gs_texrender_t* texrender = nullptr;
        gs_stagesurf_t* stagesurf = nullptr;
        uint64_t last_used_frame = 0;
    };

    std::unordered_map<std::string, obs_source_t*> active_sources_;
    std::mutex sources_mutex_;

    std::unordered_map<uint64_t, CaptureTarget> targets_;
    uint64_t frame_counter_ = 0;
};

} // namespace AeriaDisplay
