# Instructions for AI agents

This repository is part of Paperboat (`paperboatlab`). Its rules, architecture and design system are not
kept here: they live in the **Paperboat design documents hub**, a Malachite hub of plain Markdown notes and
the one source of truth for design and agent guidelines (it replaces `agent-docs`).

- **Where:** `../paperboat_design_documents/` beside this checkout; on GitHub
  [cyyth/paperboat_design_documents](https://github.com/cyyth/paperboat_design_documents) (private: ask the owner for access).
- **Read first:** `Agent guidelines/Coding agents start here.md`, then `Agent guidelines/Agent rules.md`
  and `Owner's design rules.md`. They say what else to read for the task at hand.
- **Plans:** write every plan, design or RFC first as a note in the hub (`How we write plans.md`) and link
  it from the GitHub issue.
- `[[Name]]` in a note is the file `Name.md` somewhere in the hub.

The short version, in case the hub is not at hand:

- Never add AI attribution anywhere: no `Co-Authored-By` trailer, no "Generated with" line, in commits,
  PRs, issues or code. Commit subjects are one short imperative line.
- Never commit, push, paste or log a key, token, password or credential.
- Work on a branch, land it by PR, and run this repository's own checks before calling work done.

## This repository

The map of this repository is [ARCHITECTURE.md](ARCHITECTURE.md) (update it in the same change when a
boundary, layout or execution path changes); its manual is `docs/` (Sphinx, built without warnings); its
build and checks are in the README (and the hub's `Agent guidelines/Build, run and test.md`). Every implementation PR also updates the docs.
The platform's protocols are `docs/control.md` (`paperboat-control/0`) and `docs/runtime.md`
(`paperboat-runtime/0`); what to install first is `docs/building.md`.
