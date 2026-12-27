// people.mjs <dir> <port> <join|link> <mode>: who is in the hub, through the requests its pages make
import {readFileSync, writeFileSync} from 'node:fs';
import https from 'node:https';

const [dir, port, step, mode] = process.argv.slice(2);
const host = 'furuta-lab.tail1234.ts.net';
const hub = readFileSync(`${dir}/Furuta Lab/.paperboat/hub.toml`, 'utf8').match(/^id = "([^"]+)"/m)[1];

function ask(path, body, cookie = '') {
  return new Promise((ok, no) => {
    const text = JSON.stringify(body);
    const req = https.request(
      {
        host: '127.0.0.1',
        port,
        servername: host,
        path,
        method: 'POST',
        rejectUnauthorized: false,
        headers: {
          host,
          origin: `https://${host}`,
          'content-type': 'application/json',
          'content-length': Buffer.byteLength(text),
          ...(cookie ? {cookie} : {}),
        },
      },
      res => {
        let got = '';
        res.on('data', d => (got += d));
        res.on('end', () =>
          res.statusCode < 300
            ? ok({cookie: res.headers['set-cookie']?.[0]?.split(';')[0], body: got ? JSON.parse(got) : {}})
            : no(Error(`${path}: ${res.statusCode} ${got}`)),
        );
      },
    );
    req.on('error', no);
    req.end(text);
  });
}
const code = link => link.split('#')[1];
const hostCode = log => code(readFileSync(`${dir}/${log}`, 'utf8').match(/https:\S*\/join#\S+/)[0]);
const invitation = async (host, many, may) => (await ask(`/h/${hub}/auth/invitations`, {many, may, days: 7}, host)).body.link;
const join = async (link, name) => (await ask('/join', {code: code(link), name})).cookie;

if (step === 'join') {
  const mei = (await ask('/join', {code: hostCode('share.log'), name: 'Mei'})).cookie;
  const several = await invitation(mei, true, 'edit');
  await join(several, 'Aiko');
  const tomas = mode === 'people' ? await join(await invitation(mei, false, 'run'), 'Tomas') : undefined;
  writeFileSync(`${dir}/cookies.json`, JSON.stringify({hub, mei, tomas}));
} else {
  const {mei} = JSON.parse(readFileSync(`${dir}/cookies.json`));
  const link = mode === 'people' ? `https://${host}/join#${hostCode('again.log')}` : await invitation(mei, false, 'run');
  if (mode === 'page') writeFileSync(`${dir}/link`, link);
  else {
    const {body} = await ask('/join/ticket', {code: code(link), name: mode === 'people' ? 'Mei' : 'Tomas'});
    writeFileSync(`${dir}/link`, `paperboat://join/${host}#${body.ticket}`);
  }
}
