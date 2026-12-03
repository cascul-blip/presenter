#include "backend.h"

#include <QDir>
#include <QPointer>

#include <algorithm>
#include <cmath>

void Backend::startExport() {
    if (!exportReady() || m_choosingExportDestination || m_exportInProgress)
        return;

    m_choosingExportDestination = true;
    m_exportError = false;
    m_exportMessage.clear();
    emit exportChanged();

    FilePicker::Request request;
    request.mode = FilePicker::Mode::SaveFile;
    request.title = tr("Export Video");
    request.initialFolder = projectFolder();
    request.suggestedName = projectName() + ".mp4";
    request.filters = {{tr("MP4 video"), {"*.mp4"}}};
    m_filePicker.pick(request, [backend = QPointer<Backend>(this), session = m_projectSession](FilePicker::Result result) {
        if (!backend)
            return;
        backend->m_choosingExportDestination = false;
        if (session == backend->m_projectSession) {
            if (!result.error.isEmpty()) {
                backend->m_exportMessage = result.error;
                backend->m_exportError = true;
            } else if (!result.urls.isEmpty() && backend->exportReady()) {
                const QString path = result.urls.first().toLocalFile();
                if (QDir::isAbsolutePath(path) && path.endsWith(".mp4", Qt::CaseInsensitive)) {
                    backend->exportTo(path);
                    return;
                }
                backend->m_exportMessage = tr("Choose a local file with the .mp4 extension.");
                backend->m_exportError = true;
            }
        }
        emit backend->exportChanged();
    });
}

void Backend::exportTo(const QString &destination) {
    m_exportInProgress = true;
    m_exportProgress = 0.0;
    emit exportChanged();
    const QPointer<Backend> backend(this);
    m_cancelExport = m_mediaRunner->renderVideo({m_project, m_timeline, destination}, this,
        [backend](double progress) {
            if (!backend || backend->m_exportCancelling || !std::isfinite(progress))
                return;
            const double value = std::clamp(progress, 0.0, 1.0);
            if (value > backend->m_exportProgress) {
                backend->m_exportProgress = value;
                emit backend->exportChanged();
            }
        },
        [backend, destination](MediaProcessRunner::ExportResult result) {
            if (!backend)
                return;
            backend->m_exportInProgress = false;
            backend->m_exportCancelling = false;
            backend->m_cancelExport = {};
            backend->m_exportError = !result.cancelled && !result.error.isEmpty();
            if (result.cancelled) {
                backend->m_exportMessage = tr("Export canceled.");
            } else if (backend->m_exportError) {
                backend->m_exportMessage = tr("Export failed: %1").arg(result.error);
            } else {
                backend->m_exportProgress = 1.0;
                backend->m_exportMessage = tr("Exported %1.").arg(QDir::toNativeSeparators(destination));
            }
            emit backend->exportChanged();
        });
}

void Backend::cancelExport() {
    if (!m_exportInProgress || m_exportCancelling || !m_cancelExport || !m_cancelExport())
        return;
    m_exportCancelling = true;
    emit exportChanged();
}

void Backend::dismissExportMessage() {
    m_exportMessage.clear();
    m_exportError = false;
    emit exportChanged();
}
