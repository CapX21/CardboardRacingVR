# Dear ImGui v1.93.0 (MIT) — solo los archivos necesarios para Win32 + Direct3D 11.
add_library(imgui STATIC
    imgui/imgui.cpp
    imgui/imgui_draw.cpp
    imgui/imgui_tables.cpp
    imgui/imgui_widgets.cpp
    imgui/backends/imgui_impl_win32.cpp
    imgui/backends/imgui_impl_dx11.cpp)
target_include_directories(imgui PUBLIC imgui imgui/backends)
target_link_libraries(imgui PUBLIC d3d11 dxgi d3dcompiler dwmapi)

# doctest v2.5.3 (MIT) — cabecera única.
add_library(doctest INTERFACE)
target_include_directories(doctest INTERFACE doctest)

# nv-codec-headers n13.1.15.0 (MIT) — solo nvEncodeAPI.h; la DLL se carga en tiempo de ejecución.
add_library(nvenc_headers INTERFACE)
target_include_directories(nvenc_headers SYSTEM INTERFACE nv-codec-headers/include)

# OpenVR SDK v2.15.6 (BSD-3-Clause) — solo cabeceras.
add_library(openvr_headers INTERFACE)
target_include_directories(openvr_headers SYSTEM INTERFACE openvr/headers)
