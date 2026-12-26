// The terminal's palette: the screen roles, the accents and the mark's greys from @paperboatlab/ui
// tokens.css, nothing else (agent-docs/rebrand/apps/cli). The kit's React-free @paperboatlab/ui/palette
// gives the dark theme's, for a dark terminal; a light one takes the light theme's (ground.ts). Red only
// for failed.

import {GLYPH_FRAME_MS, glyphFrame} from '@paperboatlab/ui/glyphs';
import {TERMINAL, TERMINAL_ACCENTS} from '@paperboatlab/ui/palette';
import {existsSync} from 'node:fs';
import {homedir} from 'node:os';
import {join} from 'node:path';

/** The light theme's values of the kit's TERMINAL roles and accents; test/ground.test.tsx holds each to tokens.css. */
export const LIGHT: typeof TERMINAL = {
  text: '#161616', // --text
  muted: '#4f4f4a', // --text-muted
  screen: '#f2f2ef', // --surface-raised: the cursor's text
  line: '#9d9d97', // --line-strong
  band: '#dcdcd8', // --surface-ground
  danger: '#b42318', // --danger-text
  shade: '#9d9d97', // --grey-500
};
/** Each app's `--accent-text` in the light theme. */
export const LIGHT_ACCENTS: Record<keyof typeof TERMINAL_ACCENTS, string> = {
  paperboat: '#38383d',
  simplicial: '#8b4b31',
  articula: '#436099',
  julix: '#675492',
  malachite: '#396759',
};

const colours = (t: typeof TERMINAL, a: Record<keyof typeof TERMINAL_ACCENTS, string>) => ({
  fg: t.text,
  screen: t.screen, // the cursor's text
  mu: t.muted,
  ln: t.line, // box lines
  selbg: t.band, // the chosen row's band
  p: a.paperboat,
  bad: t.danger,
  sail: t.text, // the mark: big sail
  shade: t.shade, // small sail and hull
});

export const C = colours(TERMINAL, TERMINAL_ACCENTS);
let accents: Record<string, string> = TERMINAL_ACCENTS;

/** Before the first frame: the colours for a terminal with a light background, or a dark one. */
export function setGround(light: boolean) {
  accents = light ? LIGHT_ACCENTS : TERMINAL_ACCENTS;
  Object.assign(C, colours(light ? LIGHT : TERMINAL, light ? LIGHT_ACCENTS : TERMINAL_ACCENTS));
}

/** An app's accent; the platform's for anything else. */
export const accent = (app?: string) => (app && accents[app]) || C.p;

// The spinner: the blintz turn as Paperboat Glyphs U+E000–E007, 120 ms a frame, one cell drawn two
// wide over the space after it. Where the font can't show, ■ ◩ ◪ ◆ ◈ turns instead (the kit's glyphs).
export const FRAME_MS = GLYPH_FRAME_MS;

/** Glyphs only where the terminal maps a fallback font and the font is installed; PAPERBOAT_GLYPHS=0|1 decides. */
export function useGlyphs(env: NodeJS.ProcessEnv = process.env): boolean {
  if (env.PAPERBOAT_GLYPHS) return env.PAPERBOAT_GLYPHS !== '0';
  const term = env.KITTY_WINDOW_ID || env.WT_SESSION || /^(WezTerm|ghostty)$/i.test(env.TERM_PROGRAM ?? '');
  const dirs = [
    join(homedir(), '.local/share/fonts'),
    join(homedir(), 'Library/Fonts'),
    '/usr/share/fonts/paperboat',
    '/usr/local/share/fonts',
  ];
  return Boolean(term) && dirs.some(d => existsSync(join(d, 'paperboat-glyphs.ttf')));
}

export const spinner = glyphFrame;
