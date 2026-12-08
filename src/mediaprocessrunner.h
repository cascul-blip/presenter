#pragma once

#include <QCoreApplication>
#include <QObject>
#include <QString>

#include <functional>

#include "projectstore.h"

class MediaProcessRunner {
public:
    struct ProbeResult {
        qint64 durationUs = 0;
        QString error;
    };

    using ProbeCompletion = std::function<void(ProbeResult)>;

    struct ExportRequest {
        ProjectStore::Project project;
        Timeline::Derived timeline;
        QString destination;
    };

    struct ExportResult {
        QString error;
        bool cancelled = false;
    };

    using ExportProgress = std::function<void(double)>;
    using ExportCompletion = std::function<void(ExportResult)>;
    using CancelExport = std::function<bool()>;

    virtual ~MediaProcessRunner() = default;
    // Probe a local audio file asynchronously. Destroying context cancels the probe.
    virtual void probeAudio(const QString &path, QObject *context, ProbeCompletion completion) = 0;
    // Probe a local video file asynchronously and optionally extract a thumbnail frame.
    virtual void probeVideo(const QString &path, const QString &thumbnailPath, QObject *context,
                            ProbeCompletion completion) = 0;
    // Report to context's thread. Destroying context cancels the export. Cancel returns true
    // if accepted and completion follows once the worker has cleaned up.
    virtual CancelExport renderVideo(ExportRequest request, QObject *context, ExportProgress progress,
                                     ExportCompletion completion) = 0;
};

class FfmpegMediaProcessRunner : public MediaProcessRunner {
    Q_DECLARE_TR_FUNCTIONS(FfmpegMediaProcessRunner)

public:
    ~FfmpegMediaProcessRunner() override;
    void probeAudio(const QString &path, QObject *context, ProbeCompletion completion) override;
    void probeVideo(const QString &path, const QString &thumbnailPath, QObject *context,
                    ProbeCompletion completion) override;

    CancelExport renderVideo(ExportRequest request, QObject *context, ExportProgress progress,
                             ExportCompletion completion) override;

private:
    static QString executablePath(const QString &name);
    void cancelExports();
    QObject m_processes;
    QObject m_exports;
};
