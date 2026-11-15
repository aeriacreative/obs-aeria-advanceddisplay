#include "projector-manager.hpp"
#include "canvas-source-obs.hpp"
#include "core/display-model.hpp"
#include <obs-frontend-api.h>
#include <QGuiApplication>
#include <QScreen>

namespace AeriaDisplay {

ProjectorManager& ProjectorManager::Instance() {
    static ProjectorManager s_instance;
    return s_instance;
}

ProjectorManager::ProjectorManager(QObject* parent) : QObject(parent) {
    // Connect to monitor change signal if user changes projector monitor
    connect(&DisplayModel::Instance(), &DisplayModel::ProjectorMonitorChanged,
            this, [this](const std::string& canvasId, int newMonitor) {
        if (IsFullscreenProjectorActive(canvasId)) {
            StopFullscreenProjector(canvasId);
            if (newMonitor >= 0) {
                StartFullscreenProjector(canvasId);
            }
        }
    });
}

std::vector<MonitorInfo> ProjectorManager::GetAvailableMonitors() const {
    std::vector<MonitorInfo> monitors;

    // Index -1: None
    MonitorInfo noneMon;
    noneMon.index = -1;
    noneMon.name = "None";
    monitors.push_back(noneMon);

    auto screens = QGuiApplication::screens();
    QScreen* primary = QGuiApplication::primaryScreen();

    for (int i = 0; i < screens.size(); ++i) {
        QScreen* screen = screens[i];
        if (!screen) continue;

        QRect geom = screen->geometry();
        MonitorInfo m;
        m.index = i;
        m.x = geom.x();
        m.y = geom.y();
        m.width = geom.width();
        m.height = geom.height();
        m.is_primary = (screen == primary);

        m.name = "Monitor " + std::to_string(i + 1) + " (" +
                 std::to_string(m.width) + "x" + std::to_string(m.height) + ")";
        if (m.is_primary) m.name += " [Primary]";

        monitors.push_back(m);
    }

    return monitors;
}

QStringList ProjectorManager::GetMonitorNamesList() const {
    QStringList list;
    auto mons = GetAvailableMonitors();
    for (const auto& m : mons) {
        list.append(QString::fromStdString(m.name));
    }
    return list;
}

bool ProjectorManager::StartFullscreenProjector(const std::string& canvasId) {
    auto* canvas = DisplayModel::Instance().GetCanvasById(canvasId);
    if (!canvas || canvas->projector_monitor < 0) return false;

    // Ensure OBS source exists for this canvas
    obs_source_t* src = CanvasSourceObs::GetOrCreateSourceForCanvas(canvas->id, canvas->name);
    if (!src) return false;

    const char* srcName = obs_source_get_name(src);
    obs_frontend_open_projector("Source", canvas->projector_monitor, nullptr, srcName);

    active_fullscreen_canvases_.insert(canvasId);
    emit ProjectorStateChanged(canvasId);
    return true;
}

bool ProjectorManager::StopFullscreenProjector(const std::string& canvasId) {
    if (active_fullscreen_canvases_.find(canvasId) != active_fullscreen_canvases_.end()) {
        active_fullscreen_canvases_.erase(canvasId);
        emit ProjectorStateChanged(canvasId);
        return true;
    }
    return false;
}

bool ProjectorManager::IsFullscreenProjectorActive(const std::string& canvasId) const {
    return active_fullscreen_canvases_.find(canvasId) != active_fullscreen_canvases_.end();
}

bool ProjectorManager::StartWindowProjector(const std::string& canvasId) {
    auto* canvas = DisplayModel::Instance().GetCanvasById(canvasId);
    if (!canvas) return false;

    obs_source_t* src = CanvasSourceObs::GetOrCreateSourceForCanvas(canvas->id, canvas->name);
    if (!src) return false;

    const char* srcName = obs_source_get_name(src);
    // Monitor -1 in OBS opens Windowed Projector!
    obs_frontend_open_projector("Source", -1, nullptr, srcName);

    active_window_canvases_.insert(canvasId);
    emit ProjectorStateChanged(canvasId);
    return true;
}

bool ProjectorManager::StopWindowProjector(const std::string& canvasId) {
    if (active_window_canvases_.find(canvasId) != active_window_canvases_.end()) {
        active_window_canvases_.erase(canvasId);
        emit ProjectorStateChanged(canvasId);
        return true;
    }
    return false;
}

bool ProjectorManager::IsWindowProjectorActive(const std::string& canvasId) const {
    return active_window_canvases_.find(canvasId) != active_window_canvases_.end();
}

void ProjectorManager::StartAllConfiguredProjectors() {
    const auto& config = DisplayModel::Instance().GetConfig();
    for (const auto& canvas : config.canvases) {
        if (canvas.projector_monitor >= 0) {
            StartFullscreenProjector(canvas.id);
        }
    }
}

void ProjectorManager::StopAllProjectors() {
    auto activeCopy = active_fullscreen_canvases_;
    for (const auto& cid : activeCopy) {
        StopFullscreenProjector(cid);
    }
    active_window_canvases_.clear();
}

bool ProjectorManager::HasAnyActiveProjector() const {
    return !active_fullscreen_canvases_.empty() || !active_window_canvases_.empty();
}

} // namespace AeriaDisplay
