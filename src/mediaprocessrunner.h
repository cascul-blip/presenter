#pragma once

#include <QCoreApplication>
#include <QObject>
#include <QString>

#include <functional>

class MediaProcessRunner {
public:
    struct ProbeResult {
        qint64 durationUs = 0;
        QString error;
    };

    using ProbeCompletion = std::function<void(ProbeResult)>;

    virtual ~MediaProcessRunner() = default;
    // Probe a local audio file asynchronously. Destroying context cancels the probe.
    virtual void probeAudio(const QString &path, QObject *context, ProbeCompletion completion) = 0;
};

class FfmpegMediaProcessRunner : public MediaProcessRunner {
    Q_DECLARE_TR_FUNCTIONS(FfmpegMediaProcessRunner)

public:
    ~FfmpegMediaProcessRunner() override;
    void probeAudio(const QString &path, QObject *context, ProbeCompletion completion) override;

private:
    static QString executablePath(const QString &name);
    QObject m_processes;
};
