# Fase 5: driver de SteamVR. Se genera con la estructura que espera SteamVR:
#   build/windows/steamvr-driver/cardboardracing/
#       driver.vrdrivermanifest
#       resources/settings/default.vrsettings
#       bin/win64/driver_cardboardracing.dll
# y se registra con:  vrpathreg adddriver <ruta a .../cardboardracing>
set(CRVR_DRIVER_DIR "${CMAKE_BINARY_DIR}/steamvr-driver/cardboardracing")

add_library(driver_cardboardracing SHARED
    src/driver_main.cpp
    src/d3d_compositor.cpp)
target_link_libraries(driver_cardboardracing PRIVATE crvr_common openvr_headers d3d11 dxgi d3dcompiler ws2_32)
crvr_warnings(driver_cardboardracing)
set_target_properties(driver_cardboardracing PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CRVR_DRIVER_DIR}/bin/win64"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CRVR_DRIVER_DIR}/bin/win64"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CRVR_DRIVER_DIR}/bin/win64")
# Aplicación VR de prueba (carga openvr_api.dll de SteamVR en tiempo de ejecución).
add_executable(crvr_vrtest tools/crvr_vrtest.cpp)
target_link_libraries(crvr_vrtest PRIVATE crvr_video crvr_common openvr_headers)
crvr_warnings(crvr_vrtest)
# Monitor de tiempos de frame de SteamVR (Fase 6): se conecta como aplicación de fondo.
add_executable(crvr_frametiming tools/crvr_frametiming.cpp)
target_link_libraries(crvr_frametiming PRIVATE openvr_headers)
crvr_warnings(crvr_frametiming)
# Visor y mandos en vivo (posición de la cabeza por cámara, mando de mano): aplicación de fondo.
add_executable(crvr_devices tools/crvr_devices.cpp)
target_link_libraries(crvr_devices PRIVATE openvr_headers)
crvr_warnings(crvr_devices)

configure_file(driver.vrdrivermanifest "${CRVR_DRIVER_DIR}/driver.vrdrivermanifest" COPYONLY)
configure_file(resources/input/crvr_remote_profile.json "${CRVR_DRIVER_DIR}/resources/input/crvr_remote_profile.json" COPYONLY)
configure_file(resources/settings/default.vrsettings "${CRVR_DRIVER_DIR}/resources/settings/default.vrsettings" COPYONLY)
