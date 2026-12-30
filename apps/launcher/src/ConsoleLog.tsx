// What the Console shows: what Paperboat does on this computer, whoever started it, and what was typed here, as in a
// terminal. It follows while it is at its bottom; scrolled up it stays where it is and says that there is more below.
// A screen reader isn't read the lines as they come (a download changes one many times a second), only how commands end.

import {memo, useEffect, useLayoutEffect, useRef, useState, type ReactNode} from 'react';
import {Key, Spinner} from '@paperboatlab/ui';
import type {ConsoleEntry} from '@paperboat/client/browser';

const time = (at: number) => new Date(at).toLocaleTimeString('en-GB', {hour12: false});
const whoName = (who: string) => (who === 'you' || who === 'terminal' ? who : who.charAt(0).toUpperCase() + who.slice(1));
const endWords = (e: ConsoleEntry) => (e.end ? `${e.end.failed ? '✗' : '✓'} ${e.end.text}` : '');

const Entry = memo(function Entry({e}: {e: ConsoleEntry}) {
  const rows: {key: string; kind: string; text: ReactNode}[] = [];
  if (e.command)
    rows.push({
      key: 'cmd',
      kind: 'cmd',
      text: (
        <>
          <span aria-hidden>› </span>
          {e.command}
        </>
      ),
    });
  // what others printed is detail; what was typed here is what was asked for
  const plain = e.who === 'you' ? 'out' : 'd';
  for (const l of e.output) rows.push({key: l.key, kind: l.progress && e.running ? 'live' : plain, text: l.text});
  // a progress line says it runs; else a spinner does
  if (e.running && !e.output.at(-1)?.progress)
    rows.push({
      key: 'run',
      kind: 'd',
      text: (
        <>
          <Spinner size={12} /> working…
        </>
      ),
    });
  if (e.end)
    rows.push({
      key: 'end',
      kind: e.end.failed ? 'bad' : 'ok',
      text: endWords(e) + (e.app ? `\n  app install ${e.app} adds it` : ''),
    });
  return (
    <div className={e.who === 'you' ? 'entry mine' : 'entry'}>
      {rows.map((r, i) => (
        <div className="row" key={r.key}>
          {i === 0 ? <time dateTime={new Date(e.at).toISOString()}>{time(e.at)}</time> : <span />}
          <span className="who">{i === 0 ? whoName(e.who) : ''}</span>
          <span className={r.kind}>{r.text}</span>
        </div>
      ))}
    </div>
  );
});

/** Entries are made again on every batch of lines: one draws again only when what it shows changed. */
function same(a: ConsoleEntry, b: ConsoleEntry) {
  return (
    a.at === b.at &&
    a.who === b.who &&
    a.command === b.command &&
    a.running === b.running &&
    a.app === b.app &&
    a.end?.text === b.end?.text &&
    a.end?.failed === b.end?.failed &&
    a.output.length === b.output.length &&
    a.output.every((l, i) => l.key === b.output[i].key && l.text === b.output[i].text && l.progress === b.output[i].progress)
  );
}

export function ConsoleLog({entries, about, hint}: {entries: ConsoleEntry[]; about?: string; hint: string}) {
  const box = useRef<HTMLDivElement>(null);
  const atEnd = useRef(true);
  const [below, setBelow] = useState(false);
  const kept = useRef(new Map<string, ConsoleEntry>());
  const shown = entries.map(e => {
    const was = kept.current.get(e.key);
    return was && same(was, e) ? was : e;
  });
  kept.current = new Map(shown.map(e => [e.key, e]));

  const toEnd = () => {
    const b = box.current!;
    b.scrollTop = b.scrollHeight;
    atEnd.current = true;
    setBelow(false);
  };
  // what was typed here is followed, wherever the Console was scrolled to
  const typed = shown.findLast(e => e.who === 'you')?.key;
  useLayoutEffect(() => {
    if (typed) toEnd();
  }, [typed]);
  const last = shown.map(e => `${e.key}:${e.output.length}:${e.output.at(-1)?.text}:${e.running}:${e.end?.text}`).join('|');
  useLayoutEffect(() => {
    if (atEnd.current) toEnd();
    else setBelow(true);
  }, [last]);
  // a window made lower or higher keeps the bottom in view
  useEffect(() => {
    const seen = new ResizeObserver(() => atEnd.current && toEnd());
    seen.observe(box.current!);
    return () => seen.disconnect();
  }, []);

  // said once: how each command ends that wasn't over when the Console opened
  const opened = useRef(Date.now());
  const running = useRef(new Set<string>());
  const said = useRef(new Set<string>());
  const [news, setNews] = useState('');
  useEffect(() => {
    const now: string[] = [];
    for (const e of shown) {
      if (e.running) running.current.add(e.key);
      else if (e.end && !said.current.has(e.key) && (running.current.has(e.key) || e.at > opened.current)) {
        said.current.add(e.key);
        now.push(`${e.command}: ${endWords(e)}`);
      }
    }
    if (now.length) setNews(now.join('. '));
  }, [last]);

  return (
    <div className="console-log">
      <div
        ref={box}
        className="scroll screen transcript"
        role="log"
        aria-live="off"
        aria-label="What Paperboat does"
        onScroll={() => {
          const b = box.current!;
          atEnd.current = b.scrollHeight - b.scrollTop - b.clientHeight < 8;
          if (atEnd.current) setBelow(false);
        }}
      >
        {shown.length === 0 && (
          <div className="d">
            {about && <div>{about}</div>}
            <div>{hint}</div>
          </div>
        )}
        {shown.map(e => (
          <Entry key={e.key} e={e} />
        ))}
      </div>
      {below && (
        <Key size="sm" className="more-below" onClick={toEnd}>
          More below ↓
        </Key>
      )}
      <div className="pb-said" role="status">
        {news}
      </div>
    </div>
  );
}
