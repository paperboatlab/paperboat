// The Console: what Paperboat does on this computer (ConsoleLog), and the registry as a command line, the same
// completion and words as the terminal UI, scoped to the active HubScope (`none` | `local` with PAPERBOAT_ACTIVE_HUB |
// `remote` allowlisted runner, which hears nothing of this computer).

import {useEffect, useMemo, useRef, useState} from 'react';
import {composing, Key} from '@paperboatlab/ui';
import {
  complete,
  consoleEntries,
  findCommand,
  ghost as ghostOf,
  remember,
  splitWords,
  TYPED,
  type Client,
  type Sources,
} from '@paperboat/client/browser';
import {useStore} from '@paperboat/client/react';
import {stopRun} from './act.ts';
import {ConsoleLog} from './ConsoleLog.tsx';
import {useHubScope} from './hubScope.tsx';
import {RemoteGate} from './RemoteGate.tsx';

export function Console({
  client,
  line,
  onLine,
  onOpenHubs,
}: {
  client: Client;
  line: string | null;
  onLine: (l: string | null) => void;
  onOpenHubs?: () => void;
}) {
  const {scope, scopeKey, connectivity, localClient} = useHubScope();
  const isRemote = scope.kind === 'remote';
  const state = useStore(client, s => s);
  const lines = useStore(localClient, s => s.console);
  const stream = useStore(localClient, s => s.consoleStream);
  const since = useStore(localClient, s => s.consoleCleared);
  const [text, setText] = useState('');
  const [history, setHistory] = useState<string[]>([]);
  const [hi, setHi] = useState(-1);
  const [pick, setPick] = useState(0);
  const input = useRef<HTMLInputElement>(null);

  useEffect(() => setPick(0), [scopeKey]);
  // this computer's lines, the ones paperboatd kept first; none for a hub on a server
  useEffect(() => (isRemote ? undefined : localClient.followConsole()), [localClient, isRemote]);
  const entries = useMemo(
    () => consoleEntries(isRemote ? [] : lines, state.jobs, {stream, since}),
    [isRemote, lines, state.jobs, stream, since],
  );

  useEffect(() => {
    if (line !== null) setText(line), onLine(null);
    input.current?.focus();
  }, [line, onLine]);
  // the chosen completion stays in view where the window is too low for the whole list
  const list = useRef<HTMLUListElement>(null);
  useEffect(() => {
    list.current?.querySelector('[aria-selected="true"]')?.scrollIntoView({block: 'nearest'});
  }, [pick, text]);

  if (isRemote && connectivity !== 'available') {
    return <RemoteGate pageLabel="Console" onOpenHubs={onOpenHubs} />;
  }

  const commands = state.commands.filter(c => !c.tui);
  const sources: Sources = {
    commands,
    args: {
      app: state.apps.map(a => ({value: a.name, detail: a.installed ? 'installed' : 'available'})),
      session: state.sessions.map(s => ({value: s.id, detail: s.url})),
      runtime: (state.runtimes?.runtimes ?? []).map(r => ({value: r.name, detail: r.version})),
      instance: state.instances.map(l => ({value: l.id, detail: `${l.runtime} ${l.state}`})),
      kernel: state.instances.filter(l => l.mode === 'session').map(l => ({value: l.id, detail: l.runtime})),
      ...(scope.kind === 'local' ? {hub: [{value: scope.hub.path, detail: `${scope.hub.name} · active`}]} : {}),
    },
  };
  const {candidates, from} = text ? complete(text, sources) : {candidates: [], from: 0};
  const menu = candidates.slice(0, 8);
  const at = Math.min(pick, Math.max(0, menu.length - 1));
  const fill = (v: string) => {
    const c = commands.find(x => x.name === v);
    return text.slice(0, from) + v + (c && !c.args ? '' : ' ');
  };
  const top = menu[at] && fill(menu[at].value);
  const ghost = top?.startsWith(text) ? top.slice(text.length).trimEnd() : ghostOf(text, history, sources);

  async function run(l: string) {
    const t = l.trim();
    if (!t) return;
    setHistory(h => remember(h, t));
    setHi(-1);
    setText('');
    if (t === 'clear') return localClient.clearConsole();
    await client.run(t, {text: true, tag: `${TYPED}${Date.now().toString(36)}-${Math.random().toString(36).slice(2, 8)}`});
  }

  function onKey(e: React.KeyboardEvent) {
    if (composing(e)) return;
    if (e.key === 'Enter') {
      e.preventDefault();
      const f = top;
      const cmd = findCommand(commands, splitWords(text));
      if (f && f.trim() !== text.trim() && !cmd) return setText(f);
      return void run(text);
    }
    if ((e.key === 'Tab' || (e.key === 'ArrowRight' && input.current?.selectionStart === text.length)) && (top || ghost)) {
      e.preventDefault();
      return setText(top ?? text + ghost);
    }
    if (e.key === 'ArrowDown' || e.key === 'ArrowUp') {
      e.preventDefault();
      if (menu.length > 1 && text) return setPick((at + (e.key === 'ArrowDown' ? 1 : menu.length - 1)) % menu.length);
      const n = e.key === 'ArrowUp' ? Math.min(history.length - 1, hi + 1) : Math.max(-1, hi - 1);
      setHi(n);
      return setText(n < 0 ? '' : history[history.length - 1 - n]);
    }
    if (e.key === 'Escape') setText('');
    // Ctrl C ends the run going on here, as in a terminal; with text selected it copies
    if (e.ctrlKey && e.key === 'c' && !String(getSelection()) && input.current?.selectionStart === input.current?.selectionEnd) {
      const job = state.jobs.findLast(j => j.tag?.startsWith(TYPED) && j.state === 'running' && /^run\s/.test(j.line));
      if (job) e.preventDefault(), void stopRun(client, splitWords(job.line).slice(1).join(' '));
    }
  }

  return (
    <div className="bay">
      <section className="panel page console" aria-label="Console">
        {isRemote && (
          <div className="phead">
            <span className="count">Only commands that read work here</span>
          </div>
        )}
        <ConsoleLog
          entries={entries}
          about={isRemote ? undefined : 'Here is what Paperboat does on this computer, started here, by an app or in a terminal.'}
          hint={
            isRemote
              ? 'Try app list, station list, package status, hub show… Tab completes, ↑ history.'
              : 'Type a command: app list, runtime ps, help… Tab completes, ↑ history.'
          }
        />
        <div className="console-prompt">
          <span className="caret">›</span>
          <label className="well">
            <input
              ref={input}
              value={text}
              spellCheck={false}
              aria-label="Command"
              onChange={e => (setText(e.target.value), setPick(0))}
              onKeyDown={onKey}
            />
            <span className="ghost" aria-hidden>
              <span>{text}</span>
              {ghost}
            </span>
          </label>
          <Key size="sm" kind="primary" onClick={() => void run(text)} disabled={!text.trim()}>
            Run
          </Key>
          {text && menu.length > 0 && (
            <ul ref={list} className="menu complete" role="listbox">
              {menu.map((c, i) => (
                <li
                  key={c.value}
                  role="option"
                  aria-selected={i === at}
                  className="menu-item"
                  onMouseDown={e => (e.preventDefault(), setText(fill(c.value)), input.current?.focus())}
                >
                  <b>{c.value}</b>
                  <span className="muted">{c.detail}</span>
                </li>
              ))}
            </ul>
          )}
        </div>
      </section>
    </div>
  );
}
