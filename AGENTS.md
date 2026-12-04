## Agent skills

### Issue tracker

Issues and specs live in GitHub Issues for `cascul-blip/presenter`. See `docs/agents/issue-tracker.md` when reading or updating tickets.

### Triage labels

Use the default triage vocabulary. See `docs/agents/triage-labels.md` when interpreting or applying triage labels.

### Domain docs

This repo uses a single-context layout. See `docs/agents/domain.md` before exploring domain concepts or architecture decisions.

### Verification

- Run `./bin/test` for the full lint, build, and CTest suite.
- Run `./bin/test --case <TestFunction>` to run a single test case quickly.
- Run `./bin/lint` for `qmllint` on `src/*.qml`.
- Every `qsTr()`/`tr()` literal in `src/` must appear in `src/i18n/en.json` in alphabetical order (checked by `englishCatalogListsEveryString`).
