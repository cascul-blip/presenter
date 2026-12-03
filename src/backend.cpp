#include "backend.h"

#include <QDir>
#include <QPointer>
#include <QSettings>

namespace {
constexpr auto recentProjectsKey = "recentProjects";
constexpr qsizetype maxRecentProjects = 10;
}

Backend::Backend(FilePicker &filePicker, QSettings &settings, QObject *parent)
    : QObject(parent), m_filePicker(filePicker), m_settings(settings),
      m_recentProjects(settings.value(recentProjectsKey).toStringList()) {}

QString Backend::projectName() const {
    if (m_project.folder.isEmpty())
        return {};
    const QString name = QDir(m_project.folder).dirName();
    return name.isEmpty() ? m_project.folder : name;
}

void Backend::newProject() {
    chooseProjectFolder(true);
}

void Backend::openProject() {
    chooseProjectFolder(false);
}

void Backend::openRecentProject(const QString &folder) {
    loadProject(folder, false);
}

void Backend::closeProject() {
    setErrorMessage({});
    if (m_project.folder.isEmpty())
        return;
    m_project = {};
    emit projectChanged();
}

void Backend::chooseProjectFolder(bool create) {
    setErrorMessage({});
    FilePicker::Request request;
    request.title = create ? tr("Choose a folder for the New Project") : tr("Open Project Folder");
    m_filePicker.pick(request, [backend = QPointer<Backend>(this), create](FilePicker::Result result) {
        if (!backend)
            return;
        if (!result.error.isEmpty()) {
            backend->setErrorMessage(result.error);
        } else if (!result.urls.isEmpty()) {
            const QUrl url = result.urls.first();
            if (url.isLocalFile())
                backend->loadProject(url.toLocalFile(), create);
            else
                backend->setErrorMessage(tr("Choose a local folder for the Project."));
        }
    });
}

void Backend::loadProject(const QString &folder, bool create) {
    ProjectStore::Project project;
    const QString error = create ? ProjectStore::create(folder, project) : ProjectStore::open(folder, project);
    setErrorMessage(error);
    if (!error.isEmpty())
        return;

    m_project = std::move(project);
    const QStringList previous = m_recentProjects;
    m_recentProjects.removeAll(m_project.folder);
    m_recentProjects.prepend(m_project.folder);
    if (m_recentProjects.size() > maxRecentProjects)
        m_recentProjects.resize(maxRecentProjects);
    if (previous != m_recentProjects) {
        m_settings.setValue(recentProjectsKey, m_recentProjects);
        m_settings.sync();
        emit recentProjectsChanged();
    }
    emit projectChanged();
}

void Backend::setErrorMessage(const QString &message) {
    if (m_errorMessage == message)
        return;
    m_errorMessage = message;
    emit errorMessageChanged();
}
