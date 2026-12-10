# Build Instructions

This guide covers building **Presenter** from source on Linux and Windows, as well as packaging the Windows single-executable installer.

---

## Linux

### 1. Prerequisites

Install a C++17 compiler, CMake (3.21+), Ninja (optional, recommended), FFmpeg, and Qt 6 (Core, Gui, Network, Qml, Quick, QuickControls2, Multimedia, DBus, Svg, and Test for running tests).

**Arch Linux:**
```bash
sudo pacman -S --needed base-devel git cmake ninja ffmpeg \
  qt6-base qt6-declarative qt6-multimedia qt6-multimedia-ffmpeg qt6-svg
```

**Debian / Ubuntu:**
```bash
sudo apt update
sudo apt install -y build-essential git cmake ninja-build ffmpeg \
  qt6-base-dev qt6-declarative-dev qt6-multimedia-dev qt6-svg-dev \
  qml6-module-qtquick qml6-module-qtquick-controls qml6-module-qtquick-layouts \
  qml6-module-qtmultimedia
```

### 2. Configure and Build

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
```

The compiled binary is created at `build/presenter`.

### 3. Run Tests (Optional)

```bash
./bin/lint
ctest --test-dir build --output-on-failure
```

Or run the full lint, build, and test script:
```bash
./bin/test
```

### 4. Install Locally (Optional)

Install the binary, desktop entry, and icon into `~/.local`:
```bash
cmake --install build --prefix ~/.local
```

---

## Windows

### 1. Prerequisites

1. **Visual Studio 2022** (Community or higher) with the **Desktop development with C++** workload.
2. **CMake** (3.21+) — available via `winget install Kitware.CMake` or bundled with Visual Studio.
3. **Qt 6** (e.g., `6.8.3` for `msvc2022_64`) including the **Qt Multimedia** module (installed at e.g. `C:\Qt\6.8.3\msvc2022_64`).
4. **FFmpeg** (`ffmpeg.exe` and `ffprobe.exe`) — required at runtime for video export.

### 2. Configure and Build

Open PowerShell in the repository root and run (adjust the Qt path if your version differs):

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 `
  -DCMAKE_PREFIX_PATH="C:\Qt\6.8.3\msvc2022_64"
cmake --build build --config Release --parallel
```

The compiled executable is created at `build\Release\presenter.exe`.

### 3. Run Tests (Optional)

```powershell
ctest --test-dir build -C Release --output-on-failure
```

### 4. Assemble the Portable Bundle

Because `build\Release\presenter.exe` depends on Qt DLLs, QML modules, and FFmpeg, assemble a self-contained folder in `dist\Presenter-Windows-x64`:

1. Create `dist\Presenter-Windows-x64` (if it does not exist) and copy `build\Release\presenter.exe`, `ffmpeg.exe`, and `ffprobe.exe` into it:
   ```powershell
   New-Item -ItemType Directory -Force -Path dist\Presenter-Windows-x64 | Out-Null
   Copy-Item build\Release\presenter.exe dist\Presenter-Windows-x64\presenter.exe -Force
   ```
2. Run `windeployqt` to deploy all required Qt DLLs and QML modules (including `QtMultimedia`):
   ```powershell
   & "C:\Qt\6.8.3\msvc2022_64\bin\windeployqt.exe" --release --qmldir src dist\Presenter-Windows-x64\presenter.exe
   ```

*(Alternatively, if `QT_ROOT_DIR` and `FFMPEG_DIST` are set in your environment, you can run `./.github/scripts/package-windows.ps1` to assemble and verify `dist\Presenter-Windows-x64` automatically.)*

---

## Creating the Windows Installer

The Windows installer is built with **Inno Setup 6** using `packaging\windows\presenter.iss`. It packages `dist\Presenter-Windows-x64\` into a single `Presenter-Setup.exe` that:
- Prompts the user for the installation directory (supports per-user or all-users install).
- Creates a Start Menu shortcut and an optional Desktop shortcut.
- Registers **Presenter** with Windows (Settings → Installed apps / Programs and Features) so it can be uninstalled cleanly.

### 1. Install Inno Setup 6

```powershell
winget install --id JRSoftware.InnoSetup --silent --accept-package-agreements --accept-source-agreements
```

### 2. Build the Installer

Make sure `dist\Presenter-Windows-x64\` is up to date (Step 4 above), then compile the installer script:

```powershell
& "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe" "packaging\windows\presenter.iss"
```

*(If Inno Setup was installed system-wide, use `C:\Program Files (x86)\Inno Setup 6\ISCC.exe` instead.)*

To override the installer version number:
```powershell
& "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe" /DMyAppVersion=1.2.0 "packaging\windows\presenter.iss"
```

### 3. Output

The single-executable installer is created at:
```text
dist\Presenter-Setup.exe
```
