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
