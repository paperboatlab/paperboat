// share-guest.mjs <address> <code> <name>: somebody in a shared hub with the note arm-motor open, in a browser with no
// window, until killed or for ten minutes
import {createRequire} from 'node:module';

const {chromium} = createRequire(`${process.env.PBD_ENV}/shots/package.json`)('playwright-core');
const [url, code, name] = process.argv.slice(2);
const browser = await chromium.launch({executablePath: process.env.SHOTS_CHROME});
const page = await browser.newPage({viewport: {width: 1440, height: 900}});
await page.goto(url);
await page.getByLabel('Code').fill(code);
await page.getByLabel('Your name').fill(name);
await page.getByRole('button', {name: 'Continue'}).click();
// the hub's own page first: Malachite's card is the first
await page
  .getByRole('button', {name: 'Open'})
  .or(page.getByRole('link', {name: 'Open'}))
  .first()
  .click();
await page.getByText('arm-motor.md', {exact: true}).first().click();
console.log('in');
await page.waitForTimeout(600_000);
await browser.close();
