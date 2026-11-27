#include "display-model.hpp"
#include "display-serializer.hpp"
#include <algorithm>
#include <cmath>
#include <obs.h>
#include <obs-frontend-api.h>

namespace AeriaDisplay {

namespace {
    std::string NextUniqueCanvasId(const DisplayConfig& cfg) {
        static int s_canvasCounter = 0;
        std::string cid;
        bool exists = false;
        do {
            cid = "canvas_" + std::to_string(++s_canvasCounter);
            exists = false;
            for (const auto& c : cfg.canvases) {
                if (c.id == cid) { exists = true; break; }
            }
        } while (exists);
        return cid;
    }

    std::string NextUniqueSourceId(const VirtualCanvas& canvas) {
        static int s_sourceCounter = 1;
        std::string sid;
        bool exists = false;
        do {
            sid = "src_" + std::to_string(++s_sourceCounter);
            exists = false;
            for (const auto& s : canvas.sources) {
                if (s.id == sid) { exists = true; break; }
            }
        } while (exists);
        return sid;
    }

    void QueryNativeSourceDimensions(const CanvasSource& cs, const VirtualCanvas& canvas, float& outW, float& outH) {
        outW = static_cast<float>(canvas.width);
        outH = static_cast<float>(canvas.height);
        obs_source_t* s = nullptr;
        if (cs.type == SourceType::ProgramOut) {
            s = obs_get_output_source(0);
            if (!s) s = obs_frontend_get_current_scene();
        } else if ((cs.type == SourceType::Scene || cs.type == SourceType::ObsSource) && !cs.target_name.empty()) {
            s = obs_get_source_by_name(cs.target_name.c_str());
        }
        if (s) {
            uint32_t w = obs_source_get_width(s);
            uint32_t h = obs_source_get_height(s);
            if (w > 0 && h > 0) {
                outW = static_cast<float>(w);
                outH = static_cast<float>(h);
            }
            obs_source_release(s);
        }
    }
}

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
    VirtualCanvas vc;
    {
        std::lock_guard<std::mutex> lock(config_mutex_);
        vc.id = NextUniqueCanvasId(config_);
        vc.name = name.empty() ? ("Canvas " + std::to_string(config_.canvases.size() + 1)) : name;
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

bool DisplayModel::RenameCanvas(const std::string& id, const std::string& newName) {
    if (newName.empty()) return false;
    bool renamed = false;
    {
        auto* canvas = GetCanvasById(id);
        if (canvas && canvas->name != newName) {
            PushUndoState("Rename Canvas");
            std::lock_guard<std::mutex> lock(config_mutex_);
            canvas = GetCanvasById(id);
            if (canvas) {
                canvas->name = newName;
                renamed = true;
            }
        }
    }
    if (renamed) {
        emit CanvasListChanged();
        emit ConfigChanged();
        return true;
    }
    return false;
}

std::string DisplayModel::DuplicateCanvas(const std::string& id) {
    VirtualCanvas dup;
    bool found = false;
    {
        std::lock_guard<std::mutex> lock(config_mutex_);
        auto* orig = GetCanvasById(id);
        if (orig) {
            dup = *orig;
            dup.id = NextUniqueCanvasId(config_);
            dup.name = orig->name + " Copy";
            dup.projector_monitor = -1;
            dup.window_projector_open = false;
            found = true;
        }
    }
    if (!found) return "";
    PushUndoState("Duplicate Canvas");
    {
        std::lock_guard<std::mutex> lock(config_mutex_);
        config_.canvases.push_back(dup);
    }
    SetActiveCanvas(dup.id);
    emit CanvasListChanged();
    return dup.id;
}

void DisplayModel::CopyCanvas(const std::string& id) {
    std::lock_guard<std::mutex> lock(config_mutex_);
    auto* orig = GetCanvasById(id);
    if (orig) {
        copied_canvas_ = *orig;
    }
}

std::string DisplayModel::PasteCanvas() {
    if (!copied_canvas_.has_value()) return "";
    PushUndoState("Paste Canvas");
    VirtualCanvas pasted = *copied_canvas_;
    {
        std::lock_guard<std::mutex> lock(config_mutex_);
        pasted.id = NextUniqueCanvasId(config_);
        pasted.name = copied_canvas_->name + " Copy";
        pasted.projector_monitor = -1;
        pasted.window_projector_open = false;
        config_.canvases.push_back(pasted);
    }
    SetActiveCanvas(pasted.id);
    emit CanvasListChanged();
    return pasted.id;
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
    std::string newId;
    {
        std::lock_guard<std::mutex> lock(config_mutex_);
        auto* canvas = GetCanvasById(canvasId);
        if (!canvas) return "";

        CanvasSource cs;
        cs.id = NextUniqueSourceId(*canvas);
        cs.type = type;
        cs.target_name = targetName;

        if (!name.empty()) {
            cs.name = name;
        } else {
            switch (type) {
            case SourceType::Frame:
                cs.name = "Frame " + std::to_string(canvas->GetFrames().size() + 1);
                break;
            case SourceType::ProgramOut:
                cs.name = "Program Out";
                break;
            case SourceType::Scene:
                cs.name = targetName.empty() ? "Scene" : targetName;
                break;
            case SourceType::Canvas:
                cs.name = targetName.empty() ? "Canvas" : targetName;
                break;
            case SourceType::ObsSource:
                cs.name = targetName.empty() ? "Source" : targetName;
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

bool DisplayModel::RenameSource(const std::string& canvasId, const std::string& sourceId, const std::string& newName) {
    if (newName.empty()) return false;
    bool renamed = false;
    {
        auto* src = GetSourceById(canvasId, sourceId);
        if (src && src->name != newName) {
            PushUndoState("Rename Source");
            std::lock_guard<std::mutex> lock(config_mutex_);
            src = GetSourceById(canvasId, sourceId);
            if (src) {
                src->name = newName;
                renamed = true;
            }
        }
    }
    if (renamed) {
        emit SourceListChanged();
        emit SelectedSourceChanged(sourceId);
        return true;
    }
    return false;
}

std::string DisplayModel::DuplicateSource(const std::string& canvasId, const std::string& sourceId) {
    if (!GetSourceById(canvasId, sourceId)) return "";
    PushUndoState("Duplicate Source");
    std::string newId;
    {
        std::lock_guard<std::mutex> lock(config_mutex_);
        auto* canvas = GetCanvasById(canvasId);
        auto* orig = GetSourceById(canvasId, sourceId);
        if (!canvas || !orig) return "";

        CanvasSource dup = *orig;
        dup.id = NextUniqueSourceId(*canvas);
        dup.name = orig->name + " Copy";
        newId = dup.id;

        if (IsFrameType(dup.type)) {
            size_t frameCount = canvas->GetFrames().size();
            canvas->sources.insert(canvas->sources.begin() + frameCount, dup);
        } else {
            canvas->sources.push_back(dup);
        }
    }
    SelectSource(newId);
    emit SourceListChanged();
    return newId;
}

void DisplayModel::CopySource(const std::string& canvasId, const std::string& sourceId) {
    std::lock_guard<std::mutex> lock(config_mutex_);
    auto* orig = GetSourceById(canvasId, sourceId);
    if (orig) {
        copied_source_ = *orig;
    }
}

std::string DisplayModel::PasteSource(const std::string& canvasId) {
    if (!copied_source_.has_value() || !GetCanvasById(canvasId)) return "";
    PushUndoState("Paste Source");
    std::string newId;
    {
        std::lock_guard<std::mutex> lock(config_mutex_);
        auto* canvas = GetCanvasById(canvasId);
        if (!canvas) return "";

        CanvasSource pasted = *copied_source_;
        pasted.id = NextUniqueSourceId(*canvas);
        pasted.name = copied_source_->name + " Copy";
        newId = pasted.id;

        if (IsFrameType(pasted.type)) {
            size_t frameCount = canvas->GetFrames().size();
            canvas->sources.insert(canvas->sources.begin() + frameCount, pasted);
        } else {
            canvas->sources.push_back(pasted);
        }
    }
    SelectSource(newId);
    emit SourceListChanged();
    return newId;
}

void DisplayModel::SetSourceVisible(const std::string& canvasId, const std::string& sourceId, bool visible) {
    bool changed = false;
    {
        auto* src = GetSourceById(canvasId, sourceId);
        if (src && src->visible != visible) {
            PushUndoState(visible ? "Show Source" : "Hide Source");
            std::lock_guard<std::mutex> lock(config_mutex_);
            src = GetSourceById(canvasId, sourceId);
            if (src) {
                src->visible = visible;
                changed = true;
            }
        }
    }
    if (changed) {
        emit SourceListChanged();
        emit SourceTransformChanged(sourceId);
    }
}

void DisplayModel::SetSourceLocked(const std::string& canvasId, const std::string& sourceId, bool locked) {
    bool changed = false;
    {
        auto* src = GetSourceById(canvasId, sourceId);
        if (src && src->locked != locked) {
            PushUndoState(locked ? "Lock Source" : "Unlock Source");
            std::lock_guard<std::mutex> lock(config_mutex_);
            src = GetSourceById(canvasId, sourceId);
            if (src) {
                src->locked = locked;
                changed = true;
            }
        }
    }
    if (changed) {
        emit SourceListChanged();
        emit SelectedSourceChanged(sourceId);
    }
}

void DisplayModel::ResetSourceTransform(const std::string& canvasId, const std::string& sourceId) {
    auto* src = GetSourceById(canvasId, sourceId);
    auto* canvas = GetCanvasById(canvasId);
    if (!src || !canvas || src->locked) return;

    PushUndoState("Reset Transform");
    {
        std::lock_guard<std::mutex> lock(config_mutex_);
        canvas = GetCanvasById(canvasId);
        src = GetSourceById(canvasId, sourceId);
        if (!src || !canvas) return;

        float nativeW = static_cast<float>(canvas->width);
        float nativeH = static_cast<float>(canvas->height);
        if (!IsFrameType(src->type)) {
            QueryNativeSourceDimensions(*src, *canvas, nativeW, nativeH);
        }
        src->input.x = 0.0f;
        src->input.y = 0.0f;
        src->input.width = nativeW;
        src->input.height = nativeH;
        src->input.crop_left = 0.0f;
        src->input.crop_top = 0.0f;
        src->input.crop_right = 0.0f;
        src->input.crop_bottom = 0.0f;
        src->input.rotation = 0.0f;
        src->input.flip_h = false;
        src->input.flip_v = false;
        src->input.opacity = 1.0f;
        src->output.ResetCorners(static_cast<float>(canvas->width), static_cast<float>(canvas->height));
    }
    emit SourceTransformChanged(sourceId);
}

void DisplayModel::FitSourceToCanvas(const std::string& canvasId, const std::string& sourceId, bool stretch) {
    auto* src = GetSourceById(canvasId, sourceId);
    auto* canvas = GetCanvasById(canvasId);
    if (!src || !canvas || src->locked) return;

    PushUndoState(stretch ? "Stretch to Screen" : "Fit to Screen");
    {
        std::lock_guard<std::mutex> lock(config_mutex_);
        canvas = GetCanvasById(canvasId);
        src = GetSourceById(canvasId, sourceId);
        if (!src || !canvas) return;

        float cw = static_cast<float>(canvas->width);
        float ch = static_cast<float>(canvas->height);
        if (stretch) {
            src->input.x = 0.0f;
            src->input.y = 0.0f;
            src->input.width = cw;
            src->input.height = ch;
        } else {
            float nativeW = src->input.width > 1.0f ? src->input.width : cw;
            float nativeH = src->input.height > 1.0f ? src->input.height : ch;
            if (!IsFrameType(src->type)) {
                QueryNativeSourceDimensions(*src, *canvas, nativeW, nativeH);
                nativeW = std::max(1.0f, nativeW - src->input.crop_left - src->input.crop_right);
                nativeH = std::max(1.0f, nativeH - src->input.crop_top - src->input.crop_bottom);
            }
            float s = std::min(cw / nativeW, ch / nativeH);
            src->input.width = nativeW * s;
            src->input.height = nativeH * s;
            src->input.x = (cw - src->input.width) * 0.5f;
            src->input.y = (ch - src->input.height) * 0.5f;
        }
    }
    emit SourceTransformChanged(sourceId);
}

void DisplayModel::CenterSourceInCanvas(const std::string& canvasId, const std::string& sourceId) {
    auto* src = GetSourceById(canvasId, sourceId);
    auto* canvas = GetCanvasById(canvasId);
    if (!src || !canvas || src->locked) return;

    PushUndoState("Center to Screen");
    {
        std::lock_guard<std::mutex> lock(config_mutex_);
        canvas = GetCanvasById(canvasId);
        src = GetSourceById(canvasId, sourceId);
        if (!src || !canvas) return;

        src->input.x = (static_cast<float>(canvas->width) - src->input.width) * 0.5f;
        src->input.y = (static_cast<float>(canvas->height) - src->input.height) * 0.5f;
    }
    emit SourceTransformChanged(sourceId);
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
