#pragma once

#include <QObject>
#include <QStringList>

#include "filepicker.h"
#include "projectstore.h"

class QSettings;

class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString projectFolder READ projectFolder NOTIFY projectChanged)
    Q_PROPERTY(QString projectName READ projectName NOTIFY projectChanged)
    Q_PROPERTY(QStringList recentProjects READ recentProjects NOTIFY recentProjectsChanged)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY errorMessageChanged)

public:
    explicit Backend(FilePicker &filePicker, QSettings &settings, QObject *parent = nullptr);

    QString projectFolder() const { return m_project.folder; }
    QString projectName() const;
    QStringList recentProjects() const { return m_recentProjects; }
    QString errorMessage() const { return m_errorMessage; }

    Q_INVOKABLE void newProject();
    Q_INVOKABLE void openProject();
    Q_INVOKABLE void openRecentProject(const QString &folder);
    Q_INVOKABLE void closeProject();

signals:
    void projectChanged();
    void recentProjectsChanged();
    void errorMessageChanged();

private:
    void chooseProjectFolder(bool create);
    void loadProject(const QString &folder, bool create);
    void setErrorMessage(const QString &message);

    FilePicker &m_filePicker;
    QSettings &m_settings;
    ProjectStore::Project m_project;
    QStringList m_recentProjects;
    QString m_errorMessage;
};
