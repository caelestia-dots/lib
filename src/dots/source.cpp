#include "caelestia/dots/source.hpp"

#include <qdir.h>
#include <qfileinfo.h>
#include <qprocess.h>

#include <tuple>
#include <utility>

#include "util.hpp"

namespace caelestia::dots {

namespace {

using Qt::StringLiterals::operator""_s;

constexpr int k_gitTimeoutMs = 600000;

} // namespace

Source::Source(SourceSpec spec, QString dir)
    : m_spec(std::move(spec))
    , m_dir(std::move(dir)) {}

const QString& Source::dir() const {
    return m_dir;
}

bool Source::exists() const {
    return QFileInfo(m_dir + u"/.git"_s).isDir();
}

void Source::ensure() {
    if (exists()) {
        if (QString::fromUtf8(git({ u"remote"_s, u"get-url"_s, u"origin"_s })).trimmed() == m_spec.url) {
            std::ignore = git({ u"fetch"_s, u"--prune"_s, u"origin"_s, m_spec.branch });
            return;
        }
        if (!QDir(m_dir).removeRecursively())
            fail<SourceError>(u"Cannot remove "_s + m_dir);
    }

    QDir().mkpath(QDir::cleanPath(m_dir + u"/.."_s));
    std::ignore = run({ u"clone"_s, u"--branch"_s, m_spec.branch, m_spec.url, m_dir });
}

QString Source::tip() const {
    return QString::fromUtf8(git({ u"rev-parse"_s, u"origin/"_s + m_spec.branch })).trimmed();
}

QString Source::head() const {
    return QString::fromUtf8(git({ u"rev-parse"_s, u"HEAD"_s })).trimmed();
}

bool Source::hasRev(const QString& rev) const {
    try {
        std::ignore = git({ u"rev-parse"_s, u"--verify"_s, u"--quiet"_s, rev + u"^{commit}"_s });
        return true;
    } catch (const SourceError&) {
        return false;
    }
}

void Source::checkout(const QString& rev) {
    std::ignore = git({ u"reset"_s, u"--hard"_s, rev });
}

QStringList Source::changedFiles(const QString& a, const QString& b) const {
    return lines(git({ u"diff"_s, u"--name-only"_s, a, b }));
}

QStringList Source::filesAt(const QString& rev, const QString& path) const {
    return lines(git({ u"ls-tree"_s, u"-r"_s, u"--name-only"_s, rev, u"--"_s, path }));
}

QByteArray Source::blobAt(const QString& rev, const QString& path) {
    const auto key = rev + u':' + path;
    auto it = m_blobs.find(key);
    if (it == m_blobs.end())
        it = m_blobs.insert(key, git({ u"show"_s, key }));
    return it.value();
}

QString Source::textAt(const QString& rev, const QString& path) const {
    return QString::fromUtf8(git({ u"show"_s, rev + u':' + path }));
}

QStringList Source::subjectsBetween(const QString& a, const QString& b) const {
    return lines(git({ u"log"_s, u"--format=%s"_s, a + u".."_s + b }));
}

QString Source::workingPath(const QString& rel) const {
    return m_dir + u'/' + rel;
}

QByteArray Source::git(const QStringList& args) const {
    return run(QStringList{ u"-C"_s, m_dir, u"-c"_s, u"core.quotePath=false"_s } + args);
}

QByteArray Source::run(const QStringList& args) {
    QProcess process;
    process.setStandardInputFile(QProcess::nullDevice());
    process.start(u"git"_s, args);

    const auto description = u"git "_s + args.join(u' ');
    if (!process.waitForFinished(k_gitTimeoutMs)) {
        if (process.state() == QProcess::NotRunning)
            fail<SourceError>(description + u" failed to start"_s);
        process.kill();
        process.waitForFinished();
        fail<SourceError>(description + u" timed out"_s);
    }

    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        const auto err = QString::fromUtf8(process.readAllStandardError()).trimmed();
        fail<SourceError>(err.isEmpty() ? description + u" failed"_s : err);
    }
    return process.readAllStandardOutput();
}

QStringList Source::lines(const QByteArray& out) {
    return QString::fromUtf8(out).split(u'\n', Qt::SkipEmptyParts);
}

} // namespace caelestia::dots
