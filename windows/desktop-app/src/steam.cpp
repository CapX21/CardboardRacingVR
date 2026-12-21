#include "steam.h"

#include <windows.h>
#include <shellapi.h>

#include <cctype>
#include <format>
#include <fstream>
#include <regex>
#include <sstream>
#include <vector>

namespace crvr::app {

SteamInfo detectSteam() {
    SteamInfo info;
    wchar_t buf[MAX_PATH] = {};
    DWORD size = sizeof buf;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath", RRF_RT_REG_SZ, nullptr, buf, &size) != ERROR_SUCCESS)
        return info;
    info.steamPath = std::filesystem::path(buf).make_preferred();

    std::vector<std::filesystem::path> libraries{info.steamPath / L"steamapps"};
    std::ifstream vdf(info.steamPath / L"steamapps" / L"libraryfolders.vdf");
    std::stringstream ss;
    ss << vdf.rdbuf();
    const std::string text = ss.str();
    const std::regex re("\"path\"\\s+\"([^\"]+)\"");
    for (auto it = std::sregex_iterator(text.begin(), text.end(), re); it != std::sregex_iterator(); ++it) {
        std::string p = (*it)[1].str();
        std::string unescaped;
        for (size_t i = 0; i < p.size(); ++i) {
            if (p[i] == '\\' && i + 1 < p.size() && p[i + 1] == '\\') ++i;
            unescaped.push_back(p[i]);
        }
        libraries.push_back(std::filesystem::path(unescaped) / "steamapps");
    }
    auto installed = [&](uint32_t appId) {
        for (const auto& lib : libraries) {
            std::error_code ec;
            if (std::filesystem::exists(lib / std::format("appmanifest_{}.acf", appId), ec)) return true;
        }
        return false;
    };
    info.steamVr = installed(kAppSteamVR);
    info.assettoCorsa = installed(kAppAssettoCorsa);
    info.acc = installed(kAppACC);
    return info;
}

int MinecraftInfo::withVivecraft() const {
    int n = 0;
    for (const auto& i : instances) n += i.vivecraftJar.empty() ? 0 : 1;
    return n;
}

namespace {
std::string jsonString(const std::string& text, const char* key) {
    const std::regex re(std::string("\"") + key + "\"\\s*:\\s*\"([^\"]*)\"");
    std::smatch m;
    return std::regex_search(text, m, re) ? m[1].str() : std::string();
}
std::filesystem::path knownFolder(const wchar_t* env) {
    wchar_t buf[MAX_PATH] = {};
    const DWORD n = GetEnvironmentVariableW(env, buf, MAX_PATH);
    return n > 0 && n < MAX_PATH ? std::filesystem::path(buf) : std::filesystem::path();
}
}  // namespace

MinecraftInfo detectMinecraft() {
    MinecraftInfo info;
    std::error_code ec;
    const auto exe = knownFolder(L"LOCALAPPDATA") / L"Programs" / L"CurseForge Windows" / L"CurseForge.exe";
    if (std::filesystem::exists(exe, ec)) info.curseforgeExe = exe;
    const auto root = knownFolder(L"USERPROFILE") / L"curseforge" / L"minecraft" / L"Instances";
    if (!std::filesystem::is_directory(root, ec)) return info;
    for (const auto& dir : std::filesystem::directory_iterator(root, ec)) {
        if (!dir.is_directory(ec)) continue;
        McInstance mi;
        mi.name = dir.path().filename().string();
        std::ifstream f(dir.path() / L"minecraftinstance.json");
        std::stringstream ss;
        ss << f.rdbuf();
        const std::string text = ss.str();
        mi.version = jsonString(text, "gameVersion");
        // "baseModLoader": { ... "name": "neoforge-21.1.268" ... }
        if (const auto pos = text.find("\"baseModLoader\""); pos != std::string::npos) mi.loader = jsonString(text.substr(pos), "name");
        for (const auto& m : std::filesystem::directory_iterator(dir.path() / L"mods", ec)) {
            std::string n = m.path().filename().string();
            std::string lower = n;
            for (auto& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (lower.starts_with("vivecraft") && lower.ends_with(".jar")) mi.vivecraftJar = n;
        }
        info.instances.push_back(std::move(mi));
    }
    return info;
}

bool launchCurseForge(const MinecraftInfo& info) {
    if (info.curseforgeExe.empty()) return false;
    return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", info.curseforgeExe.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) > 32;
}

bool launchSteamApp(uint32_t appId) {
    const auto url = std::format(L"steam://rungameid/{}", appId);
    return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) > 32;
}

}  // namespace crvr::app
