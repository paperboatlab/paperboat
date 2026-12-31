// Where Playwright's Chromium is, looked up under the runner's own HOME. server.ts imports this before the share's
// stand-ins, which move HOME to a folder of the run's own (scripts/own-folders.mts).
import {chromium} from '@playwright/test';

export const chromiumPath = chromium.executablePath();
