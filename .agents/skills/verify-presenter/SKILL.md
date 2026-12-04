---
name: verify-presenter
description: Drive the Presenter desktop app on an isolated Linux display to verify Projects, Storyboard, Fixed Times, Soundtrack and Preview, or export.
disable-model-invocation: true
---

# Verify Presenter

Read the [feature map](features/README.md), then use the entry for the user-facing behavior under verification. Run from the repository root.

## Launch

Use a Linux user session with Qt Wayland, Sway, grim, wtype, Python 3, jq, FFmpeg, D-Bus, and the GTK desktop portal backend. Install FFprobe alongside FFmpeg for Soundtrack and export. This runner needs local Unix sockets. In a sandbox that blocks them, run the harness on the host with the required permission.

```bash
./bin/build
.agents/skills/verify-presenter/control launch
```

Keep the launch process running in its own terminal or tool session. Wait for `Ready`, then use its printed run directory as `run` in subsequent commands. The harness starts the built Presenter executable on a private Wayland display and D-Bus session. Its temporary home gives Presenter fresh settings and an empty Recent Projects list. The chooser's **Home** contains an empty **Project** folder and a **media** folder with four colored PNGs and two four-second WAVs. The first screenshot should show Presenter with **New Project** and **Open Project** available.

## Doctor

```bash
control=.agents/skills/verify-presenter/control
"$control" doctor "$run"
```

The check confirms the private display, Presenter process, mapped window, and unchanged executable hash. Run it before the first drive and again after any failed action. If the window is healthy but in an unexpected modal state, take a screenshot and return to a known screen. Stop and relaunch if that reset fails. Rebuild and relaunch after changing code.

## Drive

Use the on-screen labels in the feature recipe. Capture a fresh screenshot before choosing coordinates, especially after a resize, drawer, or dialog. The harness accepts pixels on its 1280 × 900 display. For chooser navigation, use **Home** to reach the fixture folders. Select the folder row and then **Select**. For files, select the file row and then **Open**.

| Action | Command arguments after `"$control"` |
| --- | --- |
| Save a screenshot | `shot "$run" feature-step` |
| Identify windows and focus | `tree "$run"` |
| Click a visible control | `click "$run" "$x" "$y"` |
| Drag between visible points | `drag "$run" "$from_x" "$from_y" "$to_x" "$to_y"` |
| Scroll at a point | `scroll "$run" "$x" "$y" 4` with negative steps for up |
| Send a key or shortcut | `key "$run" -k Escape` or `key "$run" -M ctrl -s 80 -k n -s 80 -m ctrl` |
| Type into the focused field | `key "$run" 'Opening'` |

Use a single run for serial journeys. After a failure, preserve the screen and logs before resetting the app. The pointer helper is invoked by `control click`, `drag`, and `scroll`. Its direct interface is `pointer click X Y`, `pointer drag X1 Y1 X2 Y2`, or `pointer scroll X Y STEPS` with the run's private `XDG_RUNTIME_DIR` and `WAYLAND_DISPLAY`. [Wayland virtual pointer protocol](https://raw.githubusercontent.com/swaywm/wlr-protocols/master/unstable/wlr-virtual-pointer-unstable-v1.xml)

## Evidence

Keep before, action, and resulting screenshots under `$run/evidence` with names prefixed by the feature ID. The harness records inputs in `actions.log` and records the executable hash and working tree at launch. For writes, inspect the real output and copy the relevant manifest, probe output, or test artifact into evidence before cleanup. For an unreachable journey, record the exact entry point, its missing prerequisite, and the screenshot or log that shows the failure.

## Cleanup

```bash
"$control" stop "$run"
test ! -d "$run/session" && test -s "$run/evidence/actions.log"
```

If launch has yet to print `Ready`, interrupt its own terminal and confirm the run's `session` directory is gone. Check that the named proof files still exist. The Project, media, settings, display sockets, and bus are disposable; the evidence directory is the handoff.
