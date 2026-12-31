// presence.mjs <dir> <port>: Tomas has Julix open in a browser with no window, until it is stopped
import {readFileSync} from 'node:fs';
import {createRequire} from 'node:module';

const [dir, port] = process.argv.slice(2);
const {chromium} = createRequire(`${process.env.PBD_ENV}/shots/package.json`)('playwright-core');
const host = 'furuta-lab.tail1234.ts.net';
const {hub, tomas} = JSON.parse(readFileSync(`${dir}/cookies.json`));
const browser = await chromium.launch({
  executablePath: process.env.SHOTS_CHROME,
  args: [`--host-resolver-rules=MAP ${host} 127.0.0.1:${port}`, '--ignore-certificate-errors'],
});
const context = await browser.newContext({ignoreHTTPSErrors: true});
const [name, value] = tomas.split('=');
await context.addCookies([{name, value, domain: host, path: `/h/${hub}/`, secure: true, httpOnly: true}]);
const page = await context.newPage();
await page.goto(`https://${host}/h/${hub}/julix/`);
