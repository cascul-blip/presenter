# Issue tracker

Issues and specs live in GitHub Issues for `cascul-blip/presenter`. Use the `gh` CLI and target `--repo cascul-blip/presenter`.

## Issue operations

- Publish a ticket or spec with `gh issue create --title "<title>" --body-file <file>`.
- Read a ticket with `gh issue view <number> --json number,title,body,labels,comments`.
- List tickets with `gh issue list` and the relevant `--state` and `--label` filters.
- Comment with `gh issue comment <number> --body-file <file>`.
- Apply or remove labels with `gh issue edit <number> --add-label <label>` or `--remove-label <label>`.
- Post the resolution as a comment, then close with `gh issue close <number>`.

## Relationships

Use GitHub sub-issues for parent-child links and native issue dependencies for blockers. Where these are unavailable, record `Part of #<parent>` or `Blocked by: #<number>` in the issue body. A ticket is unblocked when every blocker is closed.

## Pull requests as a triage surface

**PRs as a request surface: no.**

## Wayfinding

Use a `wayfinder:map` issue for the map and child issues with the corresponding `wayfinder:<type>` label for tickets. In map order, take the first open child with no assignee or open blocker. Assign it to yourself with `gh issue edit <number> --add-assignee @me`. To resolve it, comment with the answer, close the issue, and add the decision and its link to the map.
