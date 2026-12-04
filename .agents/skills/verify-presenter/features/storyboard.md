# Storyboard

The Storyboard shows Pictures in timeline order, grouped by Zones once the Soundtrack gives them a duration.

## Sub-features

- `storyboard-import` imports Pictures from the file chooser or a desktop file drop.
- `storyboard-edit` selects, reorders, reuses, and removes Pictures.
- `storyboard-presets` resizes thumbnails with Small, Medium, or Large.

## How to get to it (user POV)

- Open a Project, then choose **Import Pictures** or drop Picture files on the workspace.
- Click a Picture. Use Ctrl+click to toggle a Picture or Shift+click to select a range. Drag Picture cards to reorder them.
- Use the **Reuse Picture** and **Remove Picture** tools on a card. Use Delete to remove a selection.
- Choose **Small**, **Medium**, or **Large** beside **Import Pictures** when the build includes thumbnail presets.

## Driving it with the Sway harness

**Preconditions.** Open the disposable Project from [Projects](projects.md). Begin with no Pictures.

- **Import.** Click **Import Pictures**. Choose **Home**, open **media**, and select PNG files. Confirm the same filenames appear in the Storyboard and the manifest references media copied into the Project. Save `storyboard-imported`.
- **Select and reorder.** Click a Picture and verify **Picture Inspector** shows its filename. Take a fresh screenshot and run `control drag "$run" "$from_x" "$from_y" "$to_x" "$to_y"` from the Picture into the opposite half of a neighbor. Verify the displayed order and the manifest order. Use **Undo** and confirm the original order returns.
- **Reuse and remove.** Click a card's **+** and verify two Picture entries reference the same path. Click a card's **×** to remove it. Verify one entry disappears and the copied file remains.
- **Resize.** Select a Picture and capture **Medium**, then click **Small** and **Large**. The cards resize and selection stays visible. Hide the right pane and verify the controls still work. Save one screenshot per size and compare the Project manifest before and after the view changes.

## Gotchas

- Pictures can be imported before the Soundtrack. In that state they appear under **Unscheduled Pictures**.
- A Picture can share its copied file with another Picture. Compare the order of manifest entries and their IDs.
- The harness has no external file manager for desktop file-drop coverage. Record that prerequisite if testing that entry point.
- Thumbnail presets require a build with `storyboardThumbnailSmall` in `src/Storyboard.qml`. Check the source if the controls are absent.
