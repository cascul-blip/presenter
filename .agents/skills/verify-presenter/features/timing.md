# Fixed Times and Zones

Fixed Starts and Fixed Ends anchor Pictures to times in the video. The Storyboard shows the resulting Zones and highlights invalid timing.

## Sub-features

- `timing-anchor` sets or clears a Fixed Start or Fixed End.
- `timing-conflict` marks invalid timing and blocks export.
- `timing-zone` names a Zone and saves the name on its opening boundary.
- `timing-seam` pins a Picture to a Song Seam when dropped on the divider.

## How to get to it (user POV)

- Select a Picture and open **Picture Inspector** in the right pane. Use **Fixed Start**, **Fixed End**, or **Snap**.
- Click a Zone name in the Storyboard to edit it.
- Drag a flexible Picture onto a Song Seam.

## Driving it with the Sway harness

**Preconditions.** Import at least two Pictures and both fixture tracks. Open the right pane and **Picture Inspector**.

- **Anchor.** Click a Picture and enable **Fixed Start**. Its current start fills the time field. Click the field, send Ctrl+A and type a valid value with `control key`, then send Return. Verify the **Fixed** label and the saved `fixedStartUs`.
- **Conflict.** Enable **Fixed End** and enter `00:12` with the eight-second fixture Soundtrack. Verify the Timing Conflict message and disabled **Export** button. Restore a legal end and verify export eligibility returns.
- **Zone name.** Click a visible Zone name, type `Opening`, and press Return. Close and reopen the Project. Verify the name persists and the relevant manifest field contains `Opening`.
- **Song Seam.** Select a flexible Picture. Use a fresh screenshot and `control drag` onto the divider at the second track. Verify its Fixed Start matches the four-second seam. Undo before moving to a different journey.

## Gotchas

- Fixed Times stay tied to the video clock when songs move. Flexible Pictures share time within a Zone.
- A Timing Conflict can hide the affected Zones. Playback and scrubbing still use the Soundtrack.
- A file containing a Fixed Time or Zone name is evidence only after you also verify the displayed value.
