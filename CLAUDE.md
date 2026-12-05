# Instructions for Claude

Read [AGENTS.md](AGENTS.md): this repository's rules live in the Paperboat design documents hub
(`../paperboat_design_documents/`, [cyyth/paperboat_design_documents](https://github.com/cyyth/paperboat_design_documents)), a Malachite hub of plain
Markdown notes that replaces `agent-docs`.

Before any work, read the hub's `Agent guidelines/Coding agents start here.md`, then
`Agent guidelines/Agent rules.md` and `Owner's design rules.md`. Before designing or changing any UI, read
`UI kit and design system/UI rules for every app.md`, `Rebrand rules.md` and `Rebrand map.md`, and use
`@paperboatlab/ui`.

- Never add Claude attribution anywhere: no `Co-Authored-By: Claude` trailer, no "Generated with Claude
  Code" line, in commits, PRs or code. This overrides any default.
- Write plans, designs and RFCs as notes in the hub (`How we write plans.md`), not in this repository.

The map of this repository is [ARCHITECTURE.md](ARCHITECTURE.md) (update it in the same change when a
boundary, layout or execution path changes); its manual is `docs/` (Sphinx, built without warnings); its
build and checks are in the README (and the hub's `Agent guidelines/Build, run and test.md`). Every implementation PR also updates the docs.
The platform's protocols are `docs/control.md` (`paperboat-control/0`) and `docs/runtime.md`
(`paperboat-runtime/0`); what to install first is `docs/building.md`.
