# Fase 3: GPU (D3D11), patrón de prueba estéreo, codificador NVENC y el hilo de vídeo.
add_library(crvr_video STATIC
    src/gpu_device.cpp
    src/nvenc_encoder.cpp
    src/desktop_capture.cpp
    src/desktop_controller.cpp
    src/desktop_view.cpp
    src/test_pattern.cpp
    src/video_streamer.cpp)
target_include_directories(crvr_video PUBLIC include)
target_link_libraries(crvr_video PUBLIC crvr_common crvr_protocol PRIVATE nvenc_headers d3d11 dxgi d3dcompiler)
crvr_warnings(crvr_video)
