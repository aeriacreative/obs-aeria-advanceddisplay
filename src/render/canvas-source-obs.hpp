#pragma once

#include <obs-module.h>
#include <graphics/graphics.h>
#include <string>
#include <memory>

namespace AeriaDisplay {

class CanvasSourceObs {
public:
    static void RegisterSource();
    static void Shutdown();
    static obs_source_t* GetOrCreateSourceForCanvas(const std::string& canvasId, const std::string& canvasName);
    static void DestroySourceForCanvas(const std::string& canvasId);
    static void RenderCanvas(const std::string& canvasId, uint32_t width, uint32_t height);
    static void RenderCanvasInputPreview(const std::string& canvasId, const gs_rect* clipRect = nullptr);
    static void RenderCanvasOutputPreview(const std::string& canvasId, uint32_t width, uint32_t height);
};

} // namespace AeriaDisplay
