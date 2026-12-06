// The terminal's palette: the screen roles, the dark-theme accents and the mark's greys from
// @paperboatlab/ui tokens.css, nothing else (agent-docs/rebrand/apps/cli), as the kit's React-free
// @paperboatlab/ui/palette and /glyphs give them. Red only for failed.

import {GLYPH_FRAME_MS, glyphFrame} from '@paperboatlab/ui/glyphs';
import {TERMINAL, TERMINAL_ACCENTS} from '@paperboatlab/ui/palette';
import {existsSync} from 'node:fs';
import {homedir} from 'node:os';
import {join} from 'node:path';

export const C = {
  fg: TERMINAL.text, // --text-on-screen
  screen: TERMINAL.screen, // --surface-screen: the cursor's text
  mu: TERMINAL.muted, // --text-on-screen-muted
  ln: TERMINAL.line, // --night-500: box lines
  selbg: TERMINAL.band, // --night-50: the chosen row's band
  p: TERMINAL_ACCENTS.paperboat, // --slate-300: Paperboat
  bad: TERMINAL.danger, // --danger-on-screen
  sail: TERMINAL.text, // the mark: big sail
  shade: TERMINAL.shade, // --grey-500: small sail and hull
};

/** An app's accent (dark theme); the platform's for anything else. */
const ACCENT: Record<string, string> = TERMINAL_ACCENTS;
export const accent = (app?: string) => (app && ACCENT[app]) || C.p;

// The spinner: the blintz turn as Paperboat Glyphs U+E000–E007, 120 ms a frame, one cell drawn two
// wide over the space after it. Where the font can't show, ■ ◩ ◪ ◆ ◈ turns instead (the kit's glyphs).
export const FRAME_MS = GLYPH_FRAME_MS;

/** Glyphs only where the terminal maps a fallback font and the font is installed; PAPERBOAT_GLYPHS=0|1 decides. */
export function useGlyphs(env: NodeJS.ProcessEnv = process.env): boolean {
  if (env.PAPERBOAT_GLYPHS) return env.PAPERBOAT_GLYPHS !== '0';
  const term = env.KITTY_WINDOW_ID || env.WT_SESSION || /^(WezTerm|ghostty)$/i.test(env.TERM_PROGRAM ?? '');
  const dirs = [join(homedir(), '.local/share/fonts'), join(homedir(), 'Library/Fonts'), '/usr/share/fonts/paperboat', '/usr/local/share/fonts'];
  return Boolean(term) && dirs.some(d => existsSync(join(d, 'paperboat-glyphs.ttf')));
}

export const spinner = glyphFrame;
