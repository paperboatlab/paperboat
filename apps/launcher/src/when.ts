// A time as this computer's clock says it: the CLI and the file listings give UTC (ISO 8601).
const two = (n: number) => String(n).padStart(2, '0');
const read = (t: string) => (t.length > 10 && !Number.isNaN(Date.parse(t)) ? new Date(t) : null);

/** 2026-12-23, the day it was here. A bare day, or words that aren't a time, as they are. */
export function localDay(t: string): string {
  const d = read(t);
  return d ? `${d.getFullYear()}-${two(d.getMonth() + 1)}-${two(d.getDate())}` : t.slice(0, 10);
}

/** 2026-12-23 02:41, by this computer's clock. */
export function localMinute(t: string): string {
  const d = read(t);
  return d ? `${localDay(t)} ${two(d.getHours())}:${two(d.getMinutes())}` : t;
}
