#include "crvr/host/pairing_store.h"

#include <fstream>
#include <sstream>

#include "crvr/common/paths.h"

namespace crvr::host {

static std::string hex(const proto::Id128& id) { return toHex(id.data(), id.size()); }

bool PairingStore::isTrusted(const proto::Id128& deviceId, const proto::Id128& token) const {
    const proto::Id128 zero{};
    if (token == zero) return false;
    const auto it = entries_.find(hex(deviceId));
    return it != entries_.end() && it->second == hex(token);
}

void PairingStore::add(const proto::Id128& deviceId, const proto::Id128& token) {
    entries_[hex(deviceId)] = hex(token);
    save();
}

void PairingStore::remove(const proto::Id128& deviceId) {
    entries_.erase(hex(deviceId));
    save();
}

void PairingStore::load() {
    entries_.clear();
    if (file_.empty()) return;
    std::ifstream in(file_);
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream ls(line);
        std::string dev, tok;
        if (ls >> dev >> tok && dev.size() == 32 && tok.size() == 32) entries_[dev] = tok;
    }
}

void PairingStore::save() const {
    if (file_.empty()) return;
    std::error_code ec;
    std::filesystem::create_directories(file_.parent_path(), ec);
    std::ofstream out(file_, std::ios::trunc);
    for (const auto& [dev, tok] : entries_) out << dev << ' ' << tok << '\n';
}

}  // namespace crvr::host
