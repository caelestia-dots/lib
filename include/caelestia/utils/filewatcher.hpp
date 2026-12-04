#pragma once

#include <qfilesystemwatcher.h>
#include <qobject.h>
#include <qstring.h>

namespace caelestia::utils {

class FileWatcher : public QObject {
    Q_OBJECT

public:
    explicit FileWatcher(QString path, bool createDir = true, QObject* parent = nullptr);

    void watch();

signals:
    void changed();

private:
    void handleFileChanged();
    void handleDirectoryChanged();

    QString m_path;
    QFileSystemWatcher m_watcher;
};

} // namespace caelestia::utils
