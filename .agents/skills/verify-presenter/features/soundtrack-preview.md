# Soundtrack and Preview

The Soundtrack determines the presentation duration. Preview plays it and displays the Picture or black frame at the current time.

## Sub-features

- `soundtrack-import` loads and probes songs.
- `soundtrack-order` reorders and removes songs.
- `preview-transport` plays, pauses, and scrubs across Song Seams.

## How to get to it (user POV)

- Open **Soundtrack** in the right pane and choose **Import Songs**, or drop audio files on the workspace.
- Use the up, down, and remove buttons beside songs.
- Use **Play**, **Pause**, and the scrubber in **Preview**. Show the right pane first if it is hidden.

## Driving it with the Sway harness

**Preconditions.** Open the disposable Project and import at least one Picture. Start with an empty Soundtrack.

- **Import.** Click **Import Songs**. In **Home**, open **media** and choose a WAV file. Repeat for the other WAV. Verify both names, a total of `00:08`, a divider at `00:04`, and two relative paths in the saved manifest.
- **Order.** Click the up arrow beside the second song. Verify the list, Song Seam labels, and manifest agree on order. Undo before checking transport.
- **Preview.** Click **Play** and capture the position advancing. Click **Pause**. Click the scrubber on both sides of the midpoint. Verify the displayed time and Picture correspond to the Storyboard. Scrub to the end and verify playback can restart.
- **Remove.** Click the remove button beside the songs. Verify the total falls, and that Play and the scrubber disable when the last song is removed. Restore the fixture with Undo if another journey needs it.

## Gotchas

- Import probes asynchronously. Wait for the song name and duration before driving playback.
- The visual position and frames prove transport. Verifying audible sound requires a working audio sink.
- Desktop drag-and-drop needs an external file manager on the private display.
