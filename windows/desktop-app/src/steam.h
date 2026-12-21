#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace crvr::app {

inline constexpr uint32_t kAppSteamVR = 250820;
inline constexpr uint32_t kAppAssettoCorsa = 244210;
inline constexpr uint32_t kAppACC = 805550;

struct SteamInfo {
    std::filesystem::path steamPath;
    bool steamVr = false;
    bool assettoCorsa = false;
    bool acc = false;
};

SteamInfo detectSteam();
// Abre steam://rungameid/<appId>.
bool launchSteamApp(uint32_t appId);

// Minecraft Java con CurseForge: el modo VR lo da el mod Vivecraft, que usa SteamVR (OpenVR u OpenXR, ambos
// apuntan a SteamVR en este PC) y por tanto nuestro visor, igual que un juego de Steam.
struct McInstance {
    std::string name;
    std::string version;  // versión de Minecraft
    std::string loader;   // forge/neoforge/fabric + versión
    std::string vivecraftJar;  // vacío si no tiene Vivecraft
};
struct MinecraftInfo {
    std::filesystem::path curseforgeExe;  // vacío si no está instalado
    std::vector<McInstance> instances;
    int withVivecraft() const;
};
MinecraftInfo detectMinecraft();
bool launchCurseForge(const MinecraftInfo& info);

}  // namespace crvr::app
