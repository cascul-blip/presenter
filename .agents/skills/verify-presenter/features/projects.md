# Projects

A Project saves Picture and Soundtrack edits and copies of imported media in one folder. Reopen it from a chooser or Recent Projects.

## Sub-features

- `projects-create` creates a Project in an empty folder.
- `projects-reopen` opens a Project from Recent Projects or Open Project.
- `projects-cancel` closes the chooser without creating or opening a Project.
- `projects-autosave` keeps edits when you close and reopen a Project.

## How to get to it (user POV)

- Choose **New Project** or press Ctrl+N.
- Choose **Open Project** or press Ctrl+O.
- Select a Project under **Recent Projects** on the start screen.
- Choose **Close Project** or press Ctrl+W to return to the start screen.

## Driving it with the Sway harness

**Preconditions.** Presenter shows the start screen and the chooser's **Home** contains an empty **Project** folder.

- **Create.** Save `control shot "$run" projects-before`. Click **New Project** with `control click`. In the folder chooser, choose **Home**, select the **Project** row, then choose **Select**. Run `control doctor` and confirm the title is **Project — Presenter**. Save `projects-created`.
- **Confirm the write.** Run `jq -e '.version == 1 and .pictures == [] and .soundtrack == []' "$run/session/home/Project/presenter.json"`. Copy that file into evidence as `projects-created.json`.
- **Reopen.** Click **Close Project**, capture the **Recent Projects** entry, then click the path ending in **Project** and confirm the Project title and empty Storyboard return. Repeat via **Open Project**, choosing the same folder. Save `projects-reopened`.
- **Cancel.** Close the Project, enter **New Project**, and choose **Cancel** in the chooser. Presenter returns to the start screen with the existing Recent Projects entry. The manifest stays the same.
- **Autosave.** Follow the Picture import in [Storyboard](storyboard.md). Close and reopen the Project and confirm the imported Picture returns. Save its manifest and screenshot.

## Gotchas

- **New Project** requires a folder without a manifest. **Open Project** requires an existing manifest.
- The file chooser is a separate window. Wait for its title before picking a folder. Use its **Home** entry to stay in the disposable fixture.
