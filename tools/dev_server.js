// Development server (Node.js, no dependencies).
//
//   node tools/dev_server.js            serve web/ on http://localhost:8080
//   node tools/dev_server.js --native   also start tools/native_bridge and
//                                       answer /api so web/?engine=native
//                                       runs on the natively compiled C++ engine
//
// The deployed site never uses this; it loads web/sim.wasm directly.

const http = require('http');
const fs = require('fs');
const path = require('path');
const { spawn } = require('child_process');

const root = path.join(__dirname, '..', 'web');
const port = Number(process.env.PORT || 8080);
const useNative = process.argv.includes('--native');

const types = {
  '.html': 'text/html; charset=utf-8', '.js': 'text/javascript; charset=utf-8', '.css': 'text/css; charset=utf-8',
  '.wasm': 'application/wasm', '.json': 'application/json', '.png': 'image/png', '.svg': 'image/svg+xml',
};

let bridge = null;
let pending = [];
let buffer = '';
if (useNative) {
  const exe = path.join(__dirname, process.platform === 'win32' ? 'native_bridge.exe' : 'native_bridge');
  bridge = spawn(exe, [], { stdio: ['pipe', 'pipe', 'inherit'] });
  bridge.stdout.setEncoding('utf8');
  bridge.stdout.on('data', (chunk) => {
    buffer += chunk;
    let nl;
    while ((nl = buffer.indexOf('\n')) >= 0) {
      const line = buffer.slice(0, nl);
      buffer = buffer.slice(nl + 1);
      const resolve = pending.shift();
      if (resolve) resolve(line);
    }
  });
  bridge.on('exit', (code) => { console.error('native bridge exited', code); process.exit(1); });
}

function ask(command) {
  return new Promise((resolve) => { pending.push(resolve); bridge.stdin.write(command.replace(/\n/g, ' ') + '\n'); });
}

http.createServer((req, res) => {
  if (req.url === '/api' && req.method === 'POST' && bridge) {
    let body = '';
    req.on('data', (d) => { body += d; });
    req.on('end', async () => {
      const out = await ask(body);
      res.writeHead(200, { 'Content-Type': 'text/plain' });
      res.end(out);
    });
    return;
  }
  const urlPath = decodeURIComponent(req.url.split('?')[0]);
  let file = path.normalize(path.join(root, urlPath === '/' ? 'index.html' : urlPath));
  if (!file.startsWith(root)) { res.writeHead(403); res.end(); return; }
  fs.readFile(file, (err, data) => {
    if (err) { res.writeHead(404); res.end('not found'); return; }
    res.writeHead(200, { 'Content-Type': types[path.extname(file)] || 'application/octet-stream' });
    res.end(data);
  });
}).listen(port, () => {
  console.log(`Serving ${root} at http://localhost:${port}/` + (useNative ? '  (native engine: /?engine=native)' : ''));
});
