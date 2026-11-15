cmake_minimum_required(VERSION 3.28...3.30)

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/common/bootstrap.cmake" NO_POLICY_SCOPE)

project(${_name} VERSION ${_version})

option(ENABLE_FRONTEND_API "Use obs-frontend-api for UI functionality" ON)
option(ENABLE_QT "Use Qt functionality" ON)

include(compilerconfig)
include(defaults)
include(helpers)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(${CMAKE_PROJECT_NAME} MODULE)

find_package(libobs REQUIRED)
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE OBS::libobs)

if(ENABLE_FRONTEND_API)
  find_package(obs-frontend-api REQUIRED)
  target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE OBS::obs-frontend-api)
endif()

if(ENABLE_QT)
  find_package(Qt6 COMPONENTS Widgets Core Gui REQUIRED)
  target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE Qt6::Core Qt6::Widgets Qt6::Gui)
  set_target_properties(
    ${CMAKE_PROJECT_NAME}
    PROPERTIES AUTOMOC ON AUTOUIC ON AUTORCC ON
  )
endif()

target_sources(${CMAKE_PROJECT_NAME} PRIVATE
  src/plugin-main.cpp
  src/plugin-main.hpp
  src/plugin-macros.h
  src/core/display-types.hpp
  src/core/display-serializer.hpp
  src/core/display-serializer.cpp
  src/core/display-model.hpp
  src/core/display-model.cpp
  src/render/homography-solver.hpp
  src/render/homography-solver.cpp
  src/render/canvas-source-obs.hpp
  src/render/canvas-source-obs.cpp
  src/render/projector-manager.hpp
  src/render/projector-manager.cpp
  src/render/video-feed-capture.hpp
  src/render/video-feed-capture.cpp
  src/frontend/style-constants.hpp
  src/frontend/canvas-list-widget.hpp
  src/frontend/canvas-list-widget.cpp
  src/frontend/sources-list-widget.hpp
  src/frontend/sources-list-widget.cpp
  src/frontend/canvas-settings-panel.hpp
  src/frontend/canvas-settings-panel.cpp
  src/frontend/sources-settings-panel.hpp
  src/frontend/sources-settings-panel.cpp
  src/frontend/interactive-viewport.hpp
  src/frontend/interactive-viewport.cpp
  src/frontend/advanced-display-window.hpp
  src/frontend/advanced-display-window.cpp
)

target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}/src
)

if(OS_WINDOWS)
  target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    UNICODE
    _UNICODE
  )
endif()

set_target_properties_plugin(${CMAKE_PROJECT_NAME} PROPERTIES OUTPUT_NAME ${_name})
