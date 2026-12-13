#pragma once

#include <qdir.h>
#include <qfile.h>
#include <qfileinfo.h>
#include <qprocess.h>
#include <qstring.h>

#include <tuple>

namespace caelestia::dots {

constexpr int k_supportedVersion = 1;

template <typename Error> [[noreturn]] void fail(const QString& message) {
    throw Error(message.toStdString());
}

inline bool removePath(const QString& path) {
    const QFileInfo info(path);
    if (info.isDir() && !info.isSymLink())
        std::ignore = QDir(path).removeRecursively();
    else
        std::ignore = QFile::remove(path);

    const QFileInfo after(path);
    return !after.exists() && !after.isSymLink();
}

inline QString copyArchive(const QString& from, const QString& to) {
    QProcess cp;
    cp.setStandardInputFile(QProcess::nullDevice());
    cp.start(QStringLiteral("cp"), { QStringLiteral("-a"), QStringLiteral("--"), from, to });
    if (!cp.waitForFinished(-1) || cp.exitStatus() != QProcess::NormalExit || cp.exitCode() != 0)
        return QString::fromUtf8(cp.readAllStandardError()).trimmed();
    return {};
}

} // namespace caelestia::dots
