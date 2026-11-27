#include "display-model.hpp"
#include "display-serializer.hpp"
#include <algorithm>

namespace AeriaDisplay {

DisplayModel& DisplayModel::Instance() {
    static DisplayModel s_instance;
    return s_instance;
}

DisplayModel::DisplayModel(QObject* parent) : QObject(parent) {
    InitDefault();
}

void DisplayModel::InitDefault(uint32_t width, uint32_t height) {
    {
        std::lock_guard<std::mutex> lock(config_mutex_);
        config_ = DisplaySerializer::CreateDefaultConfig(width, height);
        if (!config_.canvases.empty()) {
            config_.active_canvas_id = config_.canvases[0].id;
            if (!config_.canvases[0].sources.empty()) {
                selected_source_id_ = config_.canvases[0].sources[0].id;
            }
        }
    }
    undo_stack_.clear();
    redo_stack_.clear();
    PushUndoState("Init");
}

bool DisplayModel::LoadFromConfig(const DisplayConfig& config) {
    {
        std::lock_guard<std::mutex> lock(config_mutex_);
        config_ = config;
        if (config_.canvases.empty()) {
            config_ = DisplaySerializer::CreateDefaultConfig(1920, 1080);
        }
        if (config_.active_canvas_id.empty()) {
            config_.active_canvas_id = config_.canvases[0].id;
        } else {
            bool found = false;
            for (const auto& c : config_.canvases) {
                if (c.id == config_.active_canvas_id) { found = true; break; }
            }
            if (!found) config_.active_canvas_id = config_.canvases[0].id;
        }
        VirtualCanvas* activeCanvas = nullptr;
        for (auto& c : config_.canvases) {
            if (c.id == config_.active_canvas_id) { activeCanvas = &c; break; }
        }
        if (activeCanvas && !activeCanvas->sources.empty()) {
            selected_source_id_ = activeCanvas->sources[0].id;
        } else {
            selected_source_id_.clear();
        }
    }

    undo_stack_.clear();
    redo_stack_.clear();
    PushUndoState("Load");

    emit ConfigChanged();
    emit CanvasListChanged();
    emit ActiveCanvasChanged(config_.active_canvas_id);
    emit SourceListChanged();
    emit SelectedSourceChanged(selected_source_id_);
    return true;
}

VirtualCanvas* DisplayModel::GetActiveCanvas() {
    return GetCanvasById(config_.active_canvas_id);
}

const VirtualCanvas* DisplayModel::GetActiveCanvas() const {
    for (const auto& c : config_.canvases) {
        if (c.id == config_.active_canvas_id) return &c;
    }
    return nullptr;
}

VirtualCanvas* DisplayModel::GetCanvasById(const std::string& id) {
    for (auto& c : config_.canvases) {
        if (c.id == id) return &c;
    }
    return nullptr;
}

bool DisplayModel::GetCanvasSnapshot(const std::string& id, VirtualCanvas& outCanvas) const {
    std::lock_guard<std::mutex> lock(config_mutex_);
    for (const auto& c : config_.canvases) {
        if (c.id == id) {
            outCanvas = c;
            return true;
        }
    }
    return false;
}

void DisplayModel::SetActiveCanvas(const std::string& id) {
    if (config_.active_canvas_id != id && GetCanvasById(id)) {
        config_.active_canvas_id = id;
        auto* canvas = GetActiveCanvas();
        if (canvas && !canvas->sources.empty()) {
            selected_source_id_ = canvas->sources[0].id;
        } else {
            selected_source_id_.clear();
        }
        emit ActiveCanvasChanged(id);
        emit SourceListChanged();
        emit SelectedSourceChanged(selected_source_id_);
    }
}

std::string DisplayModel::AddCanvas(const std::string& name, uint32_t width, uint32_t height) {
    PushUndoState("Add Canvas");
    static int s_canvasCounter = 0;
    VirtualCanvas vc;
    {
        std::lock_guard<std::mutex> lock(config_mutex_);
        do {
            vc.id = "canvas_" + std::to_string(++s_canvasCounter);
        } while (GetCanvasById(vc.id) != nullptr);
        vc.name = name.empty() ? ("Canvas " + std::to_string(s_canvasCounter)) : name;
        vc.width = width > 0 ? width : 1920;
        vc.height = height > 0 ? height : 1080;
        vc.projector_monitor = -1; // None
        vc.window_projector_open = false;
        vc.sources.clear(); // Empty sources by default

        config_.canvases.push_back(vc);
    }
    SetActiveCanvas(vc.id);
    emit CanvasListChanged();
    return vc.id;
}

bool DisplayModel::RemoveCanvas(const std::string& id) {
    if (config_.canvases.empty()) return false;

    PushUndoState("Remove Canvas");
    bool removed = false;
    {
        std::lock_guard<std::mutex> lock(config_mutex_);
        auto it = std::find_if(config_.canvases.begin(), config_.canvases.end(),
                               [&id](const VirtualCanvas& c) { return c.id == id; });
        if (it != config_.canvases.end()) {
            config_.canvases.erase(it);
            if (config_.active_canvas_id == id) {
                config_.active_canvas_id = config_.canvases.empty() ? "" : config_.canvases[0].id;
            }
            auto* activeCanvas = GetActiveCanvas();
            if (activeCanvas && !activeCanvas->sources.empty()) {
                selected_source_id_ = activeCanvas->sources[0].id;
            } else {
                selected_source_id_.clear();
            }
            removed = true;
        }
    }
    if (removed) {
        emit CanvasListChanged();
        emit ActiveCanvasChanged(config_.active_canvas_id);
        emit SourceListChanged();
        emit SelectedSourceChanged(selected_source_id_);
        return true;
    }
    return false;
}

bool DisplayModel::MoveCanvas(const std::string& id, int delta) {
    bool moved = false;
    for (size_t i = 0; i < config_.canvases.size(); ++i) {
        if (config_.canvases[i].id == id) {
            int targetIdx = static_cast<int>(i) + delta;
            if (targetIdx >= 0 && targetIdx < static_cast<int>(config_.canvases.size())) {
                PushUndoState("Move Canvas");
                std::lock_guard<std::mutex> lock(config_mutex_);
                std::swap(config_.canvases[i], config_.canvases[targetIdx]);
                moved = true;
            }
            break;
        }
    }
    if (moved) {
        emit CanvasListChanged();
        return true;
    }
    return false;
}

void DisplayModel::SetCanvasSize(const std::string& id, uint32_t w, uint32_t h) {
    bool changed = false;
    {
        auto* canvas = GetCanvasById(id);
        if (canvas && (canvas->width != w || canvas->height != h)) {
            PushUndoState("Resize Canvas");
            std::lock_guard<std::mutex> lock(config_mutex_);
            canvas = GetCanvasById(id);
            if (canvas) {
                canvas->width = w;
                canvas->height = h;
                changed = true;
            }
        }
    }
    if (changed) {
        emit ConfigChanged();
        emit SourceTransformChanged("");
    }
}

void DisplayModel::SetCanvasProjectorMonitor(const std::string& id, int monitorIndex) {
    bool changed = false;
    {
        auto* canvas = GetCanvasById(id);
        if (canvas && canvas->projector_monitor != monitorIndex) {
            PushUndoState("Change Projector Monitor");
            std::lock_guard<std::mutex> lock(config_mutex_);
            canvas = GetCanvasById(id);
            if (canvas) {
                canvas->projector_monitor = monitorIndex;
                changed = true;
            }
        }
    }
    if (changed) {
        emit ProjectorMonitorChanged(id, monitorIndex);
        emit ConfigChanged();
    }
}

CanvasSource* DisplayModel::GetSelectedSource() {
    auto* canvas = GetActiveCanvas();
    if (!canvas) return nullptr;
    return GetSourceById(canvas->id, selected_source_id_);
}

const CanvasSource* DisplayModel::GetSelectedSource() const {
    const auto* canvas = GetActiveCanvas();
    if (!canvas) return nullptr;
    for (const auto& s : canvas->sources) {
        if (s.id == selected_source_id_) return &s;
    }
    return nullptr;
}

CanvasSource* DisplayModel::GetSourceById(const std::string& canvasId, const std::string& sourceId) {
    auto* canvas = GetCanvasById(canvasId);
    if (!canvas) return nullptr;
    for (auto& s : canvas->sources) {
        if (s.id == sourceId) return &s;
    }
    return nullptr;
}

void DisplayModel::SelectSource(const std::string& sourceId) {
    if (selected_source_id_ != sourceId) {
        selected_source_id_ = sourceId;
        emit SelectedSourceChanged(sourceId);
    }
}

std::string DisplayModel::AddSource(const std::string& canvasId, SourceType type, const std::string& name, const std::string& targetName) {
    if (!GetCanvasById(canvasId)) return "";

    PushUndoState("Add Source");
    static int s_sourceCounter = 1;
    std::string newId;
    {
        std::lock_guard<std::mutex> lock(config_mutex_);
        auto* canvas = GetCanvasById(canvasId);
        if (!canvas) return "";

        CanvasSource cs;
        do {
            cs.id = "src_" + std::to_string(++s_sourceCounter);
        } while (GetSourceById(canvasId, cs.id) != nullptr);
        cs.type = type;
        cs.target_name = targetName;

        if (!name.empty()) {
            cs.name = name;
        } else {
            switch (type) {
            case SourceType::Frame:
                cs.name = "FRAME " + std::to_string(canvas->GetFrames().size() + 1);
                break;
            case SourceType::ProgramOut:
                cs.name = "PROGRAM OUT";
                break;
            case SourceType::Scene:
                cs.name = targetName.empty() ? "SCENE" : targetName;
                break;
            case SourceType::Canvas:
                cs.name = targetName.empty() ? "CANVAS" : targetName;
                break;
            case SourceType::ObsSource:
                cs.name = targetName.empty() ? "SOURCE" : targetName;
                break;
            }
        }

        cs.input.x = 0.0f;
        cs.input.y = 0.0f;
        cs.input.width = static_cast<float>(canvas->width);
        cs.input.height = static_cast<float>(canvas->height);
        cs.output.ResetCorners(static_cast<float>(canvas->width), static_cast<float>(canvas->height));

        // Organization rule:
        // Frames go to the upper zone (beginning of sources vector)
        // Input sources go to the lower zone (end of sources vector)
        if (IsFrameType(type)) {
            size_t frameCount = canvas->GetFrames().size();
            canvas->sources.insert(canvas->sources.begin() + frameCount, cs);
        } else {
            canvas->sources.push_back(cs);
        }
        newId = cs.id;
    }

    SelectSource(newId);
    emit SourceListChanged();
    return newId;
}

bool DisplayModel::RemoveSource(const std::string& canvasId, const std::string& sourceId) {
    if (!GetCanvasById(canvasId)) return false;

    PushUndoState("Remove Source");
    bool removed = false;
    bool selectionChanged = false;
    {
        std::lock_guard<std::mutex> lock(config_mutex_);
        auto* canvas = GetCanvasById(canvasId);
        if (!canvas) return false;

        auto it = std::find_if(canvas->sources.begin(), canvas->sources.end(),
                               [&sourceId](const CanvasSource& s) { return s.id == sourceId; });
        if (it != canvas->sources.end()) {
            canvas->sources.erase(it);
            if (selected_source_id_ == sourceId) {
                selected_source_id_ = canvas->sources.empty() ? "" : canvas->sources[0].id;
                selectionChanged = true;
            }
            removed = true;
        }
    }
    if (removed) {
        if (selectionChanged) {
            emit SelectedSourceChanged(selected_source_id_);
        }
        emit SourceListChanged();
        return true;
    }
    return false;
}

bool DisplayModel::MoveSource(const std::string& canvasId, const std::string& sourceId, int delta) {
    auto* canvas = GetCanvasById(canvasId);
    if (!canvas) return false;

    bool moved = false;
    for (size_t i = 0; i < canvas->sources.size(); ++i) {
        if (canvas->sources[i].id == sourceId) {
            int targetIdx = static_cast<int>(i) + delta;
            if (targetIdx >= 0 && targetIdx < static_cast<int>(canvas->sources.size())) {
                bool currIsFrame = IsFrameType(canvas->sources[i].type);
                bool targetIsFrame = IsFrameType(canvas->sources[targetIdx].type);
                if (currIsFrame != targetIsFrame) {
                    return false;
                }

                PushUndoState("Move Source");
                std::lock_guard<std::mutex> lock(config_mutex_);
                canvas = GetCanvasById(canvasId);
                if (canvas && targetIdx < static_cast<int>(canvas->sources.size()) &&
                    i < canvas->sources.size()) {
                    std::swap(canvas->sources[i], canvas->sources[targetIdx]);
                    moved = true;
                }
            }
            break;
        }
    }
    if (moved) {
        emit SourceListChanged();
        return true;
    }
    return false;
}

void DisplayModel::UpdateSourceInput(const std::string& canvasId, const std::string& sourceId, const InputTransform& input) {
    bool updated = false;
    {
        std::lock_guard<std::mutex> lock(config_mutex_);
        auto* src = GetSourceById(canvasId, sourceId);
        if (src) {
            src->input = input;
            updated = true;
        }
    }
    if (updated) {
        emit SourceTransformChanged(sourceId);
    }
}

void DisplayModel::UpdateSourceOutput(const std::string& canvasId, const std::string& sourceId, const OutputTransform& output) {
    bool updated = false;
    {
        std::lock_guard<std::mutex> lock(config_mutex_);
        auto* src = GetSourceById(canvasId, sourceId);
        if (src) {
            src->output = output;
            updated = true;
        }
    }
    if (updated) {
        emit SourceTransformChanged(sourceId);
    }
}

void DisplayModel::SetActiveTab(CanvasViewTab tab) {
    if (active_tab_ != tab) {
        active_tab_ = tab;
        emit TabChanged(tab);
    }
}

void DisplayModel::SetEditMode(OutputEditMode mode) {
    if (edit_mode_ != mode) {
        edit_mode_ = mode;
        emit EditModeChanged(mode);
    }
}

void DisplayModel::SetSnappingEnabled(bool enabled) {
    if (config_.snapping_enabled != enabled) {
        config_.snapping_enabled = enabled;
        emit ConfigChanged();
    }
}

void DisplayModel::PushUndoState(const std::string& /*description*/) {
    if (is_undoing_redoing_) return;

    std::string stateJson = DisplaySerializer::SaveToJsonString(config_);
    undo_stack_.push_back(stateJson);
    if (undo_stack_.size() > 50) { // Limit undo history to 50
        undo_stack_.erase(undo_stack_.begin());
    }
    redo_stack_.clear();
    emit UndoRedoStateChanged();
}

bool DisplayModel::CanUndo() const {
    return undo_stack_.size() > 1; // 1 is initial state
}

bool DisplayModel::CanRedo() const {
    return !redo_stack_.empty();
}

void DisplayModel::Undo() {
    if (!CanUndo()) return;

    is_undoing_redoing_ = true;
    redo_stack_.push_back(undo_stack_.back());
    undo_stack_.pop_back();

    DisplayConfig prevConfig;
    if (DisplaySerializer::LoadFromJsonString(prevConfig, undo_stack_.back())) {
        {
            std::lock_guard<std::mutex> lock(config_mutex_);
            config_ = prevConfig;
        }
        emit ConfigChanged();
        emit CanvasListChanged();
        emit ActiveCanvasChanged(config_.active_canvas_id);
        emit SourceListChanged();
        emit SelectedSourceChanged(selected_source_id_);
    }
    is_undoing_redoing_ = false;
    emit UndoRedoStateChanged();
}

void DisplayModel::Redo() {
    if (!CanRedo()) return;

    is_undoing_redoing_ = true;
    std::string nextState = redo_stack_.back();
    redo_stack_.pop_back();
    undo_stack_.push_back(nextState);

    DisplayConfig nextConfig;
    if (DisplaySerializer::LoadFromJsonString(nextConfig, nextState)) {
        {
            std::lock_guard<std::mutex> lock(config_mutex_);
            config_ = nextConfig;
        }
        emit ConfigChanged();
        emit CanvasListChanged();
        emit ActiveCanvasChanged(config_.active_canvas_id);
        emit SourceListChanged();
        emit SelectedSourceChanged(selected_source_id_);
    }
    is_undoing_redoing_ = false;
    emit UndoRedoStateChanged();
}

} // namespace AeriaDisplay
