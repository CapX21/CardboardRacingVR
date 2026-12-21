// Ejemplo de consumidor: escucha la salida UDP y muestra la punta del índice y los eventos de pinza.
// Uso: node listen.js [--udp 47721] [--seconds N]
import { createSocket } from 'node:dgram';

const arg = (n, d) => { const i = process.argv.indexOf(n); return i > 0 ? process.argv[i + 1] : d; };
const port = Number(arg('--udp', 47721));
const seconds = Number(arg('--seconds', 0));
const sock = createSocket({ type: 'udp4', reuseAddr: true });
let n = 0, last = 0, hands = 0, pinches = 0;

sock.on('message', (buf) => {
  const m = JSON.parse(buf.toString());
  if (m.type === 'pinch') {
    pinches++;
    console.log(`PINZA ${m.state ? 'ON ' : 'OFF'} mano=${m.hand} x=${m.x} y=${m.y}`);
    return;
  }
  n++;
  if (m.hands.length) hands++;
  if (Date.now() - last > 500) {
    last = Date.now();
    console.log(m.indexTip ? `índice x=${m.indexTip.x.toFixed(3)} y=${m.indexTip.y.toFixed(3)} pinza=${m.pinch} (${m.fps} fps, ${m.hand})`
      : `sin manos (${m.fps} fps)`);
  }
});
sock.bind(port, '127.0.0.1', () => console.log(`Escuchando UDP 127.0.0.1:${port}`));
if (seconds > 0) setTimeout(() => {
  console.log(`Resumen: ${n} mensajes, ${hands} con mano, ${pinches} eventos de pinza`);
  process.exit(0);
}, seconds * 1000);
