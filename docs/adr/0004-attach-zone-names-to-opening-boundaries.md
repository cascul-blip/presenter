# Attach zone names to opening boundaries

Zones remain derived from consecutive timing boundaries rather than stored as independent persisted entities. Each Zone's optional storyboard name attaches to the boundary that opens that Zone: the timeline start (`0:00` on the project manifest), a Picture's Fixed Start, or a Picture's Fixed End.

Attaching names to opening boundaries keeps `presenter.json` backwards-compatible on `version: 1`, moves a Zone's name naturally when its opening Fixed Time moves, keeps the name on the first half when a Zone is split, and drops the merged-away name when boundaries are removed. Clearing a Fixed Time clears any Zone name attached to it, transferring a Fixed Start or populating a named empty Zone carries the name onto the new opening boundary, and temporary Timing Conflicts or Soundtrack removal preserve existing names until resolved.
