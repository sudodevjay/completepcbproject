// Preview of the web page without the board: serves web/index.html and a fake
// /api/*, so the page can be clicked through on the PC.
//   node tools/mock_server.js      ->  http://localhost:8080  (admin / Housys@123)
//   NOAUTH=1 node tools/mock_server.js   (no login, for a quick look)
// Nothing here runs on the controller.
const http = require('http');
const fs = require('fs');
const path = require('path');

const PAGE = path.join(__dirname, '..', 'web', 'index.html');
const USER = 'admin', PASS = 'Housys@123';

const cfg = {
  dev_name: 'HS-NIO-16', mac: '34:85:18:4E:49:01', ip: '192.168.1.200', subnet: '255.255.255.0', gateway: '192.168.1.1', dhcp_en: 0,
  http_en: 1, http_secret: '', tcps_en: 1, tcps_proto: 0, tcps_port: 4196,
  tcpc_en: 0, tcpc_proto: 0, tcpc_ip: '192.168.1.100', tcpc_port: 4196,
  udps_en: 1, udps_proto: 1, udps_port: 47808, udpc_en: 0, udpc_proto: 0, udpc_ip: '192.168.1.100', udpc_port: 4197,
  mqtt_en: 0, mqtt_ip: '192.168.1.100', mqtt_port: 1883, mqtt_user: '', mqtt_client: 'hs-nio-16', mqtt_state: 'hs-nio/state', mqtt_cmd: 'hs-nio/set',
  mbt_en: 1, mbt_port: 502, rs_en: 0, rs_proto: 1, rs_addr: 1, rs_baud: 9600, rs_stop: 1, rs_parity: 0,
  tuya_en: 0, tuya_region: 5, tuya_pid: '', tuya_did: '', ntp_server: 'pool.ntp.org',
  bac_name: 'HS-NIO-16', bac_auto: 1, bac_instance: 0, web_user: USER,
};
for (let i = 1; i <= 16; i++) Object.assign(cfg, { ['di' + i + '_name']: 'DI-' + i, ['di' + i + '_invert']: 0, ['di' + i + '_action']: 0, ['di' + i + '_target']: i, ['di' + i + '_report']: 1, ['di' + i + '_pulse']: 500 });
for (let i = 1; i <= 16; i++) Object.assign(cfg, { ['do' + i + '_name']: 'DO-' + i, ['do' + i + '_poweron']: 0 });
for (let i = 1; i <= 4; i++) Object.assign(cfg, { ['ai' + i + '_name']: 'AI-' + i, ['ai' + i + '_unit']: 'V', ['ai' + i + '_scale']: 1510 });

const io = { di: Array(16).fill(0), do: Array(16).fill(0), ai: [0, 0, 0, 0], ao: [] };
const aio = () => { const mv = io.ai.map(v => Math.round(v * 3100 / 4095)); return { ...io, aimv: mv, aiv: mv.map((m, i) => Math.round(m * cfg['ai' + (i + 1) + '_scale'] / 1000)) }; };
const t0 = Date.now();
const REBOOT = new Set(Object.keys(cfg).filter(k => !/^(di|do|ai)\d|^web_/.test(k)));

function json(res, o) { res.writeHead(200, { 'Content-Type': 'application/json' }); res.end(JSON.stringify(o)); }
function form(s) { return Object.fromEntries(new URLSearchParams(s)); }

http.createServer((req, res) => {
  const auth = req.headers.authorization || '';
  const ok = process.env.NOAUTH === '1' || auth === 'Basic ' + Buffer.from(USER + ':' + PASS).toString('base64');
  let body = '';
  req.on('data', c => body += c);
  req.on('end', () => {
    const url = new URL(req.url, 'http://x');
    if (!ok) { res.writeHead(401, { 'WWW-Authenticate': 'Basic realm="IO Controller"' }); return res.end('Login required'); }
    io.ai = io.ai.map((v, i) => Math.round(2048 + 1500 * Math.sin((Date.now() - t0) / 3000 + i)));
    if (Math.random() < 0.1) io.di[Math.floor(Math.random() * 16)] ^= 1;
    if (url.pathname === '/') { res.writeHead(200, { 'Content-Type': 'text/html' }); return res.end(fs.readFileSync(PAGE)); }
    if (url.pathname === '/api/info') return json(res, {
      model: 'HS-NIO-16', fw: '2.0.0', build: 'mock', serial: '3485184E4901', name: cfg.dev_name, uptime: Math.floor((Date.now() - t0) / 1000),
      ip: cfg.ip, subnet: cfg.subnet, gateway: cfg.gateway, mac: cfg.mac, link: 1, dhcp: cfg.dhcp_en, time: Math.floor(Date.now() / 1000), tuya: cfg.tuya_en ? 'connected' : 'off', tuya_bind: cfg.tuya_en ? 'https://t.tuya.com/EXAMPLE' : '', io: 'ok', eeprom: 'NVS flash', di_n: 16, do_n: 16, ai_n: 4, ao_n: 0, bac_instance: 5130497,
      proto: { 'TCP Server': 'listening', 'TCP Client': 'off', 'UDP Server (BACnet/IP)': 'open', 'UDP Client': 'off', MQTT: 'off', 'Modbus TCP': 'listening', 'HTTP Server (URL)': 'on', RS485: 'off' },
    });
    if (url.pathname === '/api/io') return json(res, aio());
    if (url.pathname === '/api/config' && req.method === 'GET') return json(res, cfg);
    if (url.pathname === '/api/config') {
      const f = form(body); let reboot = false;
      for (const k in f) { if (k in cfg || k.endsWith('_pass')) { if (REBOOT.has(k) && String(cfg[k]) !== f[k]) reboot = true; if (!k.endsWith('_pass')) cfg[k] = isNaN(f[k]) || f[k] === '' || /ip|mac|subnet|gateway/.test(k) ? f[k] : Number(f[k]); } }
      return json(res, { ok: true, reboot });
    }
    if (url.pathname === '/api/do') { const f = form(body), n = +f.n; for (let i = 0; i < 16; i++) if (n === 0 || n === i + 1) io.do[i] = f.v === 't' ? io.do[i] ^ 1 : +f.v; return json(res, aio()); }
    if (url.pathname.startsWith('/api/')) return json(res, { ok: true });
    res.writeHead(404); res.end('not found');
  });
}).listen(8080, () => console.log('Mock controller: http://localhost:8080  (admin / Housys@123)'));
