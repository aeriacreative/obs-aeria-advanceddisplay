#pragma once

#include <QPixmap>
#include <string>
#include <obs.h>

namespace AeriaDisplay {

class VideoFeedCapture {
public:
    static VideoFeedCapture& Instance();

    // Captures the live Program Out feed (or current scene)
    QPixmap CaptureProgramOut(int targetW = 640, int targetH = 360);

    // Captures a specific Scene or Source by name
    QPixmap CaptureSourceByName(const std::string& name, int targetW = 640, int targetH = 360);

    // Cleans up persistent graphics resources on exit
    void ReleaseResources();

private:
    VideoFeedCapture();
    ~VideoFeedCapture();

    QPixmap CaptureSourceInternal(obs_source_t* source, int targetW, int targetH);
    void SetActiveShowingSource(obs_source_t* source);

    obs_source_t* active_showing_source_ = nullptr;
    gs_texrender_t* texrender_ = nullptr;
    gs_stagesurf_t* stagesurf_ = nullptr;
    int current_w_ = 0;
    int current_h_ = 0;
};

} // namespace AeriaDisplay
