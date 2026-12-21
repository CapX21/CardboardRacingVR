#pragma once

#include <filesystem>
#include <map>
#include <string>

#include "crvr/protocol.h"

namespace crvr::host {

// Teléfonos emparejados para Wi-Fi: deviceId → token. Se guarda en texto (hex) si hay ruta.
class PairingStore {
public:
    explicit PairingStore(std::filesystem::path file = {}) : file_(std::move(file)) { load(); }
    bool isTrusted(const proto::Id128& deviceId, const proto::Id128& token) const;
    void add(const proto::Id128& deviceId, const proto::Id128& token);
    void remove(const proto::Id128& deviceId);
    size_t size() const { return entries_.size(); }

private:
    void load();
    void save() const;
    std::filesystem::path file_;
    std::map<std::string, std::string> entries_;  // hex(deviceId) → hex(token)
};

}  // namespace crvr::host
