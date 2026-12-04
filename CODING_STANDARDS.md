# Coding Standards

Judgement-call conventions for reviewing changes in this repo. Deterministic checks live in `./bin/lint` and `tests/`.

## Qt Quick Controls

- Validated `TextField` controls reset draft state on `!activeFocus && !acceptableInput` (for example via a shared `resetDraft()` helper), because Qt Quick does not emit `editingFinished` on focus loss when `acceptableInput` is false.
- In `Repeater` delegate handlers that call a `backend.*` mutation, capture outer-scope references (such as `board`) into a local `const` before the call, because model updates destroy the delegate before subsequent lines run.

## UI Tests

- QML UI tests in `tests/ui_tests.cpp` reuse the helpers in `tests/test_helpers.h` (`item`, `clickItem`, `typeText`) instead of redefining per-test scrolling or key-dispatch lambdas.
- Place new tests in the matching seam file: `tests/timeline_tests.cpp` (Timeline, zone, drag, storyboard model), `tests/backend_tests.cpp` (ProjectStore, history, soundtrack, export backend, preview, theme, i18n), `tests/ui_tests.cpp` (QML UI), or `tests/presenter_export_tests.cpp` (FFmpeg export).

## Domain & Architecture

- Use `GLOSSARY.md` terms in UI copy, identifiers, and test names.
- Respect architectural boundaries recorded in `docs/adr/`.
