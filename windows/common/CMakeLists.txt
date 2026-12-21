add_library(crvr_common STATIC
    src/adb.cpp
    src/clock.cpp
    src/log.cpp
    src/net.cpp
    src/paths.cpp
    src/process.cpp)
target_include_directories(crvr_common PUBLIC include)
target_link_libraries(crvr_common PUBLIC ws2_32 iphlpapi bcrypt shell32 ole32)
crvr_warnings(crvr_common)
