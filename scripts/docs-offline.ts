// node scripts/docs-offline.ts <export> [<hub>]: the docs export Paperboat ships reads with no connection. A release
// exports its docs hub (`malachite hub site docs <export> --check`, with no --site, --guides or --version) and the
// Launcher's and the CLI's F1 and Learn more open it in Malachite reader, offline: nothing it loads may come from
// another host. (Julix's, Malachite's and Simplicial's scripts/docs-offline.ts, the same check: keep them alike.)
//
// 1. The files: no page, stylesheet or script loads from another host (a script, a stylesheet, a font, a picture, a
//    frame, a redirect); help/<id>.html goes on to a page of the export. A link (<a href>) to the web is allowed: the
//    reader opens it in the browser, when there is a connection. Every help id of the hub's exports
//    (<hub>/export/*/help-ids.json: the CLI's, the Launcher's and the kit's messages; default hub: docs) has its
//    help/<id>.html, going on to a page of the export: Malachite 0.7.0's --check reads only export/help-ids.json.
// 2. The reader, in Chrome (set CHROME, or have one where Linux keeps it), with every request to another host refused:
//    it draws the contents, moves between pages, searches, shows each theme's picture of a pair (when the docs have
//    one), follows a link to a heading, and a help id's page lands on its page and heading. Any request off the export's own server fails it, as
//    does a page error or a 404.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import http from 'node:http';
import type {AddressInfo} from 'node:net';
import path from 'node:path';
import {setTimeout as sleep} from 'node:timers/promises';
import {chromium, type Page} from 'playwright-core';

const root = process.argv[2];
const hub = process.argv[3] ?? 'docs';
if (!root || !fs.existsSync(path.join(root, 'reader/contents.json'))) {
  console.error('usage: node scripts/docs-offline.ts <export> [<hub>] (a folder `malachite hub site <hub>` wrote)');
  process.exit(2);
}

const problems: string[] = [];
const fail = (what: string) => problems.push(what);
const ABSOLUTE = /^(?:[a-z][a-z0-9+.-]*:)?\/\//i; // http://, https://, //host

// absolute addresses reader.js holds that it never loads: SVG and XML namespaces, React's error text, and the base of
// a pb: link into another guide (a link, opened in the browser; also in a message's example)
// what Malachite 0.7.0's reader still asks wrongly (a gap, listed for malachite; not a regression): moved from a page to
// one in a folder, it keeps the favicon's link as the first page wrote it, so it asks <folder>/reader/icon.png
const KNOWN_404 = /\/[^/]+\/reader\/icon\.png$/;
const SCRIPT_TEXT = [
  /^http:\/\/www\.w3\.org\//,
  /^https:\/\/react\.dev\/errors\//,
  /^https:\/\/paperboatlab\.org\/docs\//,
  /^http:\/\/127\.0\.0\.1\/$/, // the base an address is made with where there is no page
];

// --- 1. the files ---------------------------------------------------------------------------------------------------
const files: string[] = [];
const walk = (dir: string) => {
  for (const e of fs.readdirSync(dir, {withFileTypes: true}))
    e.isDirectory() ? walk(path.join(dir, e.name)) : files.push(path.relative(root, path.join(dir, e.name)));
};
walk(root);

let webLinks = 0;
for (const f of files) {
  const text = () => fs.readFileSync(path.join(root, f), 'utf8');
  if (f.endsWith('.html')) {
    const html = text();
    for (const m of html.matchAll(/<([a-z]+)\b([^>]*)>/gi)) {
      const [tag, attrs] = [m[1].toLowerCase(), m[2]];
      for (const a of attrs.matchAll(/\b(src|srcset|href|poster|data|content|style)\s*=\s*("[^"]*"|'[^']*')/gi)) {
        const name = a[1].toLowerCase(),
          value = a[2].slice(1, -1).replace(/&amp;/g, '&');
        if (name === 'href' && tag === 'a') {
          if (ABSOLUTE.test(value)) webLinks++;
          continue;
        }
        const urls =
          name === 'content'
            ? /http-equiv\s*=\s*["']?refresh/i.test(attrs)
              ? [value.replace(/^[^;]*;\s*url=/i, '')]
              : []
            : name === 'style'
              ? [...value.matchAll(/url\(\s*['"]?([^'")]+)/g)].map(u => u[1])
              : name === 'srcset'
                ? value.split(',').map(s => s.trim().split(/\s+/)[0])
                : [value];
        for (const u of urls.filter(x => ABSOLUTE.test(x))) fail(`${f}: <${tag} ${name}> loads ${u}`);
      }
    }
  } else if (f.endsWith('.css')) {
    for (const m of text().matchAll(/(?:url\(\s*['"]?|@import\s+['"])([^'")\s]+)/g)) if (ABSOLUTE.test(m[1])) fail(`${f}: loads ${m[1]}`);
  } else if (f.endsWith('.js')) {
    for (const u of new Set(text().match(/https?:\/\/[^\s"'`)\\]+/g) ?? []))
      if (!SCRIPT_TEXT.some(ok => ok.test(u))) fail(`${f}: holds ${u}, which it may load`);
  }
}
// every help id the platform exports: its help/<id>.html, going on to a page of the export
const exports = fs.existsSync(path.join(hub, 'export'))
  ? fs.readdirSync(path.join(hub, 'export')).filter(d => fs.existsSync(path.join(hub, 'export', d, 'help-ids.json')))
  : [];
if (!exports.length) fail(`${hub}/export/*/help-ids.json: none (give the hub the export was made from)`);
let helpIds = 0;
for (const d of exports)
  for (const {id} of JSON.parse(fs.readFileSync(path.join(hub, 'export', d, 'help-ids.json'), 'utf8')).ids) {
    helpIds++;
    const f = path.join(root, 'help', `${id}.html`);
    if (!fs.existsSync(f)) {
      fail(`help/${id}.html: missing (${d}'s help id, documented by no page)`);
      continue;
    }
    const to = /http-equiv\s*=\s*["']?refresh["']?\s+content\s*=\s*["'][^;]*;\s*url=([^"'#]+)/i.exec(fs.readFileSync(f, 'utf8'));
    if (!to) fail(`help/${id}.html: goes on to no page`);
    else if (!ABSOLUTE.test(to[1]) && !fs.existsSync(path.join(root, 'help', decodeURIComponent(to[1]))))
      fail(`help/${id}.html: goes on to ${to[1]}, no page of the export`);
  }
const contents = JSON.parse(fs.readFileSync(path.join(root, 'reader/contents.json'), 'utf8'));
for (const key of ['site', 'search'])
  if (contents[key]) fail(`reader/contents.json: ${key} is ${contents[key]}: the shipped export is built without --${key}`);

// --- 2. the reader, offline -----------------------------------------------------------------------------------------
const TYPES: Record<string, string> = {
  '.html': 'text/html',
  '.js': 'text/javascript',
  '.css': 'text/css',
  '.json': 'application/json',
  '.webp': 'image/webp',
  '.png': 'image/png',
  '.svg': 'image/svg+xml',
  '.woff2': 'font/woff2',
};
const server = http.createServer((req, res) => {
  let f = path.join(root, decodeURIComponent(new URL(req.url ?? '/', 'http://x').pathname));
  if (fs.existsSync(f) && fs.statSync(f).isDirectory()) f = path.join(f, 'index.html');
  if (!f.startsWith(path.resolve(root)) || !fs.existsSync(f)) {
    res.writeHead(404).end();
    return;
  }
  res.writeHead(200, {'content-type': TYPES[path.extname(f)] ?? 'application/octet-stream'});
  fs.createReadStream(f).pipe(res);
});
await new Promise<void>(ok => server.listen(0, '127.0.0.1', ok));
const base = `http://127.0.0.1:${(server.address() as AddressInfo).port}/`;

const chrome = [
  process.env.CHROME,
  '/usr/bin/google-chrome',
  '/usr/lib64/chromium-browser/chromium-browser',
  '/usr/lib/chromium/chromium',
  '/usr/bin/chromium',
].find(p => p && fs.existsSync(p));
if (!chrome) {
  console.error('no Chrome: set CHROME');
  process.exit(2);
}
const browser = await chromium.launch({executablePath: chrome});
const step = async (what: string, fn: () => Promise<void>) => {
  try {
    await fn();
    console.error(`ok: ${what}`);
  } catch (e) {
    fail(`${what}: ${(e as Error).message.split('\n')[0]}`);
  }
};
try {
  const context = await browser.newContext({viewport: {width: 1280, height: 860}});
  await context.route('**/*', route => {
    const url = route.request().url();
    if (url.startsWith(base)) return route.continue();
    fail(`requested ${url}`);
    return route.abort();
  });
  const page: Page = await context.newPage();
  page.setDefaultTimeout(10_000);
  page.on('pageerror', e => fail(`page error on ${page.url()}: ${e.message}`));
  page.on('response', r => {
    if (r.status() < 400) return;
    if (r.status() === 404 && KNOWN_404.test(new URL(r.url()).pathname)) console.log(`known gap: 404 for ${r.url()}`);
    else fail(`${r.status()} for ${r.url()}`);
  });
  // the address as the browser tells it, not as a function in the page finds it: a help page is replaced while that runs in
  // it. A hundred looks, not five seconds: a machine that stands still for a while doesn't use them up
  const at = async (p: string, part: 'href' | 'pathname' = 'href') => {
    const there = () => new URL(page.url())[part].endsWith(p);
    for (let look = 0; look < 100 && !there(); look++) await sleep(50);
    assert.ok(there(), `the address is ${page.url()}, not …${p}`);
  };
  const doc = page.locator('article.pb-reader-doc'); // the page as the reader draws it
  // the reader changes the address before it scrolls: wait until the heading is at the top of the view, then read where
  // it is (after 5 s, wherever it is: the check fails with its position). The heading as the reader draws it: the page as
  // written has it too, and the browser jumps to it there before the reader draws over it
  const landed = async (heading: string) => {
    const inPlace = (id: string) => {
      const top = document.querySelector(`article.pb-reader-doc ${id}`)?.getBoundingClientRect().top ?? -1;
      return top >= 0 && top < 300;
    };
    await page.waitForFunction(inPlace, heading, {timeout: 5000}).catch(() => {});
    const top = await doc.locator(heading).evaluate(h => h.getBoundingClientRect().top);
    assert.ok(top >= 0 && top < 300, `the heading at the top of the view (${Math.round(top)} px)`);
  };

  await step('the start page draws the reader and its contents', async () => {
    await page.goto(base);
    await page.locator('.pb-reader-toc').waitFor({timeout: 10_000});
    assert.ok((await page.locator('.pb-reader-toc .nm').count()) >= 3, 'the start page and a row for each manual');
  });
  await step('a contents row moves to its page', async () => {
    await page.getByRole('button', {name: 'User manual', exact: true}).click();
    await at('user/index.html');
    await page.locator('.pb-reader-toc .nm', {hasText: /^The Launcher$/}).click();
    await at('user/launcher.html');
    await doc.getByRole('heading', {name: 'The Launcher', level: 1}).waitFor();
  });
  // the page that shows a light and dark pair, if any: Paperboat's docs have none yet
  const pairPage = files.find(
    f => f.endsWith('.html') && !f.startsWith('help/') && /class="[^"]*\bpair-light\b/.test(fs.readFileSync(path.join(root, f), 'utf8')),
  );
  if (!pairPage) console.error('skipped: no page shows a light and dark pair');
  else
    for (const scheme of ['light', 'dark'] as const)
      await step(`a light and dark pair shows its ${scheme} picture in the ${scheme} theme`, async () => {
        await page.goto(base + pairPage);
        await page.emulateMedia({colorScheme: scheme});
        const shown = doc.locator(`img.pair-${scheme}`).first(),
          other = doc.locator(`img.pair-${scheme === 'light' ? 'dark' : 'light'}`).first();
        await shown.scrollIntoViewIfNeeded();
        await page.waitForFunction(img => (img as HTMLImageElement).complete, await shown.elementHandle());
        assert.ok(await shown.isVisible(), 'shown');
        assert.ok((await shown.evaluate(img => (img as HTMLImageElement).naturalWidth)) > 0, 'loaded');
        assert.ok(!(await other.isVisible()), 'its twin hidden');
      });
  await page.emulateMedia({colorScheme: 'light'});
  await step('search finds a page and goes to it', async () => {
    await page.keyboard.press('Control+k');
    await page.getByRole('combobox').fill('update channels');
    await page.getByRole('option').first().waitFor();
    await page.keyboard.press('Enter');
    await at('user/install.html', 'pathname');
  });
  await step('a link to a heading lands on it', async () => {
    await page.goto(`${base}user/launcher.html`);
    await doc.getByRole('link', {name: 'Updating'}).first().click();
    await at('user/install.html#updating');
    await landed('#updating');
  });
  await step("a help id's page goes on to its page and lands on the heading", async () => {
    await page.goto(`${base}help/launcher.page.packages.html`);
    await at('user/launcher.html#packages');
    await landed('#packages');
  });
  // the Launcher's messages and the CLI's: each on its section of its Messages page
  for (const [app, page_] of [
    ['launcher', 'user/messages-launcher.html'],
    ['paperboat', 'user/messages-cli.html'],
  ])
    await step(`a ${app}.msg.* help id lands on its section of ${page_}`, async () => {
      const help: Record<string, string> = JSON.parse(fs.readFileSync(path.join(root, 'reader/help.json'), 'utf8')).help;
      const id = Object.keys(help).find(i => i.startsWith(`${app}.msg.`));
      assert.ok(id, `a ${app}.msg.* id in reader/help.json`);
      await page.goto(`${base}help/${id}.html`);
      await at(`${page_}#${id}`);
      await page.locator(`[id="${id}"]`).waitFor();
    });
  await step("a kit message's help id goes on to the Launcher's Messages page", async () => {
    await page.goto(`${base}help/kit.msg.copied.html`);
    await at('user/messages-launcher.html');
    await doc.getByRole('heading', {name: 'Messages of the Launcher', level: 1}).waitFor();
  });
  await context.close();
} finally {
  await browser.close();
  server.close();
}

let size = 0;
for (const f of files) size += fs.statSync(path.join(root, f)).size;
console.log(
  `${files.length} files, ${(size / 1e6).toFixed(1)} MB; ${helpIds} help ids; ${webLinks} links to the web (opened in the browser)`,
);
if (problems.length) {
  for (const p of problems) console.error(`error: ${p}`);
  console.error(`the docs export doesn't read offline: ${problems.length} problem${problems.length > 1 ? 's' : ''}`);
  process.exit(1);
}
console.log('the docs export reads offline');
