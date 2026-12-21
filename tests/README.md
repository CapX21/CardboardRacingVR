# tests/

| Carpeta / archivo | Qué prueba | Cómo se ejecuta | Desde |
|---|---|---|---|
| `protocol-vectors/tracking_v1.hex` | Vector normativo del mensaje `TRACKING` (protocolo v1) | Lo leen las pruebas de PowerShell, C++ y Kotlin | Fase 1 |
| `protocol-vectors/verify-vectors.ps1` | Construye el mensaje según la especificación y lo compara con el `.hex` y con `PROTOCOL.md` | `powershell -ExecutionPolicy Bypass -File tests\protocol-vectors\verify-vectors.ps1` | Fase 1 |
| `../tools/check-environment.ps1` | Inventario del entorno (solo lectura) | `powershell -ExecutionPolicy Bypass -File tools\check-environment.ps1` | Fase 1 |
| `integration/` (pendiente) | Tracking y vídeo extremo a extremo, latencias, pérdidas | Scripts + registros CSV | Fases 2–3 |
| `measurements/` (pendiente) | Resultados medidos (latencia, deriva, temperatura) con fecha y configuración | — | Fases 2–7 |

Las pruebas unitarias propias de cada componente viven junto a su código (`windows/**/tests`, `android/**/src/test`).
