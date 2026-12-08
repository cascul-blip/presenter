#include "mediaprocessrunner.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QStandardPaths>

#include <cmath>
#include <limits>

namespace {
qint64 microseconds(const QJsonValue &value) {
    bool ok = false;
    const double duration = value.toString().toDouble(&ok) * 1'000'000;
    if (!ok || !std::isfinite(duration) || duration < 0.5
        || duration >= static_cast<double>(std::numeric_limits<qint64>::max()))
        return 0;
    return qRound64(duration);
}

qint64 audioDuration(const QByteArray &output) {
    const QJsonObject probe = QJsonDocument::fromJson(output).object();
    const QJsonArray streams = probe.value("streams").toArray();
    if (streams.isEmpty() || !streams.first().isObject())
        return 0;

    const qint64 streamDuration = microseconds(streams.first().toObject().value("duration"));
    return streamDuration > 0 ? streamDuration : microseconds(probe.value("format").toObject().value("duration"));
}
}

FfmpegMediaProcessRunner::~FfmpegMediaProcessRunner() {
    cancelExports();
    // Normal imports and cancellation use signals. Reap any remaining children at shutdown.
    const auto processes = m_processes.findChildren<QProcess *>();
    for (QProcess *process : processes)
        process->kill();
    for (QProcess *process : processes)
        process->waitForFinished();
}

QString FfmpegMediaProcessRunner::executablePath(const QString &name) {
#ifdef Q_OS_WIN
    const QString bundled = QDir(QCoreApplication::applicationDirPath()).filePath(name + ".exe");
    if (QFileInfo(bundled).isFile())
        return bundled;
#endif
    return QStandardPaths::findExecutable(name);
}

void FfmpegMediaProcessRunner::probeAudio(const QString &path, QObject *context, ProbeCompletion completion) {
    const QString executable = executablePath("ffprobe");
    if (executable.isEmpty()) {
        QMetaObject::invokeMethod(context, [completion] {
            completion({0, tr("Could not find ffprobe. Install FFmpeg to import songs.")});
        }, Qt::QueuedConnection);
        return;
    }

    auto *process = new QProcess(&m_processes);
    QObject::connect(context, &QObject::destroyed, process, &QProcess::kill);
    QObject::connect(process, &QProcess::errorOccurred, process, [process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            process->deleteLater();
    });
    QObject::connect(process, &QProcess::errorOccurred, context, [completion](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            completion({0, tr("Could not start ffprobe.")});
    });
    QObject::connect(process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), process, &QObject::deleteLater);
    QObject::connect(process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), context,
                     [process, path, completion](int code, QProcess::ExitStatus status) {
        const qint64 duration = code == 0 && status == QProcess::NormalExit
                                ? audioDuration(process->readAllStandardOutput()) : 0;
        if (duration > 0)
            completion({duration, {}});
        else
            completion({0, tr("Could not read the audio duration of %1.").arg(QFileInfo(path).fileName())});
    });
    process->setStandardErrorFile(QProcess::nullDevice());
    process->start(executable, {"-v", "error", "-protocol_whitelist", "file", "-select_streams", "a:0",
                               "-show_entries", "stream=duration:format=duration", "-of", "json", path});
}

void FfmpegMediaProcessRunner::probeVideo(const QString &path, const QString &thumbnailPath,
                                          QObject *context, ProbeCompletion completion) {
    const QString ffprobe = executablePath("ffprobe");
    if (ffprobe.isEmpty()) {
        QMetaObject::invokeMethod(context, [completion] {
            completion({0, tr("Could not find ffprobe. Install FFmpeg to import video clips.")});
        }, Qt::QueuedConnection);
        return;
    }

    auto *process = new QProcess(&m_processes);
    QObject::connect(context, &QObject::destroyed, process, &QProcess::kill);
    QObject::connect(process, &QProcess::errorOccurred, process, [process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            process->deleteLater();
    });
    QObject::connect(process, &QProcess::errorOccurred, context, [completion](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            completion({0, tr("Could not start ffprobe.")});
    });
    QObject::connect(process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), process, &QObject::deleteLater);
    QObject::connect(process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), context,
                     [this, process, path, thumbnailPath, context, completion](int code, QProcess::ExitStatus status) {
        const qint64 duration = code == 0 && status == QProcess::NormalExit
                                ? audioDuration(process->readAllStandardOutput()) : 0;
        if (duration <= 0) {
            completion({0, tr("Could not read the video duration of %1.").arg(QFileInfo(path).fileName())});
            return;
        }
        const QString ffmpeg = executablePath("ffmpeg");
        if (thumbnailPath.isEmpty() || ffmpeg.isEmpty()) {
            completion({duration, {}});
            return;
        }
        auto *thumb = new QProcess(&m_processes);
        QObject::connect(context, &QObject::destroyed, thumb, &QProcess::kill);
        QObject::connect(thumb, &QProcess::errorOccurred, thumb, [thumb](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart)
                thumb->deleteLater();
        });
        QObject::connect(thumb, &QProcess::errorOccurred, context, [completion, duration](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart)
                completion({duration, {}});
        });
        QObject::connect(thumb, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), thumb, &QObject::deleteLater);
        QObject::connect(thumb, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), context,
                         [completion, duration](int, QProcess::ExitStatus) {
            completion({duration, {}});
        });
        thumb->setStandardErrorFile(QProcess::nullDevice());
        thumb->start(ffmpeg, {"-v", "error", "-nostdin", "-y", "-protocol_whitelist", "file",
                              "-i", path, "-frames:v", "1", "-vf", "scale='min(512,iw)':-2", thumbnailPath});
    });
    process->setStandardErrorFile(QProcess::nullDevice());
    process->start(ffprobe, {"-v", "error", "-protocol_whitelist", "file", "-select_streams", "v:0",
                             "-show_entries", "stream=duration:format=duration", "-of", "json", path});
}
