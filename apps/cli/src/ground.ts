// Is the terminal's background light? The terminal is asked (OSC 11); one that doesn't say may have set COLORFGBG.
// When neither does, it is taken for dark.

const ESC = '\x1b';
const BEL = '\x07';
// the reply: ESC ] 11 ; rgb:RRRR/GGGG/BBBB, ended by BEL or ESC \
const HEX = '([0-9a-f]{1,4})';
const BACKGROUND = new RegExp(`${ESC}\\]11;rgba?:${HEX}/${HEX}/${HEX}[^${BEL}${ESC}]*(?:${BEL}|${ESC}\\\\)`, 'i');
// the reply to "what are you" (DA1), which about every terminal gives: once it is here, no background is coming
const ATTRIBUTES = new RegExp(`${ESC}\\[\\?[0-9;]*c`);
// one of the two begun at the end of what has come so far; no key sends as much of them at once
const BEGUN = new RegExp(`${ESC}(?:\\]1(?:1(?:;[^${BEL}${ESC}]*${ESC}?)?)?|\\[\\?[0-9;]*)$`);

/** What an OSC 11 reply in `data` says; null when there is none. */
export function replied(data: string): boolean | null {
  const rgb = BACKGROUND.exec(data);
  if (!rgb) return null;
  const [r, g, b] = rgb.slice(1).map(h => parseInt(h, 16) / (16 ** h.length - 1));
  return 0.2126 * r + 0.7152 * g + 0.0722 * b > 0.5;
}

/** COLORFGBG is "fg;bg" (rxvt, Konsole, iTerm2), in the sixteen colours: white (7) and the bright ones but grey (8). */
export function fromColorFgBg(value: string | undefined): boolean | null {
  const bg = value?.split(';').at(-1);
  if (!bg || !/^\d+$/.test(bg) || Number(bg) > 15) return null;
  return Number(bg) === 7 || Number(bg) > 8;
}

// A terminal a slow line away (ssh) answers when it likes: from now on the answers still to come are taken out of what is
// read from `stdin`, until the second of the two is in (a terminal answers in order).
function dropLate(stdin: NodeJS.ReadStream): void {
  const read = stdin.read;
  let begun = '';
  stdin.read = (size?: number) => {
    for (;;) {
      const chunk: string | Buffer | null = read.call(stdin, size);
      if (chunk === null) return null;
      let text = (begun + (typeof chunk === 'string' ? chunk : chunk.toString('latin1'))).replace(BACKGROUND, '');
      if (ATTRIBUTES.test(text)) {
        stdin.read = read;
        text = text.replace(ATTRIBUTES, '');
      }
      begun = stdin.read === read ? '' : (BEGUN.exec(text)?.[0] ?? '');
      const rest = text.slice(0, text.length - begun.length);
      if (rest) return typeof chunk === 'string' ? rest : Buffer.from(rest, 'latin1');
    }
  };
}

/**
 * Asks the terminal and waits `ms` at the most. What was typed meanwhile stays for the prompt. When the terminal hasn't
 * answered by then it is left in raw mode, for the program to take on: a late answer is then neither echoed nor read.
 */
export function askTerminal(stdin: NodeJS.ReadStream, stdout: NodeJS.WriteStream, ms = 300): Promise<boolean | null> {
  if (!stdin.isTTY || !stdout.isTTY) return Promise.resolve(null);
  return new Promise(done => {
    let got = '';
    const wasRaw = stdin.isRaw;
    const finish = () => {
      clearTimeout(timer);
      stdin.off('readable', read);
      if (ATTRIBUTES.test(got)) stdin.setRawMode(wasRaw);
      else dropLate(stdin);
      const typed = got.replace(BACKGROUND, '').replace(ATTRIBUTES, '');
      if (typed) stdin.unshift(Buffer.from(typed));
      done(replied(got));
    };
    const read = () => {
      for (let chunk = stdin.read(); chunk !== null; chunk = stdin.read()) got += chunk;
      if (ATTRIBUTES.test(got)) finish();
    };
    const timer = setTimeout(finish, ms);
    stdin.setRawMode(true);
    stdin.on('readable', read);
    stdout.write(`${ESC}]11;?${BEL}${ESC}[c`);
  });
}

export async function lightGround(
  stdin: NodeJS.ReadStream = process.stdin,
  stdout: NodeJS.WriteStream = process.stdout,
  env: NodeJS.ProcessEnv = process.env,
): Promise<boolean> {
  return (await askTerminal(stdin, stdout)) ?? fromColorFgBg(env.COLORFGBG) ?? false;
}
