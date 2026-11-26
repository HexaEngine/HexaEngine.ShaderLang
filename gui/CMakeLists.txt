find_package(OpenGL REQUIRED)

set(GLFW_BUILD_DOCS OFF CACHE BOOL "Build GLFW documentation")
add_subdirectory("${PROJECT_SOURCE_DIR}/external/glfw" "${PROJECT_BINARY_DIR}/external/glfw" EXCLUDE_FROM_ALL)

set(IMGUI_DIR "${PROJECT_SOURCE_DIR}/external/imgui")
add_library(HXSLGuiImGui STATIC
    "${IMGUI_DIR}/imgui.cpp"
    "${IMGUI_DIR}/imgui_draw.cpp"
    "${IMGUI_DIR}/imgui_tables.cpp"
    "${IMGUI_DIR}/imgui_widgets.cpp"
    "${IMGUI_DIR}/misc/cpp/imgui_stdlib.cpp"
    "${IMGUI_DIR}/backends/imgui_impl_glfw.cpp"
    "${IMGUI_DIR}/backends/imgui_impl_opengl3.cpp"
)
target_include_directories(HXSLGuiImGui PUBLIC "${IMGUI_DIR}")
target_link_libraries(HXSLGuiImGui PUBLIC glfw OpenGL::GL)

add_executable(HXSLGui WIN32 main.cpp)
target_link_libraries(HXSLGui PRIVATE HXSLInterpreterCore HXSLGuiImGui)
target_compile_definitions(HXSLGui PRIVATE HXSL_GUI_EXAMPLE="${PROJECT_SOURCE_DIR}/compiler/example/inline_multiblock.txt")
