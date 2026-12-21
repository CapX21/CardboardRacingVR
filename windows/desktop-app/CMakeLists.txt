# Cardboard Racing VR PC (app de escritorio = proceso host).
add_executable(CardboardRacingVR WIN32
    src/main.cpp
    src/app.cpp
    src/adb_monitor.cpp
    src/game_buttons.cpp
    src/gpu_monitor.cpp
    src/orientation_view.cpp
    src/steam.cpp
    src/theme.cpp
    res/app.manifest)
target_link_libraries(CardboardRacingVR PRIVATE crvr_tracking_server crvr_video imgui winmm dinput8 dxguid)
crvr_warnings(CardboardRacingVR)
set_target_properties(CardboardRacingVR PROPERTIES OUTPUT_NAME "CardboardRacingVR")
