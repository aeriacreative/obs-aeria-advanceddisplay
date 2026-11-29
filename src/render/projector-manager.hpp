#pragma once

#include <QObject>
#include <QPointer>
#include <QStringList>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace AeriaDisplay {

struct MonitorInfo {
    int index = -1; // -1 for None, 0, 1, 2...
    std::string name;
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    bool is_primary = false;
};

class ProjectorManager : public QObject {
    Q_OBJECT

public:
    static ProjectorManager& Instance();

    std::vector<MonitorInfo> GetAvailableMonitors() const;
    QStringList GetMonitorNamesList() const;

    bool StartFullscreenProjector(const std::string& canvasId);
    bool StopFullscreenProjector(const std::string& canvasId);
    bool IsFullscreenProjectorActive(const std::string& canvasId) const;

    bool StartWindowProjector(const std::string& canvasId);
    bool StopWindowProjector(const std::string& canvasId);
    bool IsWindowProjectorActive(const std::string& canvasId) const;

    // Quick actions for Tools menu
    void StartAllConfiguredProjectors();
    void StopAllProjectors();
    bool HasAnyActiveProjector() const;

    // Restore window projectors flagged in the saved config (call at startup,
    // after OBS finished loading and the main window exists).
    void RestoreWindowProjectors();

signals:
    void ProjectorStateChanged(const std::string& canvasId);

private:
    explicit ProjectorManager(QObject* parent = nullptr);
    ~ProjectorManager() override = default;

    std::unordered_set<std::string> active_fullscreen_canvases_;
    std::unordered_set<std::string> active_window_canvases_;
    std::unordered_map<std::string, QPointer<QObject>> fullscreen_projectors_;
    std::unordered_map<std::string, QPointer<QObject>> window_projectors_;
};

} // namespace AeriaDisplay
