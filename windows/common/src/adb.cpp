#include "crvr/common/adb.h"

#include <windows.h>

#include <cstdlib>
#include <format>
#include <sstream>

#include "crvr/common/process.h"

namespace crvr {
namespace {

std::filesystem::path envPath(const wchar_t* name) {
    wchar_t* value = nullptr;
    size_t len = 0;
    if (_wdupenv_s(&value, &len, name) != 0 || !value) return {};
    std::filesystem::path p(value);
    free(value);
    return p;
}

std::string trimLines(const std::string& s) {
    std::string out = s;
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r' || out.back() == ' ')) out.pop_back();
    return out;
}

}  // namespace

// Orden: SDK de Android (el mismo adb que usa Android Studio; dos versiones distintas de adb se matan el
// servidor mutuamente), después PATH y por último los paquetes de winget.
std::optional<std::filesystem::path> AdbClient::find() {
    std::vector<std::filesystem::path> candidates;
    const auto local = envPath(L"LOCALAPPDATA");
    for (const wchar_t* var : {L"ANDROID_HOME", L"ANDROID_SDK_ROOT"}) {
        const auto sdk = envPath(var);
        if (!sdk.empty()) candidates.push_back(sdk / L"platform-tools" / L"adb.exe");
    }
    if (!local.empty()) candidates.push_back(local / L"Android" / L"Sdk" / L"platform-tools" / L"adb.exe");
    for (const auto& c : candidates) {
        std::error_code ec;
        if (std::filesystem::exists(c, ec)) return c;
    }
    candidates.clear();

    wchar_t found[MAX_PATH] = {};
    if (SearchPathW(nullptr, L"adb.exe", nullptr, MAX_PATH, found, nullptr) > 0) return std::filesystem::path(found);

    if (!local.empty()) {
        candidates.push_back(local / L"Microsoft" / L"WinGet" / L"Links" / L"adb.exe");
        std::error_code ec;
        const auto pkgs = local / L"Microsoft" / L"WinGet" / L"Packages";
        for (const auto& e : std::filesystem::directory_iterator(pkgs, ec)) {
            if (e.is_directory() && e.path().filename().wstring().starts_with(L"Google.PlatformTools"))
                candidates.push_back(e.path() / L"platform-tools" / L"adb.exe");
        }
    }
    for (const auto& c : candidates) {
        std::error_code ec;
        if (std::filesystem::exists(c, ec)) return c;
    }
    return std::nullopt;
}

std::vector<AdbDevice> AdbClient::parseDevices(const std::string& output) {
    std::vector<AdbDevice> out;
    std::istringstream in(output);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line.starts_with("List of devices") || line.starts_with("*")) continue;
        std::istringstream ls(line);
        AdbDevice d;
        ls >> d.serial >> d.state;
        if (d.serial.empty() || d.state.empty()) continue;
        std::string tok;
        while (ls >> tok) {
            const auto colon = tok.find(':');
            if (colon == std::string::npos) continue;
            const auto key = tok.substr(0, colon), value = tok.substr(colon + 1);
            if (key == "model") d.model = value;
            else if (key == "product") d.product = value;
            else if (key == "device") d.device = value;
        }
        out.push_back(std::move(d));
    }
    return out;
}

std::vector<AdbDevice> AdbClient::devices(std::string* err) const {
    const auto r = runProcess(exe_.wstring(), L"devices -l", 8000);
    if (!r.started || r.timedOut || r.exitCode != 0) {
        if (err) *err = r.started ? trimLines(r.output) : "no se pudo ejecutar adb";
        return {};
    }
    return parseDevices(r.output);
}

bool AdbClient::reverse(const std::string& serial, uint16_t devicePort, uint16_t hostPort, std::string* err) const {
    const auto args = std::format(L"-s {} reverse tcp:{} tcp:{}", widen(serial), devicePort, hostPort);
    const auto r = runProcess(exe_.wstring(), args, 8000);
    if (!r.started || r.timedOut || r.exitCode != 0) {
        if (err) *err = r.started ? trimLines(r.output) : "no se pudo ejecutar adb";
        return false;
    }
    return true;
}

std::vector<std::string> AdbClient::reverseList(const std::string& serial) const {
    const auto r = runProcess(exe_.wstring(), std::format(L"-s {} reverse --list", widen(serial)), 8000);
    std::vector<std::string> out;
    std::istringstream in(r.output);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty()) out.push_back(line);
    }
    return out;
}

bool AdbClient::startActivity(const std::string& serial, const std::string& component, std::string* err) const {
    const auto r = runProcess(exe_.wstring(), std::format(L"-s {} shell am start -n {}", widen(serial), widen(component)), 8000);
    const bool ok = r.started && !r.timedOut && r.exitCode == 0 && r.output.find("Error") == std::string::npos;
    if (!ok && err) *err = trimLines(r.output);
    return ok;
}

std::string AdbClient::shell(const std::string& serial, const std::string& command, uint32_t timeoutMs) const {
    const auto r = runProcess(exe_.wstring(), std::format(L"-s {} shell {}", widen(serial), widen(command)), timeoutMs);
    return trimLines(r.output);
}

}  // namespace crvr
