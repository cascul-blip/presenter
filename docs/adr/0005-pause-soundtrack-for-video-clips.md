# Pause the soundtrack for video clips

Video clips play inline in the storyboard at their full intrinsic duration while the soundtrack fades out over ~1 second beforehand, pauses at the clip's start, and fades back in over ~1 second from the paused point once the clip ends. Each video clip therefore extends the total presentation duration rather than consuming soundtrack time.

Fixed times remain measured in presentation time from the start of the video, so adding, removing, or moving a video clip automatically shifts the fixed times of items after (or crossed by) it by `±clipDuration` to keep them aligned with shifted song seams. Video clips can sit flexibly inside a zone or use an optional fixed start (with their end always derived from `start + clipDuration`).

## Considered Options

- **Store fixed times in soundtrack time instead of presentation time**: Avoids mutating downstream fixed times when video clips are added or moved, but breaks the user-facing meaning of fixed times as timestamps in the exported video and makes it harder to anchor items relative to video clips.
- **Play video clips over the soundtrack without extending duration**: Simpler timeline math, but clashes with the goal of pausing and resuming the music around video clips without losing part of a song.
