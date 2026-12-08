// The Launcher's message catalogue (the kit's MessageSpec, paperboat-ui docs/export.md): every toast it shows, once,
// with what it means and what to do. The page takes its words from here (`toast(id, values)`, docs.ts); the docs'
// Messages page reads docs/export/launcher/messages.json. A command's own words (the CLI's, paperboatd's) are
// a value here: the platform's catalogue (app "paperboat") is the CLI's and paperboatd's. Make a package says the
// kit's messages (kit.msg.package-*), as the apps do.
import type { MessageSpec } from "@paperboatlab/ui";

const msg = <const T extends readonly MessageSpec[]>(list: T) => list;

export const MESSAGES = msg([
  // ── a command run from a key ──
  { id: "launcher.msg.command-running", level: "info", from: "page", title: "{title}", detail: "paperboat {line}",
    params: { title: "what the key does, in its words", line: "the command line it runs" },
    meaning: "The Launcher runs the command line, as the terminal would.", fix: "Nothing to do; the toast says how it ended." },
  { id: "launcher.msg.command-done", level: "done", from: "page", title: "{title}", detail: "{said}",
    params: { title: "what the key did", said: "what the command said, or \"done\"" },
    meaning: "The command ran to its end.", fix: "Nothing to do." },
  { id: "launcher.msg.command-failed", level: "error", from: "page", title: "{title}: failed", detail: "{error}",
    params: { title: "what the key did", error: "why, in the CLI's words" },
    meaning: "The command line failed; nothing it would have changed is half done (paperboat refuses before it changes anything).",
    fix: "Read the reason; Details (when the toast has it) shows all the CLI said. The Console runs the same line, to try again or change it." },

  // ── paperboatd ──
  { id: "launcher.msg.daemon-silent", level: "error", from: "page", title: "paperboatd does not answer", detail: "{error}",
    params: { error: "what the CLI said when it asked" },
    meaning: "The Launcher can't reach paperboatd, the service that runs the runtimes; the lists stop updating.",
    fix: "Wait a moment (it restarts on its own after an update); else run paperboat daemon status in a terminal. The toast turns done when it answers again." },
  { id: "launcher.msg.daemon-back", level: "done", from: "page", title: "paperboatd answers again",
    meaning: "paperboatd is back, and the lists follow it again.", fix: "Nothing to do." },

  // ── apps ──
  { id: "launcher.msg.app-starting", level: "info", from: "page", title: "Starting {app}", params: { app: "the app" },
    meaning: "The app is starting on its Start page.", fix: "Nothing to do; its window opens when it is up." },
  { id: "launcher.msg.app-started", level: "done", from: "page", title: "{app} started", detail: "{url}", params: { app: "the app", url: "where it is served" },
    meaning: "The app runs and its window is open.", fix: "Nothing to do." },
  { id: "launcher.msg.app-not-started", level: "error", from: "page", title: "{app} did not start", detail: "{error}", params: { app: "the app", error: "why, in the CLI's words" },
    meaning: "The app's server didn't start.", fix: "Read the reason; Logs on its card show the app's last lines." },
  { id: "launcher.msg.session-not-opened", level: "error", from: "page", title: "{session} did not open", detail: "{error}", params: { session: "the session", error: "why" },
    meaning: "The app's window on that folder or hub didn't open again.", fix: "Read the reason; the folder may be gone. Start the app and open it from there." },
  { id: "launcher.msg.no-logs", level: "error", from: "page", title: "No logs", detail: "{error}", params: { error: "why" },
    meaning: "The session's log couldn't be read: it has ended, or wrote none.", fix: "Start the app again to make a new log." },

  // ── updates ──
  { id: "launcher.msg.update-checking", level: "info", from: "page", title: "Checking for updates",
    meaning: "The Launcher asks GitHub for the newest release on your channel.", fix: "Nothing to do." },
  { id: "launcher.msg.update-check-failed", level: "error", from: "page", title: "Could not check for updates", detail: "{error}", params: { error: "why" },
    meaning: "The releases couldn't be read: no network, or GitHub's limit for this address.", fix: "Try again later." },
  { id: "launcher.msg.update-dev", level: "done", from: "page", title: "The dev channel builds from main", detail: "update your checkout",
    meaning: "On the dev channel Paperboat is built from a checkout, not installed from a release.", fix: "Pull and build the checkout; or pick Release or Beta in Settings › Launcher." },
  { id: "launcher.msg.update-none-yet", level: "done", from: "page", title: "No releases on the {channel} channel yet", detail: "you have {version}",
    params: { channel: "the update channel", version: "the version you have" },
    meaning: "The channel has no release yet.", fix: "Nothing to do, or pick another channel in Settings › Launcher." },
  { id: "launcher.msg.up-to-date", level: "done", from: "page", title: "Paperboat is up to date", detail: "{version} · {channel} channel",
    params: { version: "the version you have", channel: "the update channel" }, meaning: "You have the newest release of your channel.", fix: "Nothing to do." },
  { id: "launcher.msg.update-out", level: "done", from: "page", title: "Paperboat {newest} is out", detail: "you have {version} · {channel} channel",
    params: { newest: "the new version", version: "the version you have", channel: "the update channel" },
    meaning: "A newer release is out on your channel.", fix: "Update now installs it (it may ask for your password); Later asks again for the next one." },
  { id: "launcher.msg.updating", level: "info", from: "page", title: "Updating Paperboat to {version}", detail: "{step}", params: { version: "the new version", step: "what it is doing" },
    meaning: "The new release is downloading and installing.", fix: "Nothing to do; the toast says when it is done." },
  { id: "launcher.msg.update-cancelled", level: "warning", from: "page", title: "Paperboat was not updated", detail: "nothing changed: you still have {version}",
    params: { version: "the version you have" }, meaning: "The password prompt was refused or closed, so nothing was installed.", fix: "Check for updates again when you want it." },
  { id: "launcher.msg.update-failed", level: "error", from: "page", title: "The update failed", detail: "{error}", params: { error: "why, in the CLI's words" },
    meaning: "The release couldn't be downloaded or installed; what you had stays.", fix: "Read the reason and try again; paperboat update --install in a terminal says more." },
  { id: "launcher.msg.update-installed", level: "done", from: "page", title: "Paperboat {version} is installed", detail: "{restart}",
    params: { version: "the new version", restart: "what to restart to use it, if anything" },
    meaning: "The new version is on disk. The Launcher or paperboatd may still run the one before.", fix: "Restart on the toast when it offers, now or when nothing runs." },
  { id: "launcher.msg.restart-waiting", level: "info", from: "page", title: "Paperboat {version} restarts when nothing runs", detail: "{running} running now",
    params: { version: "the new version", running: "what still runs" }, meaning: "The restart waits for the runtimes and windows it would end.", fix: "Nothing to do; close them to restart sooner." },
  { id: "launcher.msg.daemon-restarting", level: "info", from: "page", title: "Restarting paperboatd {version}", params: { version: "the new version" },
    meaning: "paperboatd stops and starts again at the new version; its runtimes end.", fix: "Nothing to do." },
  { id: "launcher.msg.daemon-restarted", level: "done", from: "page", title: "paperboatd {version} runs", params: { version: "its version" },
    meaning: "paperboatd runs the new version.", fix: "Nothing to do." },

  // ── hubs ──
  { id: "launcher.msg.hub-opening", level: "info", from: "page", title: "Opening {hub} in Malachite", detail: "{path}", params: { hub: "the hub", path: "its folder" },
    meaning: "Malachite starts on the hub; a big hub indexes first.", fix: "Nothing to do." },
  { id: "launcher.msg.hub-opened", level: "done", from: "page", title: "{hub} is open in Malachite", params: { hub: "the hub" },
    meaning: "Malachite has the hub open in its window.", fix: "Nothing to do." },
  { id: "launcher.msg.malachite-not-started", level: "error", from: "page", title: "Malachite did not start", detail: "{error}", params: { error: "why" },
    meaning: "Malachite couldn't open the hub.", fix: "Read the reason; Apps installs Malachite if it is missing." },

  // ── packages ──
  { id: "launcher.msg.folder-unreadable", level: "error", from: "page", title: "Couldn't read {folder}", detail: "{error}", params: { folder: "the folder", error: "why" },
    meaning: "Make a package couldn't list what the folder holds.", fix: "Check the folder is there and readable, then choose it again." },
  { id: "launcher.msg.packages-changed", level: "done", from: "page", title: "{title}", detail: "{detail}",
    params: { title: "what changed (the package, its version)", detail: "how many add-ons, and from where" },
    meaning: "Packages were installed, updated or removed, from the Launcher, the terminal or an app; the apps that use them follow.", fix: "Nothing to do." },
  { id: "launcher.msg.packages-refused", level: "error", from: "page", title: "{title}", detail: "{detail}",
    params: { title: "the package, and what couldn't be done", detail: "why, and from where" },
    meaning: "paperboat refused to install, update or remove a package (a version that doesn't fit, a name taken); nothing was changed.",
    fix: "Details shows all the resolver said; change what it names and try again." },
]);

export type MessageId = (typeof MESSAGES)[number]["id"];
export type Said = { id: MessageId; title: string; detail?: string };
export type Values = Record<string, string | number | null>;

const BY_ID = new Map<string, MessageSpec>(MESSAGES.map((m) => [m.id, m]));
const fill = (text: string, v: Values) => text.replace(/\{(\w+)\}/g, (all, k: string) => (k in v ? String(v[k] ?? "") : all));

/** A message's words, its values filled in; a value given as null leaves out the detail it is in (the kit's way). */
export function say(id: MessageId, params: Values = {}): Said {
  const m = BY_ID.get(id)!;
  const detail = m.detail !== undefined && ![...m.detail.matchAll(/\{(\w+)\}/g)].some(([, k]) => params[k] === null);
  return { id, title: fill(m.title, params), ...(detail ? { detail: fill(m.detail!, params) } : {}) };
}

/** The catalogue's entry for an id. */
export const messageSpec = (id: string): MessageSpec | undefined => BY_ID.get(id);
