#include <qdir.h>
#include <qfile.h>
#include <qfileinfo.h>
#include <qprocess.h>
#include <qstring.h>
#include <qtemporarydir.h>
#include <qtest.h>

#include <tuple>

#include "caelestia/dots/legacy.hpp"

using namespace caelestia::dots;
using Qt::StringLiterals::operator""_ba;
using Qt::StringLiterals::operator""_s;

namespace {

void writeFile(const QString& path, const QByteArray& data) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(data);
}

void runGit(const QStringList& args) {
    QProcess git;
    git.start(u"git"_s, args);
    QVERIFY(git.waitForFinished(60000));
    QCOMPARE(git.exitCode(), 0);
}

void initRepo(const QString& path, const QString& url) {
    QDir().mkpath(path);
    runGit({ u"init"_s, u"-q"_s, path });
    runGit({ u"-C"_s, path, u"remote"_s, u"add"_s, u"origin"_s, url });
}

} // namespace

class TestLegacy : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_tmp;
    legacy::Dirs m_dirs;
    QString m_repo;

private slots:

    void init() {
        QVERIFY(m_tmp.isValid());
        const QDir root(QFileInfo(m_tmp.path()).canonicalFilePath());
        m_dirs.home = root.filePath(u"home"_s);
        m_dirs.config = m_dirs.home + u"/.config"_s;
        m_dirs.data = m_dirs.home + u"/.local/share"_s;
        m_repo = m_dirs.data + u"/caelestia"_s;
        QDir().mkpath(m_dirs.config);
        QDir().mkpath(m_dirs.data);
    }

    void cleanup() const { std::ignore = QDir(m_dirs.home).removeRecursively(); }

    void detectFindsRepoThroughSymlink() {
        const auto repo = m_dirs.home + u"/elsewhere/caelestia"_s;
        initRepo(repo, legacy::k_legacyUrl.toString());
        QVERIFY(QFile::link(repo + u"/hypr"_s, m_dirs.config + u"/hypr"_s));
        QDir().mkpath(repo + u"/hypr"_s);

        QCOMPARE(legacy::detect(m_dirs), repo);
    }

    void detectIgnoresOtherRemotes() {
        const auto repo = m_dirs.home + u"/elsewhere/caelestia"_s;
        initRepo(repo, u"https://example.com/other.git"_s);
        QDir().mkpath(repo + u"/hypr"_s);
        QVERIFY(QFile::link(repo + u"/hypr"_s, m_dirs.config + u"/hypr"_s));

        QVERIFY(legacy::detect(m_dirs).isEmpty());
    }

    void dereferenceCopiesContent() {
        const auto repo = m_dirs.home + u"/elsewhere/caelestia"_s;
        initRepo(repo, legacy::k_legacyUrl.toString());
        writeFile(repo + u"/hypr/hyprland.conf"_s, "conf");
        const auto link = m_dirs.config + u"/hypr"_s;
        QVERIFY(QFile::link(repo + u"/hypr"_s, link));
        QCOMPARE(legacy::symlinks(repo, m_dirs), QStringList{ link });

        QVERIFY(legacy::dereference({ link }).isEmpty());

        const QFileInfo info(link);
        QVERIFY(info.isDir());
        QVERIFY(!info.isSymLink());
        QVERIFY(!QFileInfo::exists(link + u".bak"_s));
        QFile file(link + u"/hyprland.conf"_s);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), "conf"_ba);
        QVERIFY(legacy::symlinks(repo, m_dirs).isEmpty());
        QCOMPARE(legacy::toDelete(repo, m_dirs), QStringList{ repo });
    }

    void danglingLinkIsDeletedNotDereferenced() {
        const auto repo = m_dirs.home + u"/elsewhere/caelestia"_s;
        initRepo(repo, legacy::k_legacyUrl.toString());
        const auto link = m_dirs.config + u"/hypr"_s;
        QVERIFY(QFile::link(repo + u"/hypr"_s, link));

        QVERIFY(legacy::detect(m_dirs).isEmpty());
        QCOMPARE(legacy::symlinks(repo, m_dirs), QStringList{ link });
        QVERIFY(legacy::dereference({ link }).isEmpty());
        QVERIFY(QFileInfo(link).isSymLink());
        QCOMPARE(legacy::toDelete(repo, m_dirs), (QStringList{ link, repo }));
    }
};

QTEST_GUILESS_MAIN(TestLegacy)
#include "legacy_test.moc"
