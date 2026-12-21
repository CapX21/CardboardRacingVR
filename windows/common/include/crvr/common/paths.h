#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>

namespace crvr {

// %LOCALAPPDATA%\CardboardRacingVR (se crea si no existe).
std::filesystem::path appDataDir();
// Carpeta del ejecutable actual.
std::filesystem::path exeDir();

// 16 bytes aleatorios criptográficamente seguros.
std::array<uint8_t, 16> randomId128();
uint32_t randomU32();
std::string toHex(const uint8_t* data, size_t n);
bool fromHex(const std::string& hex, uint8_t* out, size_t n);

// Ajustes clave=valor en UTF-8 (una línea por clave).
class KeyValueFile {
public:
    explicit KeyValueFile(std::filesystem::path path) : path_(std::move(path)) {}
    void load();
    void save() const;
    std::string get(const std::string& key, const std::string& fallback = {}) const;
    double getNumber(const std::string& key, double fallback) const;
    bool getBool(const std::string& key, bool fallback) const;
    void set(const std::string& key, const std::string& value) { values_[key] = value; }
    void setNumber(const std::string& key, double value);
    void setBool(const std::string& key, bool value) { values_[key] = value ? "1" : "0"; }
    void erase(const std::string& key) { values_.erase(key); }

private:
    std::filesystem::path path_;
    std::map<std::string, std::string> values_;
};

}  // namespace crvr
