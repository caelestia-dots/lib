#include "deployer.hpp"

#include <qbytearray.h>
#include <qdir.h>
#include <qdiriterator.h>
#include <qfile.h>
#include <qfileinfo.h>
#include <qstandardpaths.h>
#include <qtemporaryfile.h>

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <utility>

#include "util.hpp"

namespace caelestia::dots {

namespace {

using Qt::StringLiterals::operator""_s;

constexpr qint64 k_chunkSize = 65536;

void makePath(const QString& path) {
    if (!QDir().mkpath(path))
        fail<DeployError>(u"Failed to create directory "_s + path);
}

QString cleanDirName(const QString& path) {
    return QDir::cleanPath(path + u"/.."_s);
}

} // namespace

Deployer::Deployer(QString root, QStringList protectedDirs)
    : m_root(std::move(root))
    , m_protectedDirs(std::move(protectedDirs)) {
    for (auto& dir : m_protectedDirs)
        dir = QDir::cleanPath(dir);
}

QStringList Deployer::defaultProtected() {
    QStringList dirs{ QDir::homePath() };
    for (const auto location : {
             QStandardPaths::GenericConfigLocation,
             QStandardPaths::GenericDataLocation,
             QStandardPaths::GenericStateLocation,
             QStandardPaths::GenericCacheLocation,
         })
        dirs << QStandardPaths::writableLocation(location);
    for (auto& dir : dirs)
        dir = QDir::cleanPath(dir);
    return dirs;
}

void Deployer::place(const QString& src, const QString& dest) {
    if (QFileInfo(src).isDir())
        placeTree(src, dest);
    else
        placeFile(src, dest);
}

void Deployer::placeTree(const QString& src, const QString& dest) {
    const QFileInfo destInfo(dest);
    if (destInfo.isSymLink() || destInfo.isFile())
        remove(dest);

    makePath(dest);

    const QDir srcDir(src);
    QDirIterator it(
        src, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        const QFileInfo info = it.fileInfo();
        const QString target = dest + u"/"_s + srcDir.relativeFilePath(path);
        if (info.isFile())
            placeFile(path, target);
        else if (info.isDir())
            makePath(target);
    }
}

void Deployer::placeFile(const QString& src, const QString& dest, bool record) {
    const QFileInfo destInfo(dest);
    if (destInfo.isDir() && !destInfo.isSymLink())
        remove(dest);

    const QString parent = destInfo.absolutePath();
    makePath(parent);

    QTemporaryFile temp(parent + u"/XXXXXX"_s);
    temp.setAutoRemove(false);
    if (!temp.open())
        fail<DeployError>(u"Failed to create temporary file in "_s + parent);
    const QString tempPath = temp.fileName();

    const auto abort = [&](const QString& message) {
        temp.close();
        QFile::remove(tempPath);
        fail<DeployError>(message);
    };

    QFile in(src);
    if (!in.open(QIODevice::ReadOnly))
        abort(u"Failed to open "_s + src);
    while (!in.atEnd()) {
        const QByteArray chunk = in.read(k_chunkSize);
        if (chunk.isEmpty() && !in.atEnd())
            abort(u"Failed to read "_s + src);
        if (temp.write(chunk) != chunk.size())
            abort(u"Failed to write "_s + tempPath);
    }
    if (!temp.flush() || !temp.setPermissions(QFile::permissions(src)))
        abort(u"Failed to finalise "_s + tempPath);
    temp.close();

    if (::rename(QFile::encodeName(tempPath).constData(), QFile::encodeName(dest).constData()) != 0) {
        const int err = errno;
        abort(u"Failed to rename "_s + tempPath + u" to "_s + dest + u": "_s + QString::fromLocal8Bit(strerror(err)));
    }

    if (record)
        m_deployedFiles[QDir::cleanPath(dest)] = QDir(m_root).relativeFilePath(src);
}

QString Deployer::writeNew(const QString& src, const QString& dest) {
    const QString path = dest + u".new"_s;
    placeFile(src, path, false);
    return path;
}

void Deployer::remove(const QString& path) {
    const QFileInfo info(path);
    const bool isLeaf = info.isSymLink() || info.isFile();
    if (!isLeaf && !info.isDir())
        return;
    if (isLeaf ? !QFile::remove(path) : !QDir(path).removeRecursively())
        fail<DeployError>(u"Failed to remove "_s + path);
}

void Deployer::pruneEmptyDirs(const QString& start, const QString& stop) const {
    const QString stopDir = QDir::cleanPath(stop);
    QString parent = cleanDirName(start);
    while (parent != stopDir && parent.startsWith(stopDir + u"/"_s) && !m_protectedDirs.contains(parent)) {
        if (!QDir().rmdir(parent))
            break;
        parent = cleanDirName(parent);
    }
}

const QHash<QString, QString>& Deployer::deployedFiles() const {
    return m_deployedFiles;
}

} // namespace caelestia::dots
