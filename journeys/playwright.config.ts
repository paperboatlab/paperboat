// One project per app (`--project julix`); `together` needs Simplicial, Julix and Malachite (a .md clicked in Julix morphs the window into it), `launcher` only paperboat.
import {chromium, defineConfig} from '@playwright/test';

// The browser of the server journey's other computer, looked up here, before a spec is loaded: loading server.spec.ts
// moves HOME (the share's stand-ins), in the runner too, and its worker starts from there.
process.env.JOURNEYS_CHROMIUM ||= chromium.executablePath();

const app = (name: string, ...more: string[]) => ({name, testMatch: [`all.spec.ts`, 'hub.spec.ts', ...more], metadata: {app: name}});
export default defineConfig({
  testDir: '.',
  globalSetup: './setup.ts',
  timeout: 180_000,
  expect: {timeout: 30_000},
  workers: 1,
  retries: 0,
  reporter: [['list'], ['html', {open: 'never', outputFolder: 'report'}]],
  outputDir: 'test-results',
  use: {trace: 'retain-on-failure'},
  projects: [
    app('simplicial', 'packages.spec.ts', 'sessions.spec.ts'),
    app('julix', 'keys.spec.ts', 'julix.spec.ts', 'board.spec.ts', 'sessions.spec.ts'),
    app('malachite', 'keys.spec.ts', 'malachite.spec.ts', 'sessions.spec.ts'),
    app('articula', 'keys.spec.ts', 'articula.spec.ts', 'sessions.spec.ts'),
    {name: 'together', testMatch: ['together.spec.ts', 'series.spec.ts']},
    {name: 'launcher', testMatch: 'launcher.spec.ts'},
    {name: 'server', testMatch: 'server.spec.ts'},
  ],
});
