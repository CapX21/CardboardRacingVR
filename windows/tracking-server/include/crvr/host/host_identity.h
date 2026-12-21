#pragma once

#include <filesystem>
#include <string>

#include "crvr/protocol.h"

namespace crvr::host {

struct HostIdentity {
    proto::Id128 hostId{};
    std::string hostName;
    std::filesystem::path pairingFile;
};

// Lee o crea %LOCALAPPDATA%\CardboardRacingVR\host.ini (hostId estable) y usa el nombre del equipo.
// La app de escritorio y crvr_probe comparten identidad y emparejamientos.
HostIdentity loadOrCreateIdentity();

}  // namespace crvr::host
