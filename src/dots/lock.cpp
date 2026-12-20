#include "lock.hpp"

#include <qdir.h>
#include <qfileinfo.h>

#include "caelestia/dots/source.hpp"
#include "util.hpp"

namespace caelestia::dots {

std::unique_ptr<QLockFile> acquireCloneLock(const QString& cloneDir) {
    const auto path = QDir::cleanPath(QFileInfo(cloneDir).absoluteFilePath()) + QStringLiteral(".lock");
    if (!QDir().mkpath(QFileInfo(path).absolutePath()))
        fail<SourceError>(QStringLiteral("Cannot create directory for %1").arg(path));

    auto lock = std::make_unique<QLockFile>(path);
    lock->setStaleLockTime(0);
    if (lock->tryLock(0))
        return lock;
    if (lock->error() != QLockFile::LockFailedError)
        fail<SourceError>(QStringLiteral("Cannot lock %1").arg(path));
    return nullptr;
}

} // namespace caelestia::dots
