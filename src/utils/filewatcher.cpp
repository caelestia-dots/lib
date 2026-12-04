#include "caelestia/utils/filewatcher.hpp"

#include <qdir.h>
#include <qfileinfo.h>

#include <utility>

namespace caelestia::utils {

FileWatcher::FileWatcher(QString path, bool createDir, QObject* parent)
    : QObject(parent)
    , m_path(std::move(path)) {
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, &FileWatcher::handleFileChanged);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, &FileWatcher::handleDirectoryChanged);

    if (createDir)
        QDir().mkpath(QFileInfo(m_path).absolutePath());

    watch();
}

void FileWatcher::watch() {
    const QFileInfo info(m_path);
    const auto dir = info.absolutePath();

    if (QDir(dir).exists() && !m_watcher.directories().contains(dir))
        m_watcher.addPath(dir);

    if (info.exists() && !m_watcher.files().contains(m_path))
        m_watcher.addPath(m_path);
}

void FileWatcher::handleFileChanged() {
    watch(); // Re-add in case the file was replaced
    emit changed();
}

void FileWatcher::handleDirectoryChanged() {
    if (m_watcher.files().contains(m_path))
        return;

    watch();

    if (m_watcher.files().contains(m_path))
        emit changed();
}

} // namespace caelestia::utils
