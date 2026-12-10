#pragma once

#include "display-types.hpp"
#include <QObject>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>
#include <string>
#include <cstdint>

namespace AeriaDisplay {

class DisplayModel : public QObject {
    Q_OBJECT

public:
    static DisplayModel& Instance();

    void InitDefault(uint32_t width = 1920, uint32_t height = 1080);
    bool LoadFromConfig(const DisplayConfig& config);
    const DisplayConfig& GetConfig() const { return config_; }
    DisplayConfig& GetConfigMutable() { return config_; }
    // Thread-safe copy of the whole config (locks the model). Use when iterating
    // canvases from a non-UI thread instead of holding GetConfig()'s reference.
    DisplayConfig GetConfigCopy() const;

    // Canvas management
    VirtualCanvas* GetActiveCanvas();
    const VirtualCanvas* GetActiveCanvas() const;
    VirtualCanvas* GetCanvasById(const std::string& id);
    bool GetCanvasSnapshot(const std::string& id, VirtualCanvas& outCanvas) const;
    void SetActiveCanvas(const std::string& id);

    std::string AddCanvas(const std::string& name = "New Canvas", uint32_t width = 1920, uint32_t height = 1080);
    bool RemoveCanvas(const std::string& id);
    bool RenameCanvas(const std::string& id, const std::string& newName);
    std::string DuplicateCanvas(const std::string& id);
    void CopyCanvas(const std::string& id);
    std::string PasteCanvas();
    bool HasCopiedCanvas() const { return copied_canvas_.has_value(); }
    bool MoveCanvas(const std::string& id, int delta); // -1 up, +1 down
    bool MoveCanvasToIndex(const std::string& id, int targetIndex);
    void SetCanvasSize(const std::string& id, uint32_t w, uint32_t h);
    void SetCanvasProjectorMonitor(const std::string& id, int monitorIndex);
    void SetCanvasWindowProjector(const std::string& id, bool open);

    // Source / Frame management
    CanvasSource* GetSelectedSource();
    const CanvasSource* GetSelectedSource() const;
    CanvasSource* GetSourceById(const std::string& canvasId, const std::string& sourceId);
    void SelectSource(const std::string& sourceId);
    void SetSelectedSources(const std::vector<std::string>& sourceIds, const std::string& primaryId = "");
    void ClearSelection();
    const std::string& GetSelectedSourceId() const { return selected_source_id_; }
    const std::vector<std::string>& GetSelectedSourceIds() const { return selected_source_ids_; }
    bool IsSourceSelected(const std::string& sourceId) const;

    std::string AddSource(const std::string& canvasId, SourceType type, const std::string& name = "", const std::string& targetName = "");
    bool RemoveSource(const std::string& canvasId, const std::string& sourceId);
    bool RemoveSelectedSources(const std::string& canvasId);
    bool RenameSource(const std::string& canvasId, const std::string& sourceId, const std::string& newName);
    std::string DuplicateSource(const std::string& canvasId, const std::string& sourceId);
    void CopySource(const std::string& canvasId, const std::string& sourceId);
    std::string PasteSource(const std::string& canvasId);
    bool HasCopiedSource() const { return copied_source_.has_value(); }
    bool MoveSource(const std::string& canvasId, const std::string& sourceId, int delta);
    bool MoveSourceToIndex(const std::string& canvasId, const std::string& sourceId, int targetIndex);

    void SetSourceVisible(const std::string& canvasId, const std::string& sourceId, bool visible);
    void SetSourceLocked(const std::string& canvasId, const std::string& sourceId, bool locked);
    void ResetSourceTransform(const std::string& canvasId, const std::string& sourceId);
    void FitSourceToCanvas(const std::string& canvasId, const std::string& sourceId, bool stretch = false);
    void CenterSourceInCanvas(const std::string& canvasId, const std::string& sourceId);
    bool MatchFrameOutputToInput(const std::string& canvasId, const std::string& sourceId);

    void UpdateSourceInput(const std::string& canvasId, const std::string& sourceId, const InputTransform& input);
    void UpdateTestCardSettings(const std::string& canvasId, const std::string& sourceId, const TestCardSettings& tc);
    void UpdateOutputMaskSettings(const std::string& canvasId, const std::string& sourceId,
                                  const OutputMaskSettings& mask);
    void UpdateSourceOutput(const std::string& canvasId, const std::string& sourceId, const OutputTransform& output);
    void UpdateSourceCanvasFeed(const std::string& canvasId, const std::string& sourceId, CanvasFeed feed);
    void UpdateSourceInputsBatch(const std::string& canvasId,
                                 const std::vector<std::pair<std::string, InputTransform>>& updates);
    void UpdateSourceOutputsBatch(const std::string& canvasId,
                                  const std::vector<std::pair<std::string, OutputTransform>>& updates);

    // View tab & modes
    CanvasViewTab GetActiveTab() const { return active_tab_; }
    void SetActiveTab(CanvasViewTab tab);

    OutputEditMode GetEditMode() const { return edit_mode_; }
    void SetEditMode(OutputEditMode mode);

    bool IsSnappingEnabled() const { return config_.snapping_enabled; }
    void SetSnappingEnabled(bool enabled);

    // Undo / Redo
    void PushUndoState(const std::string& description = "");
    bool CanUndo() const;
    bool CanRedo() const;
    void Undo();
    void Redo();
    // Incremented only when Undo/Redo actually restores a snapshot. UI edit-burst
    // coalescing watches this to start a fresh undo entry after a history jump.
    uint64_t GetHistoryGeneration() const { return history_generation_; }

signals:
    void ConfigChanged();
    void ActiveCanvasChanged(const std::string& canvasId);
    void CanvasListChanged();
    void SourceListChanged();
    void SelectedSourceChanged(const std::string& sourceId);
    void SourceTransformChanged(const std::string& sourceId);
    void TabChanged(CanvasViewTab tab);
    void EditModeChanged(OutputEditMode mode);
    void UndoRedoStateChanged();
    void ProjectorMonitorChanged(const std::string& canvasId, int monitor);

private:
    explicit DisplayModel(QObject* parent = nullptr);
    ~DisplayModel() override = default;

    DisplayConfig config_;
    std::string selected_source_id_;
    std::vector<std::string> selected_source_ids_;
    CanvasViewTab active_tab_ = CanvasViewTab::Input;
    OutputEditMode edit_mode_ = OutputEditMode::Transform;

    // Undo / Redo stack of serialized states
    std::vector<std::string> undo_stack_;
    std::vector<std::string> redo_stack_;
    bool is_undoing_redoing_ = false;
    uint64_t history_generation_ = 0;
    std::optional<VirtualCanvas> copied_canvas_;
    std::optional<CanvasSource> copied_source_;
    // Recursive: several accessors nest (e.g. GetSelectedSource -> GetActiveCanvas
    // -> GetCanvasById) while callers may already hold the lock.
    mutable std::recursive_mutex config_mutex_;
};

} // namespace AeriaDisplay
