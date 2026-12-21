# Servidor de sesión y tracking del PC (usado por la app de escritorio, crvr_probe y las pruebas).
add_library(crvr_tracking_server STATIC
    src/clock_sync.cpp
    src/driver_bridge.cpp
    src/host_identity.cpp
    src/host_server.cpp
    src/pairing_store.cpp
    src/tracking_stats.cpp)
target_include_directories(crvr_tracking_server PUBLIC include)
target_link_libraries(crvr_tracking_server PUBLIC crvr_common crvr_protocol)
crvr_warnings(crvr_tracking_server)

add_executable(crvr_probe tools/crvr_probe.cpp)
target_link_libraries(crvr_probe PRIVATE crvr_tracking_server crvr_video)
crvr_warnings(crvr_probe)
# Simulador de la app del PC y de un teléfono quieto, para probar el driver de SteamVR sin teléfono.
add_executable(crvr_fakehost tools/crvr_fakehost.cpp)
target_link_libraries(crvr_fakehost PRIVATE crvr_tracking_server crvr_video)
crvr_warnings(crvr_fakehost)
