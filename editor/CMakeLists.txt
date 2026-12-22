add_library(Engine_Editor_Lib STATIC
    include/editor/EditorContext.h
    include/editor/EditorPanel.h
    include/editor/GizmoController.h
    include/editor/EditorApp.h
    include/editor/panels/SceneHierarchyPanel.h
    include/editor/panels/PropertiesPanel.h
    include/editor/panels/AssetBrowserPanel.h
    include/editor/panels/ViewportPanel.h
    include/editor/panels/TelemetryPanel.h
    src/GizmoController.cpp
    src/EditorApp.cpp
    src/panels/SceneHierarchyPanel.cpp
    src/panels/PropertiesPanel.cpp
    src/panels/AssetBrowserPanel.cpp
    src/panels/ViewportPanel.cpp
    src/panels/TelemetryPanel.cpp
)

target_include_directories(Engine_Editor_Lib 
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
    PRIVATE
        ${CMAKE_SOURCE_DIR}
)

target_link_libraries(Engine_Editor_Lib PUBLIC
    Engine_Core
    Engine_Platform
    Engine_RHI
    Engine_World
    Engine_Assets
    Engine_Renderer
    Engine_Physics
    Engine_Animation
    Engine_Audio
)

target_set_compiler_warnings(Engine_Editor_Lib)

add_executable(EngineEditor src/Main.cpp ${CMAKE_BINARY_DIR}/ArcglassResources.rc)
target_link_libraries(EngineEditor PRIVATE Engine_Editor_Lib)
if(WIN32)
    target_link_libraries(EngineEditor PRIVATE comdlg32 shell32)
endif()
target_set_compiler_warnings(EngineEditor)

engine_compile_shader_set(EngineEditor shaders/editor/EditorUI.hlsl editor)

if(WIN32)
    set(IMGUI_DIR "${PROJECT_SOURCE_DIR}/third_party/imgui")
    file(GLOB LUA_CORE CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/third_party/lua/*.c")
    add_library(StudioLua STATIC ${LUA_CORE})
    add_executable(ArcglassStudio ${PROJECT_BINARY_DIR}/ArcglassResources.rc studio/Studio.cpp studio/Scene.cpp studio/Project.cpp
        ${IMGUI_DIR}/imgui.cpp ${IMGUI_DIR}/imgui_draw.cpp
        ${IMGUI_DIR}/imgui_tables.cpp ${IMGUI_DIR}/imgui_widgets.cpp
        ${IMGUI_DIR}/backends/imgui_impl_win32.cpp ${IMGUI_DIR}/backends/imgui_impl_dx12.cpp)
    target_include_directories(ArcglassStudio PRIVATE ${PROJECT_SOURCE_DIR} ${IMGUI_DIR})
    target_compile_definitions(ArcglassStudio PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(ArcglassStudio PRIVATE StudioLua shell32 Engine_Editor_Lib d3d12 d3dcompiler dxgi comdlg32 comctl32)
    foreach(asset studio/Orbit.lua studio/Solstice.glb studio/Flex.glb studio/Studio.hlsl studio/Meridian.glb ../third_party/fonts/Inter/Inter.ttf)
        get_filename_component(name "${asset}" NAME)
        configure_file("${asset}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/${name}" COPYONLY)
    endforeach()
endif()
