# Contributing

Bug reports, docs fixes, and focused feature/fix PRs are welcome. Use the templates in `.github/ISSUE_TEMPLATE/` when opening issues.

## Setup & Validation

See [README.md](README.md) and [package.json](package.json) for build, test, lint, and benchmark scripts. Run the checks relevant to your change before opening a PR (`check:data`, `test:engine`, `test:wasm`, `web:lint`, `web:test`, `web:typecheck`, `web:build`, `benchmark:full`).

## Guidelines

- **C++17 (`engine/`, `tests/engine/`)**: Follow `.clang-format`, `#pragma once`, `const`-correctness, and zero `-Wall -Wextra` (`/W4`) warnings. Guard debug logging with `#ifdef DEBUG_OUTPUT` (`DEBUG_LOG(...)`).
- **TypeScript (`web/`, `tests/web/`)**: Keep `web:lint`, `web:test`, and `web:typecheck` green. Place unit tests under root `tests/web/`.
- **Backward compatibility**: Never break existing `layout.json` import/export compatibility.
- **Minimal diffs**: Keep changes focused; avoid mixing unrelated refactors with feature/fix PRs.
- **Commits**: Small, logical commits using `<type>: short summary` (`feat`, `fix`, `docs`, `refactor`, `test`, `chore`) with issue/PR references when relevant.

## PR Checklist

1. Relevant native, WASM, and/or Web builds and tests pass.
2. Docs (`README.md`, `CHANGELOG.md`, `.github/copilot-instructions.md`) are updated if behavior or structure changed. If changing `engine/`, `web/src/engine/`, `tests/benchmarks/`, or `scripts/sync_game_data.py`, update matching status badges/evidence in [docs/optimization-roadmap.md](docs/optimization-roadmap.md) (or note no roadmap impact).
3. No unrelated files are modified.

Please follow the [Code of Conduct](CODE_OF_CONDUCT.md) in all project spaces.
