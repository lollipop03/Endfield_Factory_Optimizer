# Contributing

Thanks for contributing to Endfield Factory Optimizer.  
Newcomers are very welcome: bug reports, docs fixes, small cleanups, and first features are all valuable.

## Quick start

Start with the same workflow used in [README quick start](README.md#quick-start):

```bash
cmake --preset headless
cmake --build --preset headless -j
```

For headless usage:

```bash
./build/headless/Endfield_Factory_Optimizer --headless --input layout.json --output result.json
```

Run local validation before opening a pull request:

```bash
npm run test:engine
npm run test:asan
npm run test:tsan
npm run test:wasm
npm run benchmark:full
npm run benchmark:scale
npm run web:lint && npm run web:test && npm run web:typecheck && npm run web:build
```

## Issue guide

Please open issues using the templates under `.github/ISSUE_TEMPLATE/`:
You can select the appropriate template when creating a new issue.
If you have any idea for new feature, open issue with enhancement tag to discuss with everyone for its need, implementation method, etc. 

1. Bug reports: `.github/ISSUE_TEMPLATE/bug_report.md`
2. Feature requests: `.github/ISSUE_TEMPLATE/feature_request.md`

Good issues include reproducible steps, expected behavior, actual behavior, and environment details.

## Code style and implementation rules

1. Use **C++17** and follow `.clang-format` and existing project patterns.
2. Use `#pragma once` in headers.
3. Keep const-correctness (`const` member functions and references where applicable).
4. For debug logs, use `DEBUG_LOG(...)` guarded by `DEBUG_OUTPUT` behavior (enabled via CMake `ENABLE_DEBUG_OUTPUT`).
5. Keep GUI and optimizer concerns separated (GUI sets intent/flags; optimizer performs computation).
6. For Web GUI TypeScript changes, keep `npm run web:lint`, `npm run web:test`, and `npm run web:typecheck` green.
7. Make focused, surgical changes. Do not mix unrelated refactors with feature/fix work.

## Commit guidance

1. Keep commits small and logically grouped. it is fine to PR with many commits.
2. Use imperative subject lines (for example: `Fix Sub PAC port mapping`).
3. Prefer this format: `<type>: short summary`.
4. Common types: `feat`, `fix`, `docs`, `refactor`, `test`, `chore`.
5. Add a short body when needed: what changed, why, and behavior impact.
6. Reference issues/PRs when relevant.
7. Avoid "WIP" commits in the final PR history.

Example:

```text
fix: prevent same-axis overlap at route endpoints
```

## Pull request checklist

1. Native/WASM/Web builds succeed for your change.
2. `npm run test:engine`, `npm run test:wasm`, `npm run benchmark:full`, `npm run web:lint`, `npm run web:test`, and `npm run web:typecheck` pass when relevant.
3. Documentation is updated if behavior or workflow changed.
4. No unrelated files are modified.

## Code of conduct

Please follow our [Code of Conduct](CODE_OF_CONDUCT.md) in all project spaces.
Be respectful, constructive, and inclusive in code, reviews, issues, and discussions.
