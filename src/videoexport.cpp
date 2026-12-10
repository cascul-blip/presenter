#include "mediaprocessrunner.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QPainter>
#include <QProcess>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QTextStream>
#include <QThread>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <memory>

namespace {
constexpr int framesPerSecond = 30;
constexpr int microsecondsPerSecond = 1'000'000;
const QSize videoSize{1920, 1080};

qint64 firstFrameAtOrAfter(qint64 timeUs) {
    return (timeUs / microsecondsPerSecond) * framesPerSecond
        + ((timeUs % microsecondsPerSecond) * framesPerSecond + microsecondsPerSecond - 1) / microsecondsPerSecond;
}

quint64 frameTimeUs(quint64 frame) {
    return (frame / framesPerSecond) * microsecondsPerSecond
        + ((frame % framesPerSecond) * microsecondsPerSecond + framesPerSecond / 2) / framesPerSecond;
}

QString ffconcatDuration(quint64 microseconds) {
    return QStringLiteral("%1.%2").arg(microseconds / microsecondsPerSecond)
        .arg(microseconds % microsecondsPerSecond, 6, 10, QLatin1Char('0'));
}

class VideoExport : public QThread {
    Q_OBJECT

public:
    enum class State { Rendering, Cancelled, Publishing, Finished };
    using Cancellation = std::shared_ptr<std::atomic<State>>;

    VideoExport(QString executable, MediaProcessRunner::ExportRequest request, Cancellation state, QObject *parent)
        : QThread(parent), m_executable(std::move(executable)), m_request(std::move(request)),
          m_state(std::move(state)) {}

    static bool requestCancellation(const Cancellation &state) {
        State rendering = State::Rendering;
        return state->compare_exchange_strong(rendering, State::Cancelled);
    }

    void cancel() { requestCancellation(m_state); }

signals:
    void progress(double value);
    void completed(const MediaProcessRunner::ExportResult &result);

private:
    void run() override {
        const QString error = render();
        const bool cancelled = m_state->exchange(State::Finished) == State::Cancelled;
        emit completed({error, cancelled});
    }

    bool cancelled() const { return m_state->load() == State::Cancelled; }

    QString render() {
        if (cancelled())
            return {};
        if (m_executable.isEmpty())
            return tr("Could not find ffmpeg. Install FFmpeg to export video.");

        const QTemporaryDir staging(QDir::temp().filePath("presenter-export-XXXXXX"));
        if (!staging.isValid())
            return tr("Could not create a temporary folder for export.");
        const QDir projectFolder(m_request.project.folder);
        const bool hasVideoClips = std::any_of(
            m_request.project.pictures.cbegin(), m_request.project.pictures.cend(),
            [](const ProjectStore::Picture &p) { return p.isVideo(); });

        if (!hasVideoClips) {
            QString error = prepareVideo(staging, projectFolder);
            if (!error.isEmpty() || cancelled())
                return error;

            const QString soundtrack = staging.filePath("soundtrack.pcm");
            for (const auto &song : m_request.project.soundtrack) {
                error = runFfmpeg(staging.path(), {"-protocol_whitelist", "file", "-i", projectFolder.filePath(song.path),
                    "-map", "0:a:0", "-ac", "2", "-ar", "48000", "-c:a", "pcm_s16le", "-f", "s16le", "pipe:1"},
                    soundtrack);
                if (!error.isEmpty())
                    return tr("Could not read %1: %2").arg(song.name, error);
                if (cancelled())
                    return {};
            }
            if (QFileInfo(soundtrack).size() == 0)
                return tr("The Soundtrack contains no readable audio samples.");

            const QString frames = QString::number(firstFrameAtOrAfter(m_request.timeline.durationUs));
            error = runFfmpeg(staging.path(), {"-f", "concat", "-safe", "0", "-i", "video.ffconcat",
                "-f", "s16le", "-ar", "48000", "-ac", "2", "-i", "soundtrack.pcm",
                "-map", "0:v:0", "-map", "1:a:0", "-vf", "fps=fps=30:start_time=0,trim=end_frame=" + frames,
                "-c:v", "libx264", "-pix_fmt", "yuv420p", "-c:a", "aac", "-movflags", "+faststart",
                "-movie_timescale", "48000", "-progress", "pipe:1", "-nostats", "render.mp4"});
            if (!error.isEmpty() || cancelled())
                return error;
            return publish(staging.filePath("render.mp4"));
        }

        return renderWithVideoClips(staging, projectFolder);
    }

    QString renderWithVideoClips(const QTemporaryDir &staging, const QDir &projectFolder) {
        const QString soundtrackPath = staging.filePath("soundtrack.pcm");
        Timeline::Time soundtrackDurationUs = 0;
        for (const auto &song : m_request.project.soundtrack) {
            const QString error = runFfmpeg(staging.path(), {"-protocol_whitelist", "file", "-i", projectFolder.filePath(song.path),
                "-map", "0:a:0", "-ac", "2", "-ar", "48000", "-c:a", "pcm_s16le", "-f", "s16le", "pipe:1"},
                soundtrackPath);
            if (!error.isEmpty())
                return tr("Could not read %1: %2").arg(song.name, error);
            if (cancelled())
                return {};
            soundtrackDurationUs += song.durationUs;
        }
        if (QFileInfo(soundtrackPath).size() == 0)
            return tr("The Soundtrack contains no readable audio samples.");

        constexpr qint64 sampleRate = 48000;
        constexpr qint64 bytesPerFrame = 4;
        auto usToFrames = [](Timeline::Time us) -> qint64 {
            return (us * sampleRate) / microsecondsPerSecond;
        };
        const qint64 totalAudioFrames = usToFrames(m_request.timeline.durationUs);
        QByteArray finalAudio(totalAudioFrames * bytesPerFrame, '\0');

        QFile soundtrackFile(soundtrackPath);
        if (!soundtrackFile.open(QIODevice::ReadOnly))
            return tr("The Soundtrack contains no readable audio samples.");
        const QByteArray soundtrackPcm = soundtrackFile.readAll();
        const char *const soundtrackData = soundtrackPcm.constData();
        const qint64 soundtrackSize = soundtrackPcm.size();
        char *const finalAudioData = finalAudio.data();
        const qint64 finalAudioSize = finalAudio.size();

        const auto segments = Timeline::deriveSoundtrackSegments(
            m_request.timeline, m_request.project.pictures, soundtrackDurationUs);
        for (const auto &seg : segments) {
            const qint64 srcStart = usToFrames(seg.soundtrackStartUs);
            const qint64 dstStart = usToFrames(seg.presStartUs);
            const qint64 segFrames = usToFrames(seg.presEndUs - seg.presStartUs);
            const qint64 fadeInFrames = usToFrames(seg.fadeInUs);
            const qint64 fadeOutFrames = usToFrames(seg.fadeOutUs);
            for (qint64 f = 0; f < segFrames; ++f) {
                const qint64 srcOff = (srcStart + f) * bytesPerFrame;
                const qint64 dstOff = (dstStart + f) * bytesPerFrame;
                if (srcOff < 0 || dstOff < 0
                    || srcOff + bytesPerFrame > soundtrackSize
                    || dstOff + bytesPerFrame > finalAudioSize)
                    break;
                double gain = 1.0;
                if (fadeInFrames > 0 && f < fadeInFrames)
                    gain = std::min(gain, double(f) / double(fadeInFrames));
                if (fadeOutFrames > 0 && (segFrames - 1 - f) < fadeOutFrames)
                    gain = std::min(gain, double(segFrames - 1 - f) / double(fadeOutFrames));
                qint16 left = 0, right = 0;
                std::memcpy(&left, soundtrackData + srcOff, 2);
                std::memcpy(&right, soundtrackData + srcOff + 2, 2);
                left = static_cast<qint16>(std::clamp(qRound(left * gain), -32768, 32767));
                right = static_cast<qint16>(std::clamp(qRound(right * gain), -32768, 32767));
                std::memcpy(finalAudioData + dstOff, &left, 2);
                std::memcpy(finalAudioData + dstOff + 2, &right, 2);
            }
        }

        struct VisualPart {
            bool isVideo = false;
            QString path;
            Timeline::Time durationUs = 0;
        };
        QList<VisualPart> parts;
        QHash<QString, QString> stagedPictures;
        QStringList pendingStills;
        Timeline::Time pendingStartUs = 0;
        Timeline::Time pendingEndUs = 0;
        QString lastStillFile;

        auto flushStills = [&]() -> QString {
            if (pendingStills.isEmpty())
                return {};
            const QString partName = QStringLiteral("part-%1.ffconcat").arg(parts.size());
            QFile manifest(staging.filePath(partName));
            if (!manifest.open(QIODevice::WriteOnly))
                return tr("Could not write the video export manifest.");
            QTextStream list(&manifest);
            list << "ffconcat version 1.0\n";
            for (const QString &entry : pendingStills)
                list << entry;
            list << "file " << lastStillFile << "\noption framerate 30\n";
            list.flush();
            if (list.status() != QTextStream::Ok || !manifest.flush())
                return tr("Could not write the video export manifest.");
            parts.append({false, partName, pendingEndUs - pendingStartUs});
            pendingStills.clear();
            lastStillFile.clear();
            return {};
        };

        auto appendStill = [&](const QString &path, Timeline::Time startUs, Timeline::Time endUs) -> QString {
            if (endUs <= startUs)
                return {};
            QString fileName = stagedPictures.value(path);
            if (fileName.isEmpty()) {
                fileName = QStringLiteral("picture-%1.png").arg(stagedPictures.size());
                const QString error = stagePicture(path, staging.filePath(fileName));
                if (!error.isEmpty())
                    return error;
                stagedPictures.insert(path, fileName);
            }
            if (pendingStills.isEmpty())
                pendingStartUs = startUs;
            pendingEndUs = endUs;
            pendingStills.append(QStringLiteral("file %1\noption framerate 30\nduration %2\n")
                                     .arg(fileName, ffconcatDuration(endUs - startUs)));
            lastStillFile = fileName;
            return {};
        };

        qsizetype pictureSlot = 0;
        int clipAudioIndex = 0;
        for (const auto &zone : m_request.timeline.zones) {
            if (cancelled())
                return {};
            if (zone.pictures.isEmpty()) {
                const QString error = appendStill({}, zone.startUs, zone.endUs);
                if (!error.isEmpty())
                    return error;
            }
            for (const auto &interval : zone.pictures) {
                if (cancelled())
                    return {};
                const auto &picture = m_request.project.pictures.at(pictureSlot++);
                const QString fullPath = projectFolder.filePath(picture.path);
                if (picture.isVideo()) {
                    const QString error = flushStills();
                    if (!error.isEmpty())
                        return error;
                    const Timeline::Time clipDur = interval.endUs - interval.startUs;
                    parts.append({true, fullPath, clipDur});

                    const QString clipPcmPath = staging.filePath(QStringLiteral("clip-%1.pcm").arg(clipAudioIndex++));
                    const QString audioErr = runFfmpeg(staging.path(), {
                        "-protocol_whitelist", "file", "-i", fullPath,
                        "-vn", "-ac", "2", "-ar", "48000", "-c:a", "pcm_s16le", "-f", "s16le", "pipe:1"},
                        clipPcmPath);
                    if (cancelled())
                        return {};
                    if (audioErr.isEmpty()) {
                        QFile clipPcm(clipPcmPath);
                        if (clipPcm.open(QIODevice::ReadOnly)) {
                            const QByteArray bytes = clipPcm.readAll();
                            const qint64 dstOff = usToFrames(interval.startUs) * bytesPerFrame;
                            const qint64 maxBytes = std::min<qint64>(
                                usToFrames(clipDur) * bytesPerFrame,
                                std::max<qint64>(0, finalAudio.size() - dstOff));
                            const qint64 copyBytes = std::min<qint64>(bytes.size(), maxBytes);
                            if (copyBytes > 0)
                                std::memcpy(finalAudio.data() + dstOff, bytes.constData(), copyBytes);
                        }
                    }
                } else {
                    const QString error = appendStill(fullPath, interval.startUs, interval.endUs);
                    if (!error.isEmpty())
                        return error;
                }
            }
        }
        const QString flushErr = flushStills();
        if (!flushErr.isEmpty() || cancelled())
            return flushErr;
        if (parts.isEmpty())
            return tr("The timeline contains no video frames.");

        const QString finalAudioPath = staging.filePath("final_audio.pcm");
        {
            QFile outAudio(finalAudioPath);
            if (!outAudio.open(QIODevice::WriteOnly) || outAudio.write(finalAudio) != finalAudio.size())
                return tr("Could not write the video export manifest.");
        }

        QStringList args;
        QString filterComplex;
        QString concatInputs;
        for (int i = 0; i < parts.size(); ++i) {
            const auto &part = parts.at(i);
            if (part.isVideo) {
                args << "-protocol_whitelist" << "file" << "-i" << part.path;
            } else {
                args << "-f" << "concat" << "-safe" << "0" << "-i" << part.path;
            }
            filterComplex += QStringLiteral(
                "[%1:v]fps=fps=30,scale=1920:1080:force_original_aspect_ratio=decrease,"
                "pad=1920:1080:(ow-iw)/2:(oh-ih)/2:black,setsar=1,trim=duration=%2,setpts=PTS-STARTPTS[v%1];")
                .arg(i).arg(ffconcatDuration(part.durationUs));
            concatInputs += QStringLiteral("[v%1]").arg(i);
        }
        const int audioInputIndex = parts.size();
        args << "-f" << "s16le" << "-ar" << "48000" << "-ac" << "2" << "-i" << "final_audio.pcm";
        const QString frames = QString::number(firstFrameAtOrAfter(m_request.timeline.durationUs));
        filterComplex += QStringLiteral("%1concat=n=%2:v=1:a=0,trim=end_frame=%3[vout]")
                             .arg(concatInputs).arg(parts.size()).arg(frames);

        args << "-filter_complex" << filterComplex
             << "-map" << "[vout]" << "-map" << QStringLiteral("%1:a:0").arg(audioInputIndex)
             << "-c:v" << "libx264" << "-pix_fmt" << "yuv420p" << "-c:a" << "aac"
             << "-movflags" << "+faststart" << "-movie_timescale" << "48000"
             << "-progress" << "pipe:1" << "-nostats" << "render.mp4";

        const QString error = runFfmpeg(staging.path(), args);
        if (!error.isEmpty() || cancelled())
            return error;
        return publish(staging.filePath("render.mp4"));
    }

    QString prepareVideo(const QTemporaryDir &staging, const QDir &projectFolder) {
        QFile manifest(staging.filePath("video.ffconcat"));
        if (!manifest.open(QIODevice::WriteOnly))
            return tr("Could not write the video export manifest.");
        QTextStream list(&manifest);
        list << "ffconcat version 1.0\n";

        QHash<QString, QString> stagedPictures;
        qsizetype pictureSlot = 0;
        qint64 endFrame = 0;
        QString lastFile;
        // Durations come from absolute frame timestamps so rounding cannot accumulate across cuts.
        auto appendSpan = [&](const QString &path, qint64 endUs) -> QString {
            const qint64 nextFrame = firstFrameAtOrAfter(endUs);
            if (nextFrame == endFrame)
                return {};

            QString fileName = stagedPictures.value(path);
            if (fileName.isEmpty()) {
                fileName = QStringLiteral("picture-%1.png").arg(stagedPictures.size());
                const QString error = stagePicture(path, staging.filePath(fileName));
                if (!error.isEmpty())
                    return error;
                stagedPictures.insert(path, fileName);
            }
            list << "file " << fileName << "\noption framerate 30\nduration "
                 << ffconcatDuration(frameTimeUs(nextFrame) - frameTimeUs(endFrame)) << '\n';
            lastFile = fileName;
            endFrame = nextFrame;
            return {};
        };

        for (const auto &zone : m_request.timeline.zones) {
            if (cancelled())
                return {};
            if (zone.pictures.isEmpty()) {
                const QString error = appendSpan({}, zone.endUs);
                if (!error.isEmpty())
                    return error;
            }
            for (const auto &interval : zone.pictures) {
                if (cancelled())
                    return {};
                const auto &picture = m_request.project.pictures.at(pictureSlot++);
                const QString error = appendSpan(projectFolder.filePath(picture.path), interval.endUs);
                if (!error.isEmpty())
                    return error;
            }
        }
        if (lastFile.isEmpty())
            return tr("The timeline contains no video frames.");

        // The final still's duration needs a following timestamp in the concat demuxer.
        list << "file " << lastFile << "\noption framerate 30\n";
        list.flush();
        if (list.status() != QTextStream::Ok || !manifest.flush())
            return tr("Could not write the video export manifest.");
        return {};
    }

    QString stagePicture(const QString &source, const QString &target) const {
        QImage frame(videoSize, QImage::Format_RGB32);
        if (frame.isNull())
            return tr("Could not allocate an export frame.");
        frame.fill(Qt::black);
        if (!source.isEmpty()) {
            QImageReader reader(source);
            reader.setAutoTransform(true);
            const QImage image = reader.read();
            if (image.isNull())
                return tr("Could not read the image %1.").arg(QFileInfo(source).fileName());

            const QSize fit = image.size().scaled(videoSize, Qt::KeepAspectRatio).expandedTo({1, 1});
            const QRect rect(QPoint((videoSize.width() - fit.width()) / 2,
                                    (videoSize.height() - fit.height()) / 2), fit);
            QPainter painter(&frame);
            painter.setRenderHint(QPainter::SmoothPixmapTransform);
            painter.drawImage(rect, image);
        }
        if (!frame.save(target, "PNG"))
            return tr("Could not write a temporary video frame.");
        return {};
    }

    QString runFfmpeg(const QString &folder, const QStringList &arguments, const QString &audioOutput = {}) {
        if (cancelled())
            return {};

        QProcess process;
        process.setWorkingDirectory(folder);
        if (!audioOutput.isEmpty())
            process.setStandardOutputFile(audioOutput, QIODevice::Append);
        const QStringList options{"-v", "error", "-nostdin", "-y"};
        process.start(m_executable, options + arguments);

        QByteArray lines;
        QByteArray errors;
        while (process.state() != QProcess::NotRunning) {
            if (cancelled())
                process.kill();
            process.waitForFinished(100);
            consumeProgress(lines, process.readAllStandardOutput());
            errors = (errors + process.readAllStandardError()).right(4096);
        }
        if (cancelled())
            return {};
        if (process.error() == QProcess::FailedToStart)
            return tr("Could not start ffmpeg: %1").arg(process.errorString());
        if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
            const QString detail = QString::fromUtf8(errors).simplified().left(500);
            return detail.isEmpty()
                ? tr("FFmpeg exited unexpectedly.")
                : tr("FFmpeg failed: %1").arg(detail);
        }
        return {};
    }

    void consumeProgress(QByteArray &buffer, const QByteArray &chunk) {
        buffer.append(chunk);
        qsizetype start = 0;
        for (qsizetype end = buffer.indexOf('\n'); end >= 0; end = buffer.indexOf('\n', start)) {
            const QByteArray line = buffer.mid(start, end - start).trimmed();
            start = end + 1;
            if (line.startsWith("out_time_us=")) {
                bool ok = false;
                const qint64 timeUs = line.mid(12).toLongLong(&ok);
                if (ok)
                    emit progress(std::clamp(double(timeUs) / m_request.timeline.durationUs, 0.0, 0.99));
            }
        }
        buffer.remove(0, start);
    }

    QString publish(const QString &stagedFile) const {
        QFile render(stagedFile);
        if (!render.open(QIODevice::ReadOnly))
            return tr("Could not open the rendered video.");
        if (QFileInfo(m_request.destination).isSymLink())
            return tr("Choose an export destination that is not a symbolic link.");

        QSaveFile destination(m_request.destination);
        if (!destination.open(QIODevice::WriteOnly))
            return tr("Could not save the video: %1").arg(destination.errorString());
        while (!render.atEnd() && !cancelled()) {
            const QByteArray bytes = render.read(1024 * 1024);
            if (render.error() != QFileDevice::NoError)
                return tr("Could not read the rendered video: %1").arg(render.errorString());
            if (destination.write(bytes) != bytes.size())
                return tr("Could not save the video: %1").arg(destination.errorString());
        }

        // Cancellation and the atomic commit compete for the final state change.
        State rendering = State::Rendering;
        if (!m_state->compare_exchange_strong(rendering, State::Publishing))
            return {};
        if (!destination.commit())
            return tr("Could not save the video: %1").arg(destination.errorString());
        return {};
    }

    const QString m_executable;
    const MediaProcessRunner::ExportRequest m_request;
    const Cancellation m_state;
};
}

MediaProcessRunner::CancelExport FfmpegMediaProcessRunner::renderVideo(
    ExportRequest request, QObject *context, ExportProgress progress, ExportCompletion completion) {
    auto state = std::make_shared<std::atomic<VideoExport::State>>(VideoExport::State::Rendering);
    auto *worker = new VideoExport(executablePath("ffmpeg"), std::move(request), state, &m_exports);
    QObject::connect(context, &QObject::destroyed, worker, &VideoExport::cancel);
    QObject::connect(worker, &VideoExport::progress, context, std::move(progress), Qt::QueuedConnection);
    QObject::connect(worker, &VideoExport::completed, context, std::move(completion), Qt::QueuedConnection);
    QObject::connect(worker, &QThread::finished, worker, &QObject::deleteLater);
    worker->start();
    return [state] { return VideoExport::requestCancellation(state); };
}

void FfmpegMediaProcessRunner::cancelExports() {
    const auto workers = m_exports.findChildren<VideoExport *>();
    for (VideoExport *worker : workers)
        worker->cancel();
    // Reap remaining workers only at shutdown. Normal cancellation completes asynchronously.
    for (VideoExport *worker : workers)
        worker->wait();
}

#include "videoexport.moc"
