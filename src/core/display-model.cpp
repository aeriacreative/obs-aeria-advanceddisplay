#include "display-model.hpp"
#include "display-serializer.hpp"
#include <algorithm>
#include <cmath>
#include <set>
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

    bool SourceNameExists(const VirtualCanvas& canvas, const std::string& candidate) {
        for (const auto& s : canvas.sources) {
            if (s.name == candidate) return true;
        }
        return false;
    }

    std::string NextUniqueFrameName(const VirtualCanvas& canvas) {
        int idx = 1;
        while (SourceNameExists(canvas, "Frame " + std::to_string(idx))) {
            ++idx;
        }
        return "Frame " + std::to_string(idx);
    }

    // Upper zone = Frames + Output Masking (MSK). Number of leading sources
    // that belong to the upper zone; input sources start right after this.
    size_t UpperZoneCount(const VirtualCanvas& canvas) {
        size_t count = 0;
        for (const auto& s : canvas.sources) {
            if (IsOutputTransformType(s.type)) {
                ++count;
            } else {
                break;
            }
        }
        return count;
    }

    std::string NextUniqueCanvasName(const DisplayConfig& cfg) {
        auto exists = [&cfg](const std::string& name) {
            for (const auto& c : cfg.canvases) {
                if (c.name == name) return true;
            }
            return false;
        };
        if (!exists("New Canvas")) return "New Canvas";
        int idx = 2;
        while (exists("New Canvas " + std::to_string(idx))) {
            ++idx;
        }
        return "New Canvas " + std::to_string(idx);
    }

    std::string NextDuplicateFrameName(const VirtualCanvas& canvas, const std::string& origName) {
        if (origName.empty() || origName.rfind("Frame", 0) == 0 || origName.rfind("FRAME", 0) == 0) {
            return NextUniqueFrameName(canvas);
        }
        std::string base = origName;
        while (base.size() >= 5 && base.compare(base.size() - 5, 5, " Copy") == 0) {
            base.erase(base.size() - 5);
        }
        size_t sp = base.find_last_of(' ');
        if (sp != std::string::npos && sp + 1 < base.size()) {
            bool allDigits = true;
            for (size_t k = sp + 1; k < base.size(); ++k) {
                if (base[k] < '0' || base[k] > '9') { allDigits = false; break; }
            }
            if (allDigits) base.erase(sp);
        }
        int idx = 2;
        while (SourceNameExists(canvas, base + " " + std::to_string(idx))) {
            ++idx;
        }
        return base + " " + std::to_string(idx);
    }

    // Nama dasar mask ditentukan oleh bentuknya supaya penomoran selalu
    // berurutan per tipe: "Mask Rect 1", "Mask Rect 2", dst.
    std::string MaskBaseName(const CanvasSource& src) {
        switch (src.output_mask.shape) {
        case MaskShape::Circle:
            return "Mask Circle";
        case MaskShape::Rectangle:
        case MaskShape::Pen:
        default:
            return "Mask Rect";
        }
    }

    std::string NextUniqueMaskName(const VirtualCanvas& canvas, const std::string& base) {
        std::string safeBase = base.empty() ? "Mask Rect" : base;
        int idx = 1;
        while (SourceNameExists(canvas, safeBase + " " + std::to_string(idx))) {
            ++idx;
        }
        return safeBase + " " + std::to_string(idx);
    }

    // Rename semua mask lama agar penomoran selalu berurutan per bentuk, mis.
    // "Mask Rect" (v0.3.6) -> "Mask Rect 1", "Mask Rect Copy" -> "Mask Rect 2".
    void NormalizeMaskNames(VirtualCanvas& canvas) {
        std::set<std::string> used;
        for (const auto& s : canvas.sources) {
            if (!IsOutputMaskType(s.type)) used.insert(s.name);
        }

        int rectIdx = 0;
        int circleIdx = 0;
        for (auto& s : canvas.sources) {
            if (!IsOutputMaskType(s.type)) continue;
            std::string base = MaskBaseName(s);
            int& idx = (s.output_mask.shape == MaskShape::Circle) ? circleIdx : rectIdx;
            std::string candidate;
            do {
                candidate = base + " " + std::to_string(++idx);
            } while (used.count(candidate) > 0);
            s.name = candidate;
            used.insert(candidate);
        }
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
        std::lock_guard<std::recursive_mutex> lock(config_mutex_);
        config_ = DisplaySerializer::CreateDefaultConfig(width, height);
        if (!config_.canvases.empty()) {
            config_.active_canvas_id = config_.canvases[0].id;
        }
        selected_source_id_.clear();
        selected_source_ids_.clear();
    }
    undo_stack_.clear();
    redo_stack_.clear();
    PushUndoState("Init");
}

bool DisplayModel::LoadFromConfig(const DisplayConfig& config) {
    {
        std::lock_guard<std::recursive_mutex> lock(config_mutex_);
        config_ = config;
        for (auto& canvas : config_.canvases) {
            NormalizeMaskNames(canvas);
        }
        if (config_.canvases.empty()) {
            // Keep the model valid when a config/import contains no canvases.
            // Do not index canvases[0] here: CreateDefaultConfig() also returns
            // an empty canvas list, so this state is a legitimate empty model.
            config_.active_canvas_id.clear();
        } else {
            bool found = false;
            for (const auto& c : config_.canvases) {
                if (c.id == config_.active_canvas_id) { found = true; break; }
            }
            if (!found) config_.active_canvas_id = config_.canvases[0].id;
        }
        selected_source_id_.clear();
        selected_source_ids_.clear();
    }

    undo_stack_.clear();
    redo_stack_.clear();
    PushUndoState("Load");

    emit ConfigChanged();
    emit CanvasListChanged();
    emit ActiveCanvasChanged(config_.active_canvas_id);
    emit SourceListChanged();
    emit SelectedSourceChanged("");
    return true;
}

VirtualCanvas* DisplayModel::GetActiveCanvas() {
    std::lock_guard<std::recursive_mutex> lock(config_mutex_);
    return GetCanvasById(config_.active_canvas_id);
}

const VirtualCanvas* DisplayModel::GetActiveCanvas() const {
    std::lock_guard<std::recursive_mutex> lock(config_mutex_);
    for (const auto& c : config_.canvases) {
        if (c.id == config_.active_canvas_id) return &c;
    }
    return nullptr;
}

VirtualCanvas* DisplayModel::GetCanvasById(const std::string& id) {
    std::lock_guard<std::recursive_mutex> lock(config_mutex_);
    for (auto& c : config_.canvases) {
        if (c.id == id) return &c;
    }
    return nullptr;
}

DisplayConfig DisplayModel::GetConfigCopy() const {
    std::lock_guard<std::recursive_mutex> lock(config_mutex_);
    return config_;
}

bool DisplayModel::GetCanvasSnapshot(const std::string& id, VirtualCanvas& outCanvas) const {
    std::lock_guard<std::recursive_mutex> lock(config_mutex_);
    for (const auto& c : config_.canvases) {
        if (c.id == id) {
            outCanvas = c;
            return true;
        }
    }
    return false;
}

void DisplayModel::SetActiveCanvas(const std::string& id) {
    {
        std::lock_guard<std::recursive_mutex> lock(config_mutex_);
        if (config_.active_canvas_id == id || !GetCanvasById(id)) return;
        config_.active_canvas_id = id;
        selected_source_id_.clear();
        selected_source_ids_.clear();
    }
    emit ActiveCanvasChanged(id);
    emit SourceListChanged();
    emit SelectedSourceChanged("");
}

std::string DisplayModel::AddCanvas(const std::string& name, uint32_t width, uint32_t height) {
    PushUndoState("Add Canvas");
    VirtualCanvas vc;
    {
        std::lock_guard<std::recursive_mutex> lock(config_mutex_);
        vc.id = NextUniqueCanvasId(config_);
        vc.name = name.empty() ? NextUniqueCanvasName(config_) : name;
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
        std::lock_guard<std::recursive_mutex> lock(config_mutex_);
        auto it = std::find_if(config_.canvases.begin(), config_.canvases.end(),
                               [&id](const VirtualCanvas& c) { return c.id == id; });
        if (it != config_.canvases.end()) {
            config_.canvases.erase(it);
            if (config_.active_canvas_id == id) {
                config_.active_canvas_id = config_.canvases.empty() ? "" : config_.canvases[0].id;
            }
            selected_source_id_.clear();
            selected_source_ids_.clear();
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
            std::lock_guard<std::recursive_mutex> lock(config_mutex_);
            canvas = GetCanvasById(id);
            if (canvas) {
                canvas->name = newName;
                renamed = true;
            }
        }
    }
    if (renamed) {
        // Virtual Canvas source yang mereferensikan canvas ini ikut memakai nama baru.
        std::vector<std::string> dependentSourceIds;
        {
            std::lock_guard<std::recursive_mutex> lock(config_mutex_);
            for (auto& c : config_.canvases) {
                for (auto& s : c.sources) {
                    if (s.type == SourceType::Canvas && s.target_name == id) {
                        s.name = newName;
                        dependentSourceIds.push_back(s.id);
                    }
                }
            }
        }
        emit CanvasListChanged();
        emit ConfigChanged();
        emit SourceListChanged();
        for (const auto& sid : dependentSourceIds) {
            emit SourceTransformChanged(sid);
        }
        return true;
    }
    return false;
}

std::string DisplayModel::DuplicateCanvas(const std::string& id) {
    VirtualCanvas dup;
    bool found = false;
    {
        std::lock_guard<std::recursive_mutex> lock(config_mutex_);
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
        std::lock_guard<std::recursive_mutex> lock(config_mutex_);
        config_.canvases.push_back(dup);
    }
    SetActiveCanvas(dup.id);
    emit CanvasListChanged();
    return dup.id;
}

void DisplayModel::CopyCanvas(const std::string& id) {
    std::lock_guard<std::recursive_mutex> lock(config_mutex_);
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
        std::lock_guard<std::recursive_mutex> lock(config_mutex_);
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
                std::lock_guard<std::recursive_mutex> lock(config_mutex_);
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

bool DisplayModel::MoveCanvasToIndex(const std::string& id, int targetIndex) {
    int from = -1;
    for (size_t i = 0; i < config_.canvases.size(); ++i) {
        if (config_.canvases[i].id == id) { from = static_cast<int>(i); break; }
    }
    if (from < 0) return false;

    const int count = static_cast<int>(config_.canvases.size());
    // targetIndex is an insertion index in the original list (count = append).
    int to = std::clamp(targetIndex, 0, count);
    if (to == from || to == from + 1) return false;

    PushUndoState("Reorder Canvas");
    {
        std::lock_guard<std::recursive_mutex> lock(config_mutex_);
        VirtualCanvas tmp = std::move(config_.canvases[from]);
        config_.canvases.erase(config_.canvases.begin() + from);
        if (to > from) --to;
        to = std::clamp(to, 0, static_cast<int>(config_.canvases.size()));
        config_.canvases.insert(config_.canvases.begin() + to, std::move(tmp));
    }
    emit CanvasListChanged();
    return true;
}

void DisplayModel::SetCanvasSize(const std::string& id, uint32_t w, uint32_t h) {
    bool changed = false;
    {
        auto* canvas = GetCanvasById(id);
        if (canvas && (canvas->width != w || canvas->height != h)) {
            PushUndoState("Resize Canvas");
            std::lock_guard<std::recursive_mutex> lock(config_mutex_);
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
            std::lock_guard<std::recursive_mutex> lock(config_mutex_);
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

void DisplayModel::SetCanvasWindowProjector(const std::string& id, bool open) {
    bool changed = false;
    {
        std::lock_guard<std::recursive_mutex> lock(config_mutex_);
        auto* canvas = GetCanvasById(id);
        if (canvas && canvas->window_projector_open != open) {
            canvas->window_projector_open = open;
            changed = true;
        }
    }
    if (changed) {
        emit ConfigChanged();
    }
}

CanvasSource* DisplayModel::GetSelectedSource() {
    std::lock_guard<std::recursive_mutex> lock(config_mutex_);
    auto* canvas = GetActiveCanvas();
    if (!canvas) return nullptr;
    return GetSourceById(canvas->id, selected_source_id_);
}

const CanvasSource* DisplayModel::GetSelectedSource() const {
    std::lock_guard<std::recursive_mutex> lock(config_mutex_);
    const auto* canvas = GetActiveCanvas();
    if (!canvas) return nullptr;
    for (const auto& s : canvas->sources) {
        if (s.id == selected_source_id_) return &s;
    }
    return nullptr;
}

CanvasSource* DisplayModel::GetSourceById(const std::string& canvasId, const std::string& sourceId) {
    std::lock_guard<std::recursive_mutex> lock(config_mutex_);
    auto* canvas = GetCanvasById(canvasId);
    if (!canvas) return nullptr;
    for (auto& s : canvas->sources) {
        if (s.id == sourceId) return &s;
    }
    return nullptr;
}

void DisplayModel::SelectSource(const std::string& sourceId) {
    if (sourceId.empty()) {
        ClearSelection();
        return;
    }
    if (selected_source_id_ == sourceId &&
        selected_source_ids_.size() == 1 &&
        selected_source_ids_[0] == sourceId) {
        return;
    }
    selected_source_id_ = sourceId;
    selected_source_ids_ = {sourceId};
    emit SelectedSourceChanged(selected_source_id_);
}

void DisplayModel::SetSelectedSources(const std::vector<std::string>& sourceIds, const std::string& primaryId) {
    std::vector<std::string> cleanIds;
    auto* canvas = GetActiveCanvas();
    for (const auto& sid : sourceIds) {
        if (sid.empty()) continue;
        if (canvas && !GetSourceById(canvas->id, sid)) continue;
        if (std::find(cleanIds.begin(), cleanIds.end(), sid) == cleanIds.end()) {
            cleanIds.push_back(sid);
        }
    }

    if (cleanIds.empty()) {
        ClearSelection();
        return;
    }

    std::string nextPrimary = cleanIds.back();
    if (!primaryId.empty() && std::find(cleanIds.begin(), cleanIds.end(), primaryId) != cleanIds.end()) {
        nextPrimary = primaryId;
    }

    if (selected_source_ids_ == cleanIds && selected_source_id_ == nextPrimary) {
        return;
    }

    selected_source_ids_ = std::move(cleanIds);
    selected_source_id_ = nextPrimary;
    emit SelectedSourceChanged(selected_source_id_);
}

void DisplayModel::ClearSelection() {
    if (selected_source_id_.empty() && selected_source_ids_.empty()) {
        return;
    }
    selected_source_id_.clear();
    selected_source_ids_.clear();
    emit SelectedSourceChanged("");
}

bool DisplayModel::IsSourceSelected(const std::string& sourceId) const {
    if (sourceId.empty()) return false;
    return std::find(selected_source_ids_.begin(), selected_source_ids_.end(), sourceId) != selected_source_ids_.end();
}

std::string DisplayModel::AddSource(const std::string& canvasId, SourceType type, const std::string& name, const std::string& targetName) {
    if (!GetCanvasById(canvasId)) return "";

    // TestCard adalah generator pola uji; hanya boleh satu per Virtual Canvas.
    if (type == SourceType::TestCard) {
        auto* existing = GetCanvasById(canvasId);
        if (existing) {
            for (const auto& s : existing->sources) {
                if (IsTestCardType(s.type)) return "";
            }
        }
    }

    PushUndoState("Add Source");
    std::string newId;
    {
        std::lock_guard<std::recursive_mutex> lock(config_mutex_);
        auto* canvas = GetCanvasById(canvasId);
        if (!canvas) return "";

        CanvasSource cs;
        cs.id = NextUniqueSourceId(*canvas);
        cs.type = type;
        cs.target_name = targetName;

        if (type == SourceType::OutputMask) {
            // Nama mask selalu berurutan per bentuk: "Mask Rect 1", "Mask Circle 2", ...
            cs.output_mask.shape = (name == "Mask Circle") ? MaskShape::Circle : MaskShape::Rectangle;
            cs.name = NextUniqueMaskName(*canvas, MaskBaseName(cs));
        } else if (!name.empty()) {
            cs.name = name;
        } else {
            switch (type) {
            case SourceType::Frame:
                cs.name = NextUniqueFrameName(*canvas);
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
            case SourceType::OutputMask:
                cs.name = "Output Mask";
                break;
            case SourceType::TestCard:
                cs.name = "TestCard";
                break;
            }
        }

        cs.input.x = 0.0f;
        cs.input.y = 0.0f;
        cs.input.width = static_cast<float>(canvas->width);
        cs.input.height = static_cast<float>(canvas->height);
        // Virtual Canvas source: default seukuran (tidak di-stretch) canvas sumber,
        // diletakkan di tengah canvas pemilik.
        if (type == SourceType::Canvas && !targetName.empty()) {
            VirtualCanvas target;
            if (GetCanvasSnapshot(targetName, target) && target.width > 0 && target.height > 0) {
                cs.input.width = static_cast<float>(target.width);
                cs.input.height = static_cast<float>(target.height);
                cs.input.x = (static_cast<float>(canvas->width) - cs.input.width) * 0.5f;
                cs.input.y = (static_cast<float>(canvas->height) - cs.input.height) * 0.5f;
            }
        }
        float cw = static_cast<float>(canvas->width);
        float ch = static_cast<float>(canvas->height);
        if (type == SourceType::OutputMask) {
            // Default mask sedikit di dalam canvas agar efeknya langsung terlihat
            // saat source baru ditambahkan (bukan menutupi seluruh canvas).
            float margin = 0.1f;
            cs.output.ResetCorners(cw * (1.0f - 2.0f * margin),
                                   ch * (1.0f - 2.0f * margin),
                                   cw * margin, ch * margin);
            cs.output_mask.EnsureValid();
        } else {
            cs.output.ResetCorners(cw, ch);
        }

        // Organization rule:
        // Frames + Output Masking (MSK) go to the upper zone (beginning of
        // sources vector); input sources go to the lower zone (end of vector).
        if (IsOutputTransformType(type)) {
            canvas->sources.insert(canvas->sources.begin() + UpperZoneCount(*canvas), cs);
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
        std::lock_guard<std::recursive_mutex> lock(config_mutex_);
        auto* canvas = GetCanvasById(canvasId);
        if (!canvas) return false;

        auto it = std::find_if(canvas->sources.begin(), canvas->sources.end(),
                               [&sourceId](const CanvasSource& s) { return s.id == sourceId; });
        if (it != canvas->sources.end()) {
            canvas->sources.erase(it);
            auto selIt = std::find(selected_source_ids_.begin(), selected_source_ids_.end(), sourceId);
            if (selIt != selected_source_ids_.end()) {
                selected_source_ids_.erase(selIt);
                selectionChanged = true;
            }
            if (selected_source_id_ == sourceId) {
                selected_source_id_ = selected_source_ids_.empty() ? "" : selected_source_ids_.back();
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

bool DisplayModel::RemoveSelectedSources(const std::string& canvasId) {
    if (!GetCanvasById(canvasId) || selected_source_ids_.empty()) return false;

    PushUndoState("Remove Sources");
    bool removedAny = false;
    {
        std::lock_guard<std::recursive_mutex> lock(config_mutex_);
        auto* canvas = GetCanvasById(canvasId);
        if (!canvas) return false;

        for (auto it = canvas->sources.begin(); it != canvas->sources.end(); ) {
            if (!it->locked && IsSourceSelected(it->id)) {
                it = canvas->sources.erase(it);
                removedAny = true;
            } else {
                ++it;
            }
        }
        if (removedAny) {
            std::vector<std::string> remaining;
            for (const auto& sid : selected_source_ids_) {
                if (GetSourceById(canvasId, sid)) {
                    remaining.push_back(sid);
                }
            }
            selected_source_ids_ = std::move(remaining);
            if (!selected_source_id_.empty() && !GetSourceById(canvasId, selected_source_id_)) {
                selected_source_id_ = selected_source_ids_.empty() ? "" : selected_source_ids_.back();
            }
        }
    }
    if (removedAny) {
        emit SelectedSourceChanged(selected_source_id_);
        emit SourceListChanged();
    }
    return removedAny;
}

bool DisplayModel::MoveSource(const std::string& canvasId, const std::string& sourceId, int delta) {
    auto* canvas = GetCanvasById(canvasId);
    if (!canvas) return false;

    bool moved = false;
    for (size_t i = 0; i < canvas->sources.size(); ++i) {
        if (canvas->sources[i].id == sourceId) {
            int targetIdx = static_cast<int>(i) + delta;
            if (targetIdx >= 0 && targetIdx < static_cast<int>(canvas->sources.size())) {
                bool currIsUpper = IsOutputTransformType(canvas->sources[i].type);
                bool targetIsUpper = IsOutputTransformType(canvas->sources[targetIdx].type);
                if (currIsUpper != targetIsUpper) {
                    return false;
                }

                PushUndoState("Move Source");
                std::lock_guard<std::recursive_mutex> lock(config_mutex_);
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

bool DisplayModel::MoveSourceToIndex(const std::string& canvasId, const std::string& sourceId, int targetIndex) {
    auto* canvas = GetCanvasById(canvasId);
    if (!canvas) return false;

    int from = -1;
    for (size_t i = 0; i < canvas->sources.size(); ++i) {
        if (canvas->sources[i].id == sourceId) { from = static_cast<int>(i); break; }
    }
    if (from < 0) return false;

    // Keep Frames + masks in the upper zone and input sources in the lower zone.
    size_t upperCount = UpperZoneCount(*canvas);
    bool isUpper = IsOutputTransformType(canvas->sources[from].type);
    int zoneStart = isUpper ? 0 : static_cast<int>(upperCount);
    int zoneEnd = isUpper ? static_cast<int>(upperCount) : static_cast<int>(canvas->sources.size());
    // targetIndex is an insertion index within the zone (zoneEnd = append).
    int to = std::clamp(targetIndex, zoneStart, zoneEnd);
    if (to == from || to == from + 1) return false;

    PushUndoState("Reorder Source");
    {
        std::lock_guard<std::recursive_mutex> lock(config_mutex_);
        canvas = GetCanvasById(canvasId);
        if (!canvas) return false;
        if (from >= static_cast<int>(canvas->sources.size())) return false;
        to = std::clamp(to, 0, static_cast<int>(canvas->sources.size()));

        CanvasSource tmp = std::move(canvas->sources[from]);
        canvas->sources.erase(canvas->sources.begin() + from);
        if (to > from) --to;
        if (to < 0) to = 0;
        if (to > static_cast<int>(canvas->sources.size())) to = static_cast<int>(canvas->sources.size());
        canvas->sources.insert(canvas->sources.begin() + to, std::move(tmp));
    }
    emit SourceListChanged();
    return true;
}

void DisplayModel::UpdateSourceInput(const std::string& canvasId, const std::string& sourceId, const InputTransform& input) {
    bool updated = false;
    {
        std::lock_guard<std::recursive_mutex> lock(config_mutex_);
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

void DisplayModel::UpdateSourceCanvasFeed(const std::string& canvasId, const std::string& sourceId, CanvasFeed feed) {
    bool updated = false;
    {
        std::lock_guard<std::recursive_mutex> lock(config_mutex_);
        auto* src = GetSourceById(canvasId, sourceId);
        if (src && src->type == SourceType::Canvas) {
            src->canvas_feed = feed;
            updated = true;
        }
    }
    if (updated) {
        emit SourceTransformChanged(sourceId);
    }
}

void DisplayModel::UpdateTestCardSettings(const std::string& canvasId, const std::string& sourceId, const TestCardSettings& tc) {
    bool updated = false;
    {
        std::lock_guard<std::recursive_mutex> lock(config_mutex_);
        auto* src = GetSourceById(canvasId, sourceId);
        if (src && IsTestCardType(src->type)) {
            src->testcard = tc;
            updated = true;
        }
    }
    if (updated) {
        emit SourceTransformChanged(sourceId);
    }
}

void DisplayModel::UpdateOutputMaskSettings(const std::string& canvasId, const std::string& sourceId,
                                            const OutputMaskSettings& mask) {
    bool updated = false;
    {
        std::lock_guard<std::recursive_mutex> lock(config_mutex_);
        auto* src = GetSourceById(canvasId, sourceId);
        if (src && IsOutputMaskType(src->type)) {
            src->output_mask = mask;
            src->output_mask.EnsureValid();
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
            std::lock_guard<std::recursive_mutex> lock(config_mutex_);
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
        std::lock_guard<std::recursive_mutex> lock(config_mutex_);
        auto* canvas = GetCanvasById(canvasId);
        auto* orig = GetSourceById(canvasId, sourceId);
        if (!canvas || !orig) return "";

        CanvasSource dup = *orig;
        dup.id = NextUniqueSourceId(*canvas);
        if (IsFrameType(dup.type)) {
            dup.name = NextDuplicateFrameName(*canvas, orig->name);
        } else if (IsOutputMaskType(dup.type)) {
            dup.name = NextUniqueMaskName(*canvas, MaskBaseName(dup));
        } else {
            dup.name = orig->name + " Copy";
        }
        newId = dup.id;

        if (IsOutputTransformType(dup.type)) {
            canvas->sources.insert(canvas->sources.begin() + UpperZoneCount(*canvas), dup);
        } else {
            canvas->sources.push_back(dup);
        }
    }
    SelectSource(newId);
    emit SourceListChanged();
    return newId;
}

void DisplayModel::CopySource(const std::string& canvasId, const std::string& sourceId) {
    std::lock_guard<std::recursive_mutex> lock(config_mutex_);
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
        std::lock_guard<std::recursive_mutex> lock(config_mutex_);
        auto* canvas = GetCanvasById(canvasId);
        if (!canvas) return "";

        CanvasSource pasted = *copied_source_;
        pasted.id = NextUniqueSourceId(*canvas);
        if (IsFrameType(pasted.type)) {
            pasted.name = NextDuplicateFrameName(*canvas, copied_source_->name);
        } else if (IsOutputMaskType(pasted.type)) {
            pasted.name = NextUniqueMaskName(*canvas, MaskBaseName(pasted));
        } else {
            pasted.name = copied_source_->name + " Copy";
        }
        newId = pasted.id;

        if (IsOutputTransformType(pasted.type)) {
            canvas->sources.insert(canvas->sources.begin() + UpperZoneCount(*canvas), pasted);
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
            std::lock_guard<std::recursive_mutex> lock(config_mutex_);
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
            std::lock_guard<std::recursive_mutex> lock(config_mutex_);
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
        std::lock_guard<std::recursive_mutex> lock(config_mutex_);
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
        if (IsOutputMaskType(src->type)) {
            float cw = static_cast<float>(canvas->width);
            float ch = static_cast<float>(canvas->height);
            float margin = 0.1f;
            src->output.ResetCorners(cw * (1.0f - 2.0f * margin),
                                     ch * (1.0f - 2.0f * margin),
                                     cw * margin, ch * margin);
        } else {
            src->output.ResetCorners(static_cast<float>(canvas->width), static_cast<float>(canvas->height));
        }
    }
    emit SourceTransformChanged(sourceId);
}

void DisplayModel::FitSourceToCanvas(const std::string& canvasId, const std::string& sourceId, bool stretch) {
    auto* src = GetSourceById(canvasId, sourceId);
    auto* canvas = GetCanvasById(canvasId);
    if (!src || !canvas || src->locked) return;

    PushUndoState(stretch ? "Stretch to Screen" : "Fit to Screen");
    {
        std::lock_guard<std::recursive_mutex> lock(config_mutex_);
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
        std::lock_guard<std::recursive_mutex> lock(config_mutex_);
        canvas = GetCanvasById(canvasId);
        src = GetSourceById(canvasId, sourceId);
        if (!src || !canvas) return;

        src->input.x = (static_cast<float>(canvas->width) - src->input.width) * 0.5f;
        src->input.y = (static_cast<float>(canvas->height) - src->input.height) * 0.5f;
    }
    emit SourceTransformChanged(sourceId);
}

bool DisplayModel::MatchFrameOutputToInput(const std::string& canvasId, const std::string& sourceId) {
    auto* src = GetSourceById(canvasId, sourceId);
    auto* canvas = GetCanvasById(canvasId);
    if (!src || !canvas || !IsFrameType(src->type) || src->locked) return false;

    PushUndoState("Match Input");
    {
        std::lock_guard<std::recursive_mutex> lock(config_mutex_);
        src = GetSourceById(canvasId, sourceId);
        if (!src || !IsFrameType(src->type) || src->locked) return false;
        src->output.ResetCorners(src->input.width, src->input.height, src->input.x, src->input.y);
    }
    emit SourceTransformChanged(sourceId);
    return true;
}

void DisplayModel::UpdateSourceOutput(const std::string& canvasId, const std::string& sourceId, const OutputTransform& output) {
    bool updated = false;
    {
        std::lock_guard<std::recursive_mutex> lock(config_mutex_);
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

void DisplayModel::UpdateSourceInputsBatch(const std::string& canvasId,
                                           const std::vector<std::pair<std::string, InputTransform>>& updates) {
    if (updates.empty()) return;
    bool updated = false;
    {
        std::lock_guard<std::recursive_mutex> lock(config_mutex_);
        for (const auto& kv : updates) {
            auto* src = GetSourceById(canvasId, kv.first);
            if (src) {
                src->input = kv.second;
                updated = true;
            }
        }
    }
    if (updated) {
        emit SourceTransformChanged("");
    }
}

void DisplayModel::UpdateSourceOutputsBatch(const std::string& canvasId,
                                            const std::vector<std::pair<std::string, OutputTransform>>& updates) {
    if (updates.empty()) return;
    bool updated = false;
    {
        std::lock_guard<std::recursive_mutex> lock(config_mutex_);
        for (const auto& kv : updates) {
            auto* src = GetSourceById(canvasId, kv.first);
            if (src) {
                src->output = kv.second;
                updated = true;
            }
        }
    }
    if (updated) {
        emit SourceTransformChanged("");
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

    // The top of the undo stack is the snapshot taken just BEFORE the most
    // recent change. Move the CURRENT state to redo and restore that snapshot.
    // (The old implementation moved the snapshot itself to redo and then
    // restored one entry further back, which skipped a history step.)
    redo_stack_.push_back(DisplaySerializer::SaveToJsonString(config_));
    const std::string prevState = undo_stack_.back();
    undo_stack_.pop_back();

    DisplayConfig prevConfig;
    const bool loaded = DisplaySerializer::LoadFromJsonString(prevConfig, prevState);
    if (!loaded) {
        // Defensive: our own snapshots are always valid, but keep the stacks
        // consistent if parsing ever fails.
        undo_stack_.push_back(redo_stack_.back());
        redo_stack_.pop_back();
        is_undoing_redoing_ = false;
        emit UndoRedoStateChanged();
        return;
    }

    std::string oldActive;
    std::string newActive;
    {
        std::lock_guard<std::recursive_mutex> lock(config_mutex_);
        oldActive = config_.active_canvas_id;
        config_ = prevConfig;
        std::vector<std::string> validSel;
        for (const auto& sid : selected_source_ids_) {
            if (GetSourceById(config_.active_canvas_id, sid)) {
                validSel.push_back(sid);
            }
        }
        selected_source_ids_ = std::move(validSel);
        if (!selected_source_id_.empty() &&
            !GetSourceById(config_.active_canvas_id, selected_source_id_)) {
            selected_source_id_ = selected_source_ids_.empty() ? "" : selected_source_ids_.back();
        }
        newActive = config_.active_canvas_id;
    }

    ++history_generation_;
    emit ConfigChanged();
    emit CanvasListChanged();
    if (oldActive != newActive) {
        emit ActiveCanvasChanged(newActive);
    }
    emit SourceListChanged();
    // Refresh viewport + settings panel even when the selection did not change.
    emit SourceTransformChanged("");
    emit SelectedSourceChanged(selected_source_id_);

    is_undoing_redoing_ = false;
    emit UndoRedoStateChanged();
}

void DisplayModel::Redo() {
    if (!CanRedo()) return;

    is_undoing_redoing_ = true;

    const std::string nextState = redo_stack_.back();
    redo_stack_.pop_back();
    // The redo snapshot becomes the current state; record the state we leave.
    undo_stack_.push_back(DisplaySerializer::SaveToJsonString(config_));

    DisplayConfig nextConfig;
    const bool loaded = DisplaySerializer::LoadFromJsonString(nextConfig, nextState);
    if (!loaded) {
        undo_stack_.pop_back();
        redo_stack_.push_back(nextState);
        is_undoing_redoing_ = false;
        emit UndoRedoStateChanged();
        return;
    }

    std::string oldActive;
    std::string newActive;
    {
        std::lock_guard<std::recursive_mutex> lock(config_mutex_);
        oldActive = config_.active_canvas_id;
        config_ = nextConfig;
        std::vector<std::string> validSel;
        for (const auto& sid : selected_source_ids_) {
            if (GetSourceById(config_.active_canvas_id, sid)) {
                validSel.push_back(sid);
            }
        }
        selected_source_ids_ = std::move(validSel);
        if (!selected_source_id_.empty() &&
            !GetSourceById(config_.active_canvas_id, selected_source_id_)) {
            selected_source_id_ = selected_source_ids_.empty() ? "" : selected_source_ids_.back();
        }
        newActive = config_.active_canvas_id;
    }

    ++history_generation_;
    emit ConfigChanged();
    emit CanvasListChanged();
    if (oldActive != newActive) {
        emit ActiveCanvasChanged(newActive);
    }
    emit SourceListChanged();
    emit SourceTransformChanged("");
    emit SelectedSourceChanged(selected_source_id_);

    is_undoing_redoing_ = false;
    emit UndoRedoStateChanged();
}

} // namespace AeriaDisplay
