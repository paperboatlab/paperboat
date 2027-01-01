// Closing an app's window while its page has unsaved work (paperboat#698): the Launcher asks, naming the files, with
// Save, Don't save and Cancel, as the apps' own "Save changes?" does. The page says its files by name, which is text,
// and saves them when asked (window.paperboatWindow.unsaved, window-preload.ts). It draws nothing of the question
// (src/CloseQuestion.tsx, over the window) and can't keep the window: Don't save closes it whatever the page does, and
// a save is waited for only so long. A page that names no file (an older app, or nothing unsaved) is asked about as
// before (main.ts).

/** What the question shows. */
export interface Question {
  files: string[];
  /** Closing the window also stops something running. */
  running?: boolean;
  /** Save was chosen: the page is saving. */
  saving?: boolean;
  /** Why the last Save didn't. */
  why?: string;
}
export type Answer = 'save' | 'discard' | 'cancel';

/** A page's word as one line of text, never longer than `most` characters. */
function line(v: unknown, most: number) {
  const all = Array.from(
    String(v)
      .slice(0, most * 2 + 2) // a character can be two units: enough to see that it was longer
      .replace(/[\p{Cc}\u2028\u2029]+/gu, ' ')
      .trim(),
  );
  return all.length > most ? `${all.slice(0, most - 1).join('')}…` : all.join('');
}
/** The names a page sent: text, each on one line, no more than a thousand. */
export const readFiles = (v: unknown): string[] =>
  Array.isArray(v) ? v.slice(0, 1000).flatMap(x => (typeof x === 'string' && line(x, 200) ? [line(x, 200)] : [])) : [];
export const readWhy = (v: unknown) => line(v, 300) || 'the app gave no reason';

export interface Window {
  webContents: {id: number};
  close(): void;
  destroy(): void;
  isDestroyed(): boolean;
  once(event: 'closed', fn: () => void): unknown;
}

export interface Launcher<W extends Window> {
  /** Puts the question's page over the window; `gone` once, if that page goes by itself: whether it had drawn. */
  open(w: W, gone: (drawn: boolean) => void): void;
  /** The question changed: its page hears it. */
  say(w: W, q: Question): void;
  /** The question's page goes. */
  close(w: W): void;
  /** Asks the window's page to save its files; its answer comes to `saved` with this `n`. */
  save(w: W, n: number): void;
  /** Cancel: the window stays. */
  stays(w: W): void;
  /** A quit was asked for and nothing has turned it down since; `quit` asks again. */
  quitting(): boolean;
  quit(): void;
}

/** How long a save is waited for, then the list of files to empty once it says it saved, then the window to close once
 *  its work is given up. */
export const WAITS = {save: 30_000, list: 2000, close: 3000};

interface Asked<W> {
  w: W;
  q: Question;
  save?: {n: number; said: boolean; timer: ReturnType<typeof setTimeout>};
}

/** The app windows' unsaved files and questions, by their WebContents id. */
export function closeQuestions<W extends Window>(x: Launcher<W>, wait = WAITS) {
  const files = new Map<number, string[]>();
  const running = new Set<number>();
  const asked = new Map<number, Asked<W>>();
  const given = new Set<number>(); // the person gave the work up: the page holds nothing back
  const undrawn = new Set<number>(); // the question couldn't be drawn: asked about as before
  let saves = 0;

  function say(a: Asked<W>, q: Question) {
    a.q = q;
    x.say(a.w, q);
  }
  function end(id: number) {
    const a = asked.get(id);
    if (!a) return;
    clearTimeout(a.save?.timer);
    asked.delete(id);
    x.close(a.w);
  }
  /** The window goes: saved, or (`discard`) given up, and then whatever its page does. If the question already asked
   *  about stopping what runs, let the close through without a second prompt. */
  function leave(id: number, discard: boolean, stopsRun = false) {
    const {w} = asked.get(id)!;
    end(id);
    if (discard || stopsRun) given.add(id);
    if (discard) {
      const late = setTimeout(() => w.isDestroyed() || w.destroy(), wait.close); // a page that hangs
      w.once('closed', () => clearTimeout(late));
    }
    w.once('closed', () => x.quitting() && x.quit()); // the quit this close was part of
    w.close();
  }
  function failed(id: number, n: number, why: string) {
    const a = asked.get(id);
    if (a?.save?.n !== n) return;
    clearTimeout(a.save.timer);
    a.save = undefined;
    say(a, {files: files.get(id) ?? a.q.files, ...(running.has(id) ? {running: true} : {}), why});
  }

  return {
    /** The page's unsaved files, and whether closing this window also stops something running, as they are now. */
    declare(id: number, names: string[], isRunning = false) {
      if (names.length) files.set(id, names);
      else files.delete(id);
      if (isRunning) running.add(id);
      else running.delete(id);
      const a = asked.get(id);
      if (!a) return;
      if (names.length) {
        const next: Question = {...a.q, files: names};
        if (isRunning) next.running = true;
        else delete next.running;
        say(a, next);
      } else if (a.save?.said) leave(id, false, !!a.q.running || isRunning);
    },
    /** A close of the window: true when it waits for the question's answer. */
    hold(w: W) {
      const id = w.webContents.id;
      if (asked.has(id)) return true; // one that comes while it asks is ignored (#711)
      const names = files.get(id);
      if (!names || given.has(id) || undrawn.has(id)) return false;
      asked.set(id, {w, q: {files: names, ...(running.has(id) ? {running: true} : {})}});
      x.open(w, drawn => {
        if (!asked.has(id)) return;
        end(id);
        if (drawn) return x.stays(w);
        undrawn.add(id); // never a window nobody can close
        w.close();
      });
      return true;
    },
    asking: (id: number) => asked.has(id),
    /** The work was given up: the page's beforeunload is not to keep the window. */
    givenUp: (id: number) => given.has(id),
    question: (id: number) => asked.get(id)?.q,
    answer(id: number, answer: Answer) {
      const a = asked.get(id);
      if (!a) return;
      if (answer === 'cancel') {
        end(id);
        x.stays(a.w);
      } else if (a.q.saving)
        return; // only Cancel while it saves
      else if (answer === 'discard') leave(id, true);
      else {
        const n = ++saves;
        say(a, {files: a.q.files, ...(a.q.running ? {running: true} : {}), saving: true});
        a.save = {n, said: false, timer: setTimeout(() => failed(id, n, `no answer after ${wait.save / 1000} seconds`), wait.save)};
        x.save(a.w, n);
      }
    },
    /** The page's answer to a save: saved, or `why` not. */
    saved(id: number, n: number, why?: string) {
      const a = asked.get(id);
      if (a?.save?.n !== n) return;
      if (why !== undefined) return failed(id, n, why);
      a.save.said = true;
      if (!files.has(id)) return leave(id, false, !!a.q.running || running.has(id));
      // the page takes its list back once it has drawn what was saved
      clearTimeout(a.save.timer);
      a.save.timer = setTimeout(() => failed(id, n, 'not everything was saved'), wait.list);
    },
    /** Another page in the window, or none: what the one before said goes with it. */
    forget(id: number) {
      end(id);
      for (const set of [files, running, given, undrawn]) set.delete(id);
    },
  };
}
