// hub-server.mjs <folder with hub.key and hub.crt>: answers on 127.0.0.1:8443 as the shared hub of the made-up address
// https://hub.example.org/h/furuta-lab, enough for the Launcher to find it available.
import fs from 'node:fs';
import https from 'node:https';

const dir = process.argv[2];
const overview = {
  name: 'Furuta Lab',
  folder: '/srv/furuta-lab',
  size: 0,
  versions: 8,
  keep: 'always',
  created: '2026-11-18T10:00:00Z',
  author: 'Mei',
  schema: 3,
  categories: {},
  recent: [],
};
https
  .createServer({key: fs.readFileSync(`${dir}/hub.key`), cert: fs.readFileSync(`${dir}/hub.crt`)}, (req, res) => {
    res.writeHead(200, {'content-type': 'application/json', 'access-control-allow-origin': '*'});
    res.end(JSON.stringify(req.url.endsWith('/api/launcher/overview') ? overview : {apps: []}));
  })
  .listen(8443, '127.0.0.1');
setTimeout(() => process.exit(0), 600_000); // never left behind
