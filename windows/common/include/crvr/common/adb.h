#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace crvr {

struct AdbDevice {
    std::string serial;
    std::string state;  // device, unauthorized, offline...
    std::string model;  // p. ej. SM_S921U
    std::string product;
    std::string device;
};

// Cliente mínimo de la herramienta adb (Android Platform-Tools).
class AdbClient {
public:
    // Busca adb.exe: PATH, alias de winget, SDK de Android (ANDROID_HOME o %LOCALAPPDATA%\Android\Sdk).
    static std::optional<std::filesystem::path> find();

    explicit AdbClient(std::filesystem::path adbExe) : exe_(std::move(adbExe)) {}
    const std::filesystem::path& path() const { return exe_; }

    std::vector<AdbDevice> devices(std::string* err = nullptr) const;
    // adb -s SERIAL reverse tcp:devicePort tcp:hostPort
    bool reverse(const std::string& serial, uint16_t devicePort, uint16_t hostPort, std::string* err = nullptr) const;
    std::vector<std::string> reverseList(const std::string& serial) const;
    bool startActivity(const std::string& serial, const std::string& component, std::string* err = nullptr) const;
    std::string shell(const std::string& serial, const std::string& command, uint32_t timeoutMs = 5000) const;

    static std::vector<AdbDevice> parseDevices(const std::string& output);

private:
    std::filesystem::path exe_;
};

}  // namespace crvr
