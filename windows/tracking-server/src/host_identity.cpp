#include "crvr/host/host_identity.h"

#include <windows.h>

#include "crvr/common/paths.h"
#include "crvr/common/process.h"

namespace crvr::host {

HostIdentity loadOrCreateIdentity() {
    HostIdentity id;
    const auto dir = appDataDir();
    KeyValueFile kv(dir / L"host.ini");
    kv.load();
    if (!fromHex(kv.get("host_id"), id.hostId.data(), id.hostId.size())) {
        id.hostId = randomId128();
        kv.set("host_id", toHex(id.hostId.data(), id.hostId.size()));
        kv.save();
    }
    wchar_t name[MAX_COMPUTERNAME_LENGTH + 1] = {};
    DWORD n = MAX_COMPUTERNAME_LENGTH + 1;
    id.hostName = GetComputerNameW(name, &n) ? narrow(name) : "PC";
    id.pairingFile = dir / L"paired_devices.txt";
    return id;
}

}  // namespace crvr::host
