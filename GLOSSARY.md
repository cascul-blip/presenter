# Presenter

Presenter combines an ordered set of **Pictures**, **Video Clips**, and a **Soundtrack** into a presentation video.

## Language

**Project**  
A saved presentation in one folder with its copied image files, **Video Clip** files, **Soundtrack** files, and editing settings.

**Picture**  
A single entry in the timeline's order (with optional **Fixed Times**) that displays an imported image file. Multiple **Pictures** may reference the same image file.

**Video Clip**  
A single entry in the timeline's order that plays an imported video file at its full intrinsic duration while the **Soundtrack** fades out, pauses, and resumes afterward. Multiple **Video Clips** may reference the same video file.

**Soundtrack**  
The ordered songs that play back to back around any **Video Clips**, and together with **Video Clips** determine the length of the video.

**Song Seam**  
The point in the **Soundtrack** where one song ends and the next begins.

**Fixed Time**  
A **Picture**'s explicit start or end measured from the beginning of the video.

**Zone**  
An interval between consecutive timing boundaries, with an optional storyboard name for editing organization. **Pictures** with flexible durations in a **Zone** share its time equally. An empty **Zone** shows black while the **Soundtrack** continues.

**Timing Conflict**  
An invalid **Fixed Time** setup — such as overlapping fixed spans, an end before a start, or a **Fixed Time** past the end of the **Soundtrack** — that is highlighted in the editor and blocks export.
