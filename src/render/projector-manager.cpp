#include "projector-manager.hpp"
#include "canvas-source-obs.hpp"
#include "core/display-model.hpp"
#include <obs-frontend-api.h>
#include <QApplication>
#include <QGuiApplication>
#include <QScreen>
#include <QWidget>
#include <QWindow>
#include <cstring>

namespace AeriaDisplay {

namespace {

bool IsObsProjectorWindow(QWidget* widget) {
    if (!widget || !widget->isWindow()) return false;

    if (QWindow* handle = widget->windowHandle()) {
        if (handle->property("isOBSProjectorWindow").toBool()) return true;
    }

    const char* className = widget->metaObject()->className();
    return className && std::strstr(className, "OBSProjector") != nullptr;
}

std::unordered_set<QWidget*> SnapshotProjectorWindows() {
    std::unordered_set<QWidget*> windows;
    for (QWidget* widget : QApplication::topLevelWidgets()) {
        if (IsObsProjectorWindow(widget)) windows.insert(widget);
    }
    return windows;
}

QWidget* FindNewProjectorWindow(const std::unordered_set<QWidget*>& before) {
    for (QWidget* widget : QApplication::topLevelWidgets()) {
        if (widget && before.find(widget) == before.end() &&
            IsObsProjectorWindow(widget)) {
            return widget;
        }
    }
    return nullptr;
}

QWidget* FindProjectorWindowBySourceName(const std::string& sourceName) {
    if (sourceName.empty()) return nullptr;
    const QString marker = QString::fromStdString(sourceName);
    for (QWidget* widget : QApplication::topLevelWidgets()) {
        if (IsObsProjectorWindow(widget) &&
            widget->windowTitle().contains(marker, Qt::CaseInsensitive)) {
            return widget;
        }
    }
    return nullptr;
}

QWidget* ProjectorWidget(const QPointer<QObject>& pointer) {
    return pointer ? qobject_cast<QWidget*>(pointer.data()) : nullptr;
}

} // namespace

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

    // Clean up a stale entry if the user closed the OBS projector manually.
    auto activeIt = active_fullscreen_canvases_.find(canvasId);
    if (activeIt != active_fullscreen_canvases_.end()) {
        auto ptrIt = fullscreen_projectors_.find(canvasId);
        if (ptrIt != fullscreen_projectors_.end() && !ptrIt->second.isNull()) {
            return true;
        }
        active_fullscreen_canvases_.erase(activeIt);
        fullscreen_projectors_.erase(canvasId);
    }

    // Ensure OBS source exists for this canvas
    obs_source_t* src = CanvasSourceObs::GetOrCreateSourceForCanvas(canvas->id, canvas->name);
    if (!src) return false;

    const char* srcName = obs_source_get_name(src);
    const auto before = SnapshotProjectorWindows();
    obs_frontend_open_projector("Source", canvas->projector_monitor, nullptr, srcName);

    QWidget* projector = FindNewProjectorWindow(before);
    if (!projector) {
        projector = FindProjectorWindowBySourceName(srcName ? srcName : "");
    }
    if (projector) {
        fullscreen_projectors_[canvasId] = projector;
        connect(projector, &QObject::destroyed, this, [this, canvasId]() {
            auto it = fullscreen_projectors_.find(canvasId);
            if (it == fullscreen_projectors_.end() || !it->second.isNull()) return;
            fullscreen_projectors_.erase(it);
            active_fullscreen_canvases_.erase(canvasId);
            emit ProjectorStateChanged(canvasId);
        });
    }

    active_fullscreen_canvases_.insert(canvasId);
    emit ProjectorStateChanged(canvasId);
    return true;
}

bool ProjectorManager::StopFullscreenProjector(const std::string& canvasId) {
    bool wasActive = active_fullscreen_canvases_.erase(canvasId) > 0;

    auto ptrIt = fullscreen_projectors_.find(canvasId);
    if (ptrIt != fullscreen_projectors_.end()) {
        if (QWidget* projector = ProjectorWidget(ptrIt->second)) {
            projector->close();
            wasActive = true;
        }
        fullscreen_projectors_.erase(ptrIt);
    }

    if (wasActive) {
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

    // Clean up a stale entry if the user closed the OBS projector manually.
    auto activeIt = active_window_canvases_.find(canvasId);
    if (activeIt != active_window_canvases_.end()) {
        auto ptrIt = window_projectors_.find(canvasId);
        if (ptrIt != window_projectors_.end() && !ptrIt->second.isNull()) {
            return true;
        }
        active_window_canvases_.erase(activeIt);
        window_projectors_.erase(canvasId);
    }

    obs_source_t* src = CanvasSourceObs::GetOrCreateSourceForCanvas(canvas->id, canvas->name);
    if (!src) return false;

    const char* srcName = obs_source_get_name(src);
    // Monitor -1 in OBS opens Windowed Projector!
    const auto before = SnapshotProjectorWindows();
    obs_frontend_open_projector("Source", -1, nullptr, srcName);

    QWidget* projector = FindNewProjectorWindow(before);
    if (!projector) {
        projector = FindProjectorWindowBySourceName(srcName ? srcName : "");
    }
    if (projector) {
        window_projectors_[canvasId] = projector;
        connect(projector, &QObject::destroyed, this, [this, canvasId]() {
            auto it = window_projectors_.find(canvasId);
            if (it == window_projectors_.end() || !it->second.isNull()) return;
            window_projectors_.erase(it);
            active_window_canvases_.erase(canvasId);
            emit ProjectorStateChanged(canvasId);
        });
    }

    active_window_canvases_.insert(canvasId);
    emit ProjectorStateChanged(canvasId);
    return true;
}

bool ProjectorManager::StopWindowProjector(const std::string& canvasId) {
    bool wasActive = active_window_canvases_.erase(canvasId) > 0;

    auto ptrIt = window_projectors_.find(canvasId);
    if (ptrIt != window_projectors_.end()) {
        if (QWidget* projector = ProjectorWidget(ptrIt->second)) {
            projector->close();
            wasActive = true;
        }
        window_projectors_.erase(ptrIt);
    }

    if (wasActive) {
        emit ProjectorStateChanged(canvasId);
        return true;
    }
    return false;
}

bool ProjectorManager::IsWindowProjectorActive(const std::string& canvasId) const {
    return active_window_canvases_.find(canvasId) != active_window_canvases_.end();
}

void ProjectorManager::StartAllConfiguredProjectors() {
    const DisplayConfig config = DisplayModel::Instance().GetConfigCopy();
    for (const auto& canvas : config.canvases) {
        if (canvas.projector_monitor >= 0) {
            StartFullscreenProjector(canvas.id);
        }
        if (canvas.window_projector_open) {
            StartWindowProjector(canvas.id);
        }
    }
}

void ProjectorManager::RestoreWindowProjectors() {
    const DisplayConfig config = DisplayModel::Instance().GetConfigCopy();
    for (const auto& canvas : config.canvases) {
        if (canvas.window_projector_open) {
            StartWindowProjector(canvas.id);
        }
    }
}

void ProjectorManager::StopAllProjectors() {
    auto fullscreenCopy = active_fullscreen_canvases_;
    for (const auto& cid : fullscreenCopy) {
        StopFullscreenProjector(cid);
    }

    auto windowCopy = active_window_canvases_;
    for (const auto& cid : windowCopy) {
        StopWindowProjector(cid);
    }

    // Also close any tracked projector that is no longer in the active sets.
    for (auto& entry : fullscreen_projectors_) {
        if (QWidget* projector = ProjectorWidget(entry.second)) {
            projector->close();
        }
    }
    for (auto& entry : window_projectors_) {
        if (QWidget* projector = ProjectorWidget(entry.second)) {
            projector->close();
        }
    }

    fullscreen_projectors_.clear();
    window_projectors_.clear();
    active_fullscreen_canvases_.clear();
    active_window_canvases_.clear();
}

bool ProjectorManager::HasAnyActiveProjector() const {
    return !active_fullscreen_canvases_.empty() || !active_window_canvases_.empty();
}

} // namespace AeriaDisplay
