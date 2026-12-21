#pragma once

#include <cstdint>
#include <string>

namespace crvr {

struct ProcessResult {
    bool started = false;
    bool timedOut = false;
    int exitCode = -1;
    std::string output;  // stdout + stderr combinados
};

// Ejecuta un programa sin ventana y captura su salida. args no incluye el ejecutable.
ProcessResult runProcess(const std::wstring& exe, const std::wstring& args, uint32_t timeoutMs);

std::wstring widen(const std::string& utf8);
std::string narrow(const std::wstring& wide);

}  // namespace crvr
