#pragma once

#include <filesystem>
#include <format>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace crvr {

enum class LogLevel { Debug, Info, Warn, Error };

// Inicializa el log en archivo (opcional). Sin llamarla, solo se guarda en memoria y en OutputDebugString.
void logInit(const std::filesystem::path& file);
void logWrite(LogLevel level, std::string message);
// Últimas líneas (las más antiguas primero).
std::vector<std::string> logRecent(size_t maxLines);
// Recibe cada línea nueva (p. ej. para mostrarla en consola). Se llama fuera del bloqueo interno.
void logSetSink(std::function<void(const std::string&)> sink);

template <class... A>
void logInfo(std::format_string<A...> f, A&&... a) {
    logWrite(LogLevel::Info, std::format(f, std::forward<A>(a)...));
}
template <class... A>
void logWarn(std::format_string<A...> f, A&&... a) {
    logWrite(LogLevel::Warn, std::format(f, std::forward<A>(a)...));
}
template <class... A>
void logError(std::format_string<A...> f, A&&... a) {
    logWrite(LogLevel::Error, std::format(f, std::forward<A>(a)...));
}
template <class... A>
void logDebug(std::format_string<A...> f, A&&... a) {
    logWrite(LogLevel::Debug, std::format(f, std::forward<A>(a)...));
}

}  // namespace crvr
