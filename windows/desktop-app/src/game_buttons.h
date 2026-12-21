// Lectura de botones de volantes y mandos (DirectInput 8, modo de fondo y no exclusivo) para asignar el recentrado a
// un botón del volante. El modo no exclusivo convive con el juego, que abre el volante en exclusiva para el force
// feedback. Un hilo propio sondea a 125 Hz; la UI solo lee contadores atómicos.
#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace crvr::app {

struct ButtonBinding {
    std::string deviceGuid;   // GUID de instancia de DirectInput ("{...}")
    std::string deviceName;   // nombre del producto, solo para mostrar
    int button = -1;          // índice 0..127; -1 = sin asignar
    bool valid() const { return button >= 0 && !deviceGuid.empty(); }
};

class GameButtons {
public:
    GameButtons() = default;
    ~GameButtons() { stop(); }
    GameButtons(const GameButtons&) = delete;
    GameButtons& operator=(const GameButtons&) = delete;

    void start();
    void stop();

    void setBinding(const ButtonBinding& b);
    ButtonBinding binding() const;

    // Aprendizaje: el siguiente botón que se pulse en cualquier dispositivo pasa a ser la asignación.
    void beginLearn();
    void cancelLearn() { learning_ = false; }
    bool learning() const { return learning_; }
    // Devuelve true una vez cuando el aprendizaje termina con un botón nuevo.
    bool takeLearned(ButtonBinding* out);

    // Número de pulsaciones del botón asignado desde el arranque (la UI compara con el último valor visto).
    uint32_t presses() const { return presses_.load(); }
    bool boundDevicePresent() const { return boundPresent_.load(); }
    std::vector<std::string> deviceNames() const;
    std::string lastError() const;

private:
    void run();

    std::thread thread_;
    std::atomic<bool> stop_{false}, learning_{false}, learnedReady_{false}, boundPresent_{false};
    std::atomic<uint32_t> presses_{0};
    mutable std::mutex mtx_;
    ButtonBinding binding_, learned_;
    std::vector<std::string> names_;
    std::string error_;
};

}  // namespace crvr::app
