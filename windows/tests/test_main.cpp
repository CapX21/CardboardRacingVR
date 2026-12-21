#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest.h>

#include <cstdio>
#include <cstdlib>

#include "crvr/common/log.h"

int main(int argc, char** argv) {
    // CRVR_TEST_LOG=1 muestra el log del servidor durante las pruebas.
    char* v = nullptr;
    size_t n = 0;
    if (_dupenv_s(&v, &n, "CRVR_TEST_LOG") == 0 && v) {
        crvr::logSetSink([](const std::string& line) {
            std::fprintf(stderr, "    | %s\n", line.c_str());
            std::fflush(stderr);
        });
        free(v);
    }
    doctest::Context ctx(argc, argv);
    return ctx.run();
}
