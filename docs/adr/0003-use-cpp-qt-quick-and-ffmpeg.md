# Use C++, Qt Quick, and FFmpeg subprocesses

Presenter must run on both Omarchy Linux and Windows from the start, with native desktop behavior and background MP4 export. We decided to build the application in C++ and Qt 6 (Qt Quick / QML) using CMake, and to invoke `ffmpeg` and `ffprobe` as subprocesses rather than linking libav libraries.

C++ with Qt Quick follows Omarchy's native app conventions on Linux (live theme, language, and portal file dialogs) while building cleanly for Windows via CMake as a self-contained bundle (including `ffmpeg.exe`) in CI. Running `ffmpeg` and `ffprobe` in background processes avoids libav linking complexity while supporting audio duration probing, progress reporting, and cancellation during export.
