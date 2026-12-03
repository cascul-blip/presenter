$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true

$bundle = Join-Path $PWD 'dist/Presenter-Windows-x64'
$qtBin = Join-Path $env:QT_ROOT_DIR 'bin'
$app = Join-Path $bundle 'presenter.exe'

cmake --install build --config Release --prefix $bundle
Move-Item "$bundle/bin/presenter.exe" $app
Remove-Item "$bundle/bin"

# Windows 10 and later provide the Direct3D runtime.
& "$qtBin/windeployqt.exe" --release --qmldir "$PWD/src" --no-compiler-runtime `
    --no-system-d3d-compiler --no-system-dxc-compiler --no-opengl-sw `
    --include-plugins qwindows,qoffscreen,qjpeg,qsvg,qsvgicon,ffmpegmediaplugin $app
@'
[Paths]
Prefix=.
Plugins=.
QmlImports=qml
Translations=translations
'@ | Set-Content "$bundle/qt.conf"

# Deploy the app-local files from the Visual Studio redistributable directory.
$vswhere = "${env:ProgramFiles(x86)}/Microsoft Visual Studio/Installer/vswhere.exe"
$vs = & $vswhere -latest -products '*' -version '[17.0,18.0)' `
    -requires Microsoft.VisualStudio.Component.VC.Redist.14.Latest -property installationPath
if (-not $vs) {
    throw 'Visual Studio 2022 C++ redistributable directory was not found.'
}
$redist = Get-ChildItem "$vs/VC/Redist/MSVC/*/x64/Microsoft.VC143.CRT" -Directory |
    Sort-Object { [version]$_.Parent.Parent.Name } -Descending |
    Select-Object -First 1
if (-not $redist) {
    throw 'The x64 Microsoft.VC143.CRT redistributable files were not found.'
}
Copy-Item "$($redist.FullName)/*.dll" $bundle

Copy-Item "$env:FFMPEG_DIST/bin/ffmpeg.exe", "$env:FFMPEG_DIST/bin/ffprobe.exe" $bundle
$licenses = Join-Path $bundle 'share/licenses/presenter'
$ffmpegNotices = New-Item -ItemType Directory "$licenses/ffmpeg-tools"
Copy-Item "$env:FFMPEG_DIST/LICENSE*", "$env:FFMPEG_DIST/README.txt" $ffmpegNotices.FullName
Copy-Item "$PWD/licenses/windows-runtime.txt" $licenses
foreach ($license in 'GPL-3.0-only', 'LGPL-3.0-only') {
    Invoke-WebRequest -Uri "https://raw.githubusercontent.com/qt/qtbase/v$env:QT_VERSION/LICENSES/$license.txt" `
        -OutFile "$licenses/Qt-$license.txt" -MaximumRetryCount 3
}
Invoke-WebRequest -Uri 'https://raw.githubusercontent.com/FFmpeg/FFmpeg/n7.1/COPYING.LGPLv2.1' `
    -OutFile "$licenses/Qt-FFmpeg-LGPL-2.1.txt" -MaximumRetryCount 3

foreach ($file in 'Qt6Multimedia.dll', 'platforms/qwindows.dll', 'platforms/qoffscreen.dll',
    'imageformats/qjpeg.dll', 'imageformats/qsvg.dll', 'iconengines/qsvgicon.dll', 'qml/QtQuick/Controls/Material/qmldir',
    'multimedia/ffmpegmediaplugin.dll', 'avcodec-61.dll', 'avformat-61.dll', 'avutil-59.dll',
    'swresample-5.dll', 'swscale-8.dll', 'msvcp140.dll', 'vcruntime140.dll', 'vcruntime140_1.dll') {
    if (-not (Test-Path "$bundle/$file" -PathType Leaf)) {
        throw "Missing $file from the Presenter bundle."
    }
}

# Run with only Windows system directories on PATH. The deployment and qt.conf
# must supply everything else, including the platform plugin and QML imports.
$env:PATH = "$env:SystemRoot\System32;$env:SystemRoot"
Remove-Item Env:QML_IMPORT_PATH, Env:QML2_IMPORT_PATH, Env:QT_PLUGIN_PATH, Env:QT_ROOT_DIR -ErrorAction SilentlyContinue
$env:OMARCHY_LOOK_SCREENSHOT = Join-Path $env:RUNNER_TEMP 'presenter-start.png'
$process = Start-Process $app -WorkingDirectory $bundle -PassThru
if (-not $process.WaitForExit(20000)) {
    $process.Kill()
    throw 'The packaged Presenter window timed out.'
}
$process.WaitForExit()
if ($process.ExitCode -ne 0 -or -not (Test-Path $env:OMARCHY_LOOK_SCREENSHOT -PathType Leaf)) {
    throw "The packaged Presenter window failed to render (exit code $($process.ExitCode))."
}
Remove-Item Env:OMARCHY_LOOK_SCREENSHOT -ErrorAction SilentlyContinue

# Exercise Qt's media plugin and the bundled executables using the existing tests.
$smokeFiles = 'presenter_tests.exe', 'presenter_export_tests.exe', 'Qt6Test.dll'
Copy-Item build/Release/presenter_tests.exe, build/Release/presenter_export_tests.exe, "$qtBin/Qt6Test.dll" $bundle
try {
    & "$bundle/presenter_tests.exe" previewPlaysAndSeeksAcrossSongSeamsWithTimingConflicts
    & "$bundle/presenter_export_tests.exe"
    & "$bundle/ffmpeg.exe" -version
    & "$bundle/ffprobe.exe" -version
} finally {
    foreach ($file in $smokeFiles) {
        Remove-Item "$bundle/$file" -ErrorAction SilentlyContinue
    }
}
