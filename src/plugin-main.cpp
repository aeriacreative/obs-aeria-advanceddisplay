#include "plugin-main.hpp"
#include "plugin-macros.h"
#include "frontend/advanced-display-window.hpp"
#include "core/display-model.hpp"
#include "core/display-serializer.hpp"
#include "render/canvas-source-obs.hpp"
#include "render/projector-manager.hpp"
#include "render/video-feed-capture.hpp"
#include <obs-module.h>
#include <obs-frontend-api.h>
#include <QMainWindow>

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE(PLUGIN_NAME, "en-US")
OBS_MODULE_AUTHOR(PLUGIN_AUTHOR)

namespace {
    static AeriaDisplay::AdvancedDisplayWindow* s_editor_window = nullptr;

    void SavePluginConfig() {
        char* path = obs_module_config_path("config.json");
        if (path) {
            std::string configFile = path;
            bfree(path);
            AeriaDisplay::DisplaySerializer::ExportToFile(
                AeriaDisplay::DisplayModel::Instance().GetConfig(), configFile);
        }
    }

    void LoadPluginConfig() {
        char* path = obs_module_config_path("config.json");
        if (path) {
            std::string configFile = path;
            bfree(path);
            AeriaDisplay::DisplayConfig config;
            if (AeriaDisplay::DisplaySerializer::ImportFromFile(config, configFile)) {
                AeriaDisplay::DisplayModel::Instance().LoadFromConfig(config);
            }
        }
    }

    void OnSaveCallback(obs_data_t*, bool saving, void*) {
        if (saving) {
            SavePluginConfig();
        }
    }

    void OnFrontendEvent(enum obs_frontend_event event, void*) {
        if (event == OBS_FRONTEND_EVENT_EXIT) {
            SavePluginConfig();
            AeriaDisplay::ProjectorManager::Instance().StopAllProjectors();
            AeriaDisplay::VideoFeedCapture::Instance().ReleaseResources();
            AeriaDisplay::CanvasSourceObs::Shutdown();
        }
    }
}

bool obs_module_load(void) {
    blog(LOG_INFO, "Loading %s v%s by %s", PLUGIN_NAME, PLUGIN_VERSION, PLUGIN_AUTHOR);
    blog(LOG_INFO, "%s", PLUGIN_CREDITS);

    // 1. Register Virtual Canvas custom source with OBS
    AeriaDisplay::CanvasSourceObs::RegisterSource();

    // 2. Load persistent config if available
    LoadPluginConfig();

    // 3. Register frontend callbacks
    obs_frontend_add_save_callback(OnSaveCallback, nullptr);
    obs_frontend_add_event_callback(OnFrontendEvent, nullptr);

    // 4. Create UI editor window attached to main window
    QMainWindow* mainWindow = static_cast<QMainWindow*>(obs_frontend_get_main_window());
    if (mainWindow) {
        s_editor_window = new AeriaDisplay::AdvancedDisplayWindow(mainWindow);
    }

    // 5. Register Menu Tools items
    // Tools > Advanced Display (Editor)
    obs_frontend_add_tools_menu_item("Advanced Display", [](void*) {
        if (s_editor_window) {
            s_editor_window->ShowEditor();
        }
    }, nullptr);

    // Tools > Start Advanced Display (Quick action)
    obs_frontend_add_tools_menu_item("Start Advanced Display", [](void*) {
        AeriaDisplay::ProjectorManager::Instance().StartAllConfiguredProjectors();
    }, nullptr);

    // Tools > Stop Advanced Display (Quick action)
    obs_frontend_add_tools_menu_item("Stop Advanced Display", [](void*) {
        AeriaDisplay::ProjectorManager::Instance().StopAllProjectors();
    }, nullptr);

    blog(LOG_INFO, "Plugin %s loaded successfully.", PLUGIN_NAME);
    return true;
}

void obs_module_unload(void) {
    blog(LOG_INFO, "Unloading %s", PLUGIN_NAME);
    SavePluginConfig();
    AeriaDisplay::ProjectorManager::Instance().StopAllProjectors();
    obs_frontend_remove_save_callback(OnSaveCallback, nullptr);
    obs_frontend_remove_event_callback(OnFrontendEvent, nullptr);

    AeriaDisplay::VideoFeedCapture::Instance().ReleaseResources();
    AeriaDisplay::CanvasSourceObs::Shutdown();

    if (s_editor_window) {
        delete s_editor_window;
        s_editor_window = nullptr;
    }
}

MODULE_EXPORT const char* obs_module_description(void) {
    return "Aeria Advanced Display — Advanced Output & Projection Mapping System for OBS Studio";
}

MODULE_EXPORT const char* obs_module_name(void) {
    return PLUGIN_NAME;
}
