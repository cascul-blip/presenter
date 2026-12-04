# Export

Presenter writes an MP4 from the current ordered Pictures and Soundtrack when timing is valid.

## Sub-features

- `export-ready` enables Export after the Project has Pictures, a Soundtrack, and valid timing.
- `export-mp4` writes a playable MP4 with audio and video.
- `export-cancel` stops an in-progress export without publishing a partial output.

## How to get to it (user POV)

- Click **Export** in the open Project toolbar. Choose the destination in the save dialog.
- Use **Cancel** in the progress area while export is running.

## Driving it with the Sway harness

**Preconditions.** FFmpeg and FFprobe are on PATH. Import both fixture songs and at least one Picture. Clear Timing Conflicts.

- **Availability.** Confirm **Export** is enabled in a valid Project. Use [Fixed Times and Zones](timing.md) to provoke and clear a conflict. Capture both states.
- **Write.** Click **Export**, then choose **Home** in the save chooser. Set the filename to `proof.mp4` and choose **Save**. Wait for the completion message. Capture `export-complete` and copy `$run/session/home/proof.mp4` into evidence.
- **Inspect.** Run `ffprobe -v error -show_streams -show_format -of json "$run/evidence/proof.mp4" > "$run/evidence/export-probe.json"`. Confirm a video stream, an audio stream, and a duration near eight seconds. View a decoded frame and match it to a Picture at the same time.
- **Cancel.** Choose a new output name and start an export long enough to expose **Cancel**. Click **Cancel** while progress is visible. Verify there is no completed output at the second path. Preserve the progress screenshot and directory listing.

## Gotchas

- The eight-second seed may export too quickly to cancel. If **Cancel** is gone before the click, generate and import a longer WAV into the disposable **media** folder with `ffmpeg -f lavfi -i sine=frequency=330:duration=180 "$run/session/home/media/Long.wav"`, then retry with a new output name.
- A completion message alone proves neither video content nor the presence of audio. Preserve and probe the MP4.
