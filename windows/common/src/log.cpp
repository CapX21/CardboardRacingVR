#include "crvr/common/log.h"

#include <windows.h>

#include <chrono>
#include <cstdio>
#include <deque>
#include <mutex>

namespace crvr {
namespace {

std::mutex g_mutex;
std::deque<std::string> g_recent;
FILE* g_file = nullptr;
std::function<void(const std::string&)> g_sink;
constexpr size_t kMaxRecent = 500;

const char* levelName(LogLevel l) {
    switch (l) {
        case LogLevel::Debug: return "DBG";
        case LogLevel::Info: return "INF";
        case LogLevel::Warn: return "AVI";
        case LogLevel::Error: return "ERR";
    }
    return "???";
}

std::string timestamp() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    return std::format("{:02}:{:02}:{:02}.{:03}", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
}

}  // namespace

void logInit(const std::filesystem::path& file) {
    std::lock_guard lock(g_mutex);
    if (g_file) {
        fclose(g_file);
        g_file = nullptr;
    }
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    g_file = _wfsopen(file.c_str(), L"a", _SH_DENYNO);
}

void logWrite(LogLevel level, std::string message) {
    std::string line = std::format("{} [{}] {}", timestamp(), levelName(level), message);
    OutputDebugStringA((line + "\n").c_str());
    std::function<void(const std::string&)> sink;
    {
        std::lock_guard lock(g_mutex);
        if (g_file) {
            std::fputs(line.c_str(), g_file);
            std::fputc('\n', g_file);
            std::fflush(g_file);
        }
        g_recent.push_back(line);
        while (g_recent.size() > kMaxRecent) g_recent.pop_front();
        sink = g_sink;
    }
    if (sink) sink(line);
}

void logSetSink(std::function<void(const std::string&)> sink) {
    std::lock_guard lock(g_mutex);
    g_sink = std::move(sink);
}

std::vector<std::string> logRecent(size_t maxLines) {
    std::lock_guard lock(g_mutex);
    const size_t n = std::min(maxLines, g_recent.size());
    return {g_recent.end() - static_cast<std::ptrdiff_t>(n), g_recent.end()};
}

}  // namespace crvr
