# Shrinkr

Private, in-browser file compressor. C++ core compiled to WebAssembly, plain TypeScript extension page, builds for Chrome, Edge, Firefox and Safari. This repo is project 3 of the portfolio upgrade. Load the `project-upgrade` skill for any work here.

## Project rules

- **Git:** commit only under the user's own git identity. No `Co-Authored-By: Claude` line and no mention of Claude in commit messages, PR titles or PR text.
- **Branch + PR per slice:** each slice works on its own branch (`slice/<NN>-<short-name>`) cut from `origin/main`. At the end of the slice, after its tests pass: one commit, push the branch, open a PR whose body says `Closes #<NN>` (issue number = slice number). Never push mid-slice, never push to `main` directly.
- **Slice naming:** issue #NN = slice NN (issues #1-#6), branch `slice/NN-<short-name>`, PR title `Slice NN: <ticket title>`. PR numbers do not match slices, because GitHub shares one counter for issues and PRs.
- **Merging (merge rights granted by the owner on 2026-12-01):** the agent turns on auto-merge for each PR with `gh pr merge <n> --auto --merge --delete-branch`. The PR merges itself when the required CI check is green. Slice 1 adds the CI workflow and makes it a required check on `main` with a ruleset. Merged branches are deleted: GitHub deletes the remote branch, and the agent deletes the local branch and updates local `main`.
- **README:** update `README.md` in the same commit as each slice, so it always matches the code. The README presents Shrinkr as a solo project; its last line credits the original team project for SSE (Society of Software Engineers), DTU. No new doc names any other society.
- **Budget:** at most 1 USD. No paid store accounts (no Chrome Web Store, no Apple Developer Program).
- **Docs first:** look up every library and platform API in Context7 before writing code for it. Check every CLI flag with the installed tool's `--help`.
- **Learning notes:** each slice adds `docs/learning/<NN>.md`.
- **Binaries:** never commit `.crx`, `.wasm`, ZIP builds or large media. Builds go to `dist/` (ignored) and to GitHub Releases.

## Agent skills

### Issue tracker

The PRD is `docs/PRD.md`. Slice tickets are GitHub Issues #1-#6 on `v1d1tt/Shrinkr` (use the `gh` CLI). Each issue has a "Blocked by" line.

### Domain docs

Single context: `GLOSSARY.md` and `docs/adr/` at the repo root. Add a new domain word to the glossary before using it in code.
