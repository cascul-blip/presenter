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

### Enforced rules

| Rule | Enforced by |
| --- | --- |
| Every `qsTr()`/`tr()` literal in `src/` appears in `src/i18n/en.json` in alphabetical order | `BackendTests::englishCatalogListsEveryString` (`./bin/test`) |
| `src/*.qml` has zero `qmllint` warnings (no id shadowing, invalid bindings) | `./bin/lint` |
| C++ code in `src/` and `tests/` compiles with zero compiler warnings | `-Werror` / `/WX` in `CMakeLists.txt` (`./bin/test`) |
| `Backend::previewPictureChanged()` only emits when the active preview item changes, not on every position tick | `BackendTests::previewPictureChangedOnlyOnItemTransition` (`./bin/test`) |
