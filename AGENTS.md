# Project Rules

Follow these rules for all changes in this repository:

1. **Minimal, Concise Changes**
   - Keep code and diffs as concise and minimal as possible.
   - Change only what is needed for the task; avoid unrelated refactors, formatting churn, or extra files.

2. **Branch Naming Convention**
   - Work on a dedicated branch named `<type>/<short-kebab-topic>` (never commit changes directly to `main`).
   - Use standard types matching this repository: `feat/`, `fix/`, `refactor/`, `test/`, `docs/`, `chore/`, `ci/`, `release/` (e.g., `feat/auto-pylon-control`, `fix/aic-port`, `docs/project-workflow-rules`).

3. **Step-by-Step Commits**
   - Commit changes step by step in small, logical units rather than one monolithic commit.
   - Match the branch type convention in commit messages: `<type>: <summary>` or `<type>(<scope>): <summary>` (e.g., `feat(engine): ...`, `test: ...`, `docs: ...`).

4. **Test Before PR**
   - Add/update and run the relevant tests and checks before opening a PR (see `package.json` and [CONTRIBUTING.md](CONTRIBUTING.md), e.g., `check:data`, `test:engine`, `test:wasm`, `web:lint`, `web:test`, `web:typecheck`, `web:build`).
   - Exception: Non-code changes (such as docs-only or rule/config-only updates that do not alter code or runtime behavior) do not require tests.

For repository layout, architecture invariants, and C++/TypeScript conventions, see [.github/copilot-instructions.md](.github/copilot-instructions.md) and [CONTRIBUTING.md](CONTRIBUTING.md).
