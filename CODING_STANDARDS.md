# Coding Standards

Judgement-call conventions for reviewing changes in this repo. Deterministic checks live in `./bin/lint` and `tests/presenter_tests.cpp`.

## Qt Quick Controls

- Validated `TextField` controls reset draft state on `!activeFocus && !acceptableInput` (for example via a shared `resetDraft()` helper), because Qt Quick does not emit `editingFinished` on focus loss when `acceptableInput` is false.

## UI Tests

- QML UI tests in `tests/presenter_tests.cpp` reuse the file-scope interaction helpers (`item`, `clickItem`, `typeText`) instead of redefining per-test scrolling or key-dispatch lambdas.

## Domain & Architecture

- Use `GLOSSARY.md` terms in UI copy, identifiers, and test names.
- Respect architectural boundaries recorded in `docs/adr/`.
