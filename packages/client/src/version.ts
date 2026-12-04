// The one version rule (pb#253): whether a version is in a range. The same rule as the C++ fits()
// (paperboat/version.hpp) and Simplicial's .pss toolkit check (simplicial#237); tests/data/fits.json holds the cases
// both pass. One grammar, written the same way here and in src/lib/version.cpp:
//   range      := sep* (part (sep* "," sep* part)*)? sep*        (nothing but separators: any version)
//   part       := constraint (sep+ constraint)*                  (every constraint must fit)
//   constraint := "*" | op? sep* version
//   op         := ">=" | "<=" | "^" | "<" | "="
//   version    := "v"? num "." num "." num (("-" | "+") [0-9A-Za-z.-]+)?   (the suffix is read and ignored)
//   num        := 1 to 9 ASCII digits;  sep := space | tab
// A version to test (fits' first argument) is read by its first three numbers: what follows them is ignored.
// ^1.2.3 is 1.2.3 or newer with the same major (0.x is not locked to its minor, unlike npm). No range, or a version
// that isn't one (dev, a checkout), fits; a range it can't read fits nothing.

type Version = [number, number, number];
type Constraint = {op: string; v: Version};

const sep = (c: string | undefined) => c === ' ' || c === '\t';
const digit = (c: string | undefined) => c !== undefined && c >= '0' && c <= '9';
const suffixChar = (c: string | undefined) => c !== undefined && /^[0-9A-Za-z.-]$/.test(c);

// Reads "v"? num.num.num at s[i]; returns the version and where it ended, or null.
function readNumbers(s: string, i: number): {v: Version; end: number} | null {
  if (s[i] === 'v') i++;
  const v: Version = [0, 0, 0];
  for (let k = 0; k < 3; k++) {
    if (k > 0) {
      if (s[i] !== '.') return null;
      i++;
    }
    let n = 0, x = 0;
    while (digit(s[i + n])) {
      if (++n > 9) return null;
      x = x * 10 + (s.charCodeAt(i + n - 1) - 48);
    }
    if (n === 0) return null;
    v[k] = x;
    i += n;
  }
  return {v, end: i};
}

function readVersion(s: string): Version | null {
  let i = 0;
  while (sep(s[i])) i++;
  const r = readNumbers(s, i);
  if (!r || digit(s[r.end])) return null; // a tenth digit: not a version
  return r.v;
}

function readStrict(s: string, i: number): {v: Version; end: number} | null {
  const r = readNumbers(s, i);
  if (!r) return null;
  let end = r.end;
  if (s[end] === '-' || s[end] === '+') {
    let n = 1;
    while (suffixChar(s[end + n])) n++;
    if (n === 1) return null;
    end += n;
  }
  if (end < s.length && !sep(s[end]) && s[end] !== ',') return null;
  return {v: r.v, end};
}

function readRange(s: string): Constraint[] | null {
  const out: Constraint[] = [];
  let i = 0;
  const skip = () => {
    while (sep(s[i])) i++;
  };
  skip();
  if (i >= s.length) return out;
  let need = true; // at the start, or after a comma: a constraint must come
  for (;;) {
    skip();
    if (i >= s.length) return need ? null : out;
    if (s[i] === ',') {
      if (need) return null;
      i++;
      need = true;
      continue;
    }
    if (s[i] === '*') {
      i++;
      if (i < s.length && !sep(s[i]) && s[i] !== ',') return null;
      out.push({op: '*', v: [0, 0, 0]});
    } else {
      let op = '=';
      for (const o of ['>=', '<=', '^', '<', '='])
        if (s.startsWith(o, i)) {
          op = o;
          i += o.length;
          break;
        }
      skip();
      const r = readStrict(s, i);
      if (!r) return null;
      out.push({op, v: r.v});
      i = r.end;
    }
    need = false;
  }
}

const cmp = (a: Version, b: Version) => a[0] - b[0] || a[1] - b[1] || a[2] - b[2];

/** Whether `version` is in `range` (see the rule above). */
export function fits(version: string | undefined, range: string | undefined): boolean {
  const parts = readRange(range ?? '');
  if (parts && parts.length === 0) return true; // no range
  const have = readVersion(version ?? '');
  if (!have) return true; // dev, a checkout: as the .pss check does, before the range is read
  if (!parts) return false;
  return parts.every(({op, v}) => {
    const c = cmp(have, v);
    return op === '*' ? true : op === '^' ? have[0] === v[0] && c >= 0 : op === '>=' ? c >= 0 : op === '<=' ? c <= 0 : op === '<' ? c < 0 : c === 0;
  });
}

/** Whether fits() can read `range` (the empty range is any version). */
export const validRange = (range: string): boolean => readRange(range) !== null;
