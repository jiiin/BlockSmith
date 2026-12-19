cmake_minimum_required(VERSION 3.20)
project(BlockSmith LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Third-party sources (cloned by build.ps1). Kept outside the project folder
# because Windows path-length limits break deep paths.
set(DEPS_DIR "" CACHE PATH "Folder holding imgui, ImGuizmo, stb, manifold, Clipper2")
if(NOT EXISTS "${DEPS_DIR}/imgui/imgui.h")
  message(FATAL_ERROR "DEPS_DIR not set or incomplete. Run build.ps1.")
endif()

# ---- Manifold (CSG engine) ----
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(MANIFOLD_TEST OFF CACHE BOOL "" FORCE)
set(MANIFOLD_STRICT OFF CACHE BOOL "" FORCE)
set(MANIFOLD_PAR OFF CACHE BOOL "" FORCE)
set(MANIFOLD_CBIND OFF CACHE BOOL "" FORCE)
set(MANIFOLD_PYBIND OFF CACHE BOOL "" FORCE)
set(MANIFOLD_JSBIND OFF CACHE BOOL "" FORCE)
set(MANIFOLD_CROSS_SECTION ON CACHE BOOL "" FORCE)
set(FETCHCONTENT_SOURCE_DIR_CLIPPER2 "${DEPS_DIR}/Clipper2" CACHE PATH "" FORCE)
add_subdirectory("${DEPS_DIR}/manifold" manifold EXCLUDE_FROM_ALL)

# ---- Dear ImGui + ImGuizmo ----
set(IMGUI "${DEPS_DIR}/imgui")
add_library(imgui STATIC
  ${IMGUI}/imgui.cpp ${IMGUI}/imgui_draw.cpp ${IMGUI}/imgui_tables.cpp
  ${IMGUI}/imgui_widgets.cpp
  ${IMGUI}/backends/imgui_impl_win32.cpp ${IMGUI}/backends/imgui_impl_opengl3.cpp
  ${DEPS_DIR}/ImGuizmo/src/ImGuizmo.cpp)
target_include_directories(imgui PUBLIC ${IMGUI} ${IMGUI}/backends ${DEPS_DIR}/ImGuizmo/src)

add_executable(BlockSmith WIN32
  src/main.cpp src/gl.cpp src/shapes.cpp src/doc.cpp src/render.cpp src/app.cpp src/library.cpp
  src/json.cpp src/selftest.cpp src/update.cpp src/app.rc)
target_include_directories(BlockSmith PRIVATE src ${DEPS_DIR}/stb)
target_link_libraries(BlockSmith PRIVATE imgui manifold opengl32 comdlg32 shell32 dwmapi dbghelp winhttp bcrypt)
target_compile_definitions(BlockSmith PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
if(MSVC)
  target_compile_options(BlockSmith PRIVATE /utf-8 /W3 /Zi)
  target_link_options(BlockSmith PRIVATE /DEBUG /OPT:REF /OPT:ICF /MAP)
  target_compile_options(imgui PRIVATE /utf-8)
endif()

# ---- Installer: one exe that carries BlockSmith.exe and installs / updates / uninstalls it ----
# The payload is the Release build of BlockSmith.exe, or BS_PAYLOAD_EXE if given (the CI build
# passes the code-signed copy here, so the app inside the installer is signed too).
set(BS_PAYLOAD_EXE "" CACHE FILEPATH "BlockSmith.exe to pack into the installer (default: this build's)")
if(BS_PAYLOAD_EXE)
  file(TO_CMAKE_PATH "${BS_PAYLOAD_EXE}" BS_APP_EXE)
else()
  set(BS_APP_EXE "${CMAKE_BINARY_DIR}/Release/BlockSmith.exe")
endif()
file(WRITE "${CMAKE_BINARY_DIR}/payload.rc"
"PAYLOAD_APP RCDATA \"${BS_APP_EXE}\"
PAYLOAD_LICENSE RCDATA \"${CMAKE_SOURCE_DIR}/LICENSE\"
PAYLOAD_NOTICES RCDATA \"${CMAKE_SOURCE_DIR}/THIRD_PARTY_NOTICES.txt\"
")
add_executable(BlockSmithSetup WIN32 src/setup/setup.cpp src/setup/setup.rc "${CMAKE_BINARY_DIR}/payload.rc")
set_source_files_properties("${CMAKE_BINARY_DIR}/payload.rc" PROPERTIES OBJECT_DEPENDS "${BS_APP_EXE}")
if(NOT BS_PAYLOAD_EXE)
  add_dependencies(BlockSmithSetup BlockSmith)
endif()
target_link_libraries(BlockSmithSetup PRIVATE comctl32 shell32 ole32 advapi32)
target_compile_definitions(BlockSmithSetup PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
set_target_properties(BlockSmithSetup PROPERTIES OUTPUT_NAME "BlockSmith-Setup")
if(MSVC)
  target_compile_options(BlockSmithSetup PRIVATE /utf-8 /W3)
  target_link_options(BlockSmithSetup PRIVATE
    "/MANIFESTUAC:level='asInvoker' uiAccess='false'"
    "/MANIFESTDEPENDENCY:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'")
endif()
