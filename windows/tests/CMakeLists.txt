add_executable(crvr_tests
    test_main.cpp
    test_protocol.cpp
    test_core.cpp
    test_host_server.cpp
    test_video.cpp
    test_ipc.cpp
    test_desktop.cpp)
target_link_libraries(crvr_tests PRIVATE crvr_tracking_server crvr_video doctest)
target_compile_definitions(crvr_tests PRIVATE CRVR_TEST_VECTORS_DIR="${CRVR_ROOT}/tests/protocol-vectors")
crvr_warnings(crvr_tests)
add_test(NAME crvr_tests COMMAND crvr_tests)
