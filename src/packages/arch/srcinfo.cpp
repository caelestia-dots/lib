#include "srcinfo.hpp"

#include <qprocess.h>

#include <stdexcept>

namespace caelestia::packages {

using Qt::StringLiterals::operator""_s;

SrcInfo parseSrcInfo(const QString& text) {
    SrcInfo info;
    QString epoch;
    QString pkgver;
    QString pkgrel;
    const auto lines = text.split(u'\n');
    for (const auto& line : lines) {
        const auto split = line.indexOf(u'=');
        if (split < 0)
            continue;

        const auto key = line.first(split).trimmed();
        const auto value = line.sliced(split + 1).trimmed();
        if (key == u"pkgname")
            info.names << value;
        else if (key == u"depends")
            info.depends << value;
        else if (key == u"epoch")
            epoch = value;
        else if (key == u"pkgver")
            pkgver = value;
        else if (key == u"pkgrel")
            pkgrel = value;
    }

    if (!pkgver.isEmpty() && !pkgrel.isEmpty())
        info.version = (epoch.isEmpty() ? QString() : epoch + u':') + pkgver + u'-' + pkgrel;
    return info;
}

SrcInfo readSrcInfo(const QString& dir, int timeoutMs) {
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert(u"LC_ALL"_s, u"C"_s);

    QProcess process;
    process.setWorkingDirectory(dir);
    process.setProcessEnvironment(env);
    process.setStandardInputFile(QProcess::nullDevice());
    process.start(u"makepkg"_s, { u"--printsrcinfo"_s });

    const bool finished = process.waitForFinished(timeoutMs);
    if (!finished && process.state() != QProcess::NotRunning) {
        process.kill();
        process.waitForFinished();
        throw std::runtime_error((u"Timed out reading PKGBUILD in "_s + dir).toStdString());
    }

    if (!finished || process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        const auto error = QString::fromUtf8(process.readAllStandardError()).trimmed();
        throw std::runtime_error(
            (u"Unable to read PKGBUILD in "_s + dir + u": "_s + (error.isEmpty() ? process.errorString() : error))
                .toStdString());
    }

    return parseSrcInfo(QString::fromUtf8(process.readAllStandardOutput()));
}

} // namespace caelestia::packages
