#include <qdatetime.h>
#include <qdir.h>
#include <qfileinfo.h>
#include <qprocess.h>
#include <qsignalspy.h>
#include <qstandardpaths.h>
#include <qtemporarydir.h>
#include <qtest.h>

#include <sys/stat.h>

#include <functional>
#include <memory>
#include <stdexcept>

#include "archbackend.hpp"
#include "common.hpp"

using namespace caelestia::packages;
using Qt::StringLiterals::operator""_s;

namespace {

constexpr auto k_fakeParu = R"(#!/bin/sh
if [ "$1" = "-Qua" ]; then
    [ -n "$FAKE_AUR_FAIL" ] && { echo "aur down" >&2; exit 2; }
    echo ":: Checking AUR"
    echo "baz 1.0-1 -> 1.1-1"
else
    echo "$*"
fi
echo "$1" >> "$FAKE_LOG"
)";

constexpr auto k_fakeMakepkg = R"sh(#!/bin/sh
[ -f PKGBUILD ] || { echo "no PKGBUILD" >&2; exit 1; }
if [ "$1" = "-fsi" ]; then
    touch "built$(echo "$*" | tr ' ' '-')" built.pkg.tar.zst
    printf '%s' "$PACMAN_AUTH" > auth
    exit 0
fi
echo called >> srcinfo.calls
printf 'pkgbase = loc\n\tpkgver = 3.0\n\tpkgrel = 2\npkgname = loc\npkgname = foo\n'
printf '\tdepends = bar>=1.0\n\tdepends = baz\n'
)sh";

QByteArray desc(const QString& name, const QString& version) {
    return u"%NAME%\n%1\n\n%VERSION%\n%2\n\n%ARCH%\nx86_64\n\n"_s.arg(name, version).toUtf8();
}

} // namespace

class TestArchBackend : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_root;

    [[nodiscard]] QString confPath() const { return m_root.filePath(u"pacman.conf"_s); }

    [[nodiscard]] QString systemDb() const { return m_root.filePath(u"var/lib/pacman"_s); }

    void writeLocal(const QString& name, const QString& version) const {
        writeFile(systemDb() + u"/local/%1-%2/desc"_s.arg(name, version), desc(name, version));
    }

    void writeSyncDb(const QString& dbFile, const QList<std::pair<QString, QString>>& packages) const {
        const auto stage = m_root.filePath(u"stage"_s);
        QVERIFY(QDir(stage).removeRecursively());
        QStringList entries;
        for (const auto& [name, version] : packages) {
            entries << u"%1-%2"_s.arg(name, version);
            writeFile(stage + u"/%1/desc"_s.arg(entries.last()), desc(name, version));
        }

        QVERIFY(QDir().mkpath(QFileInfo(dbFile).absolutePath()));
        QProcess tar;
        tar.start(u"tar"_s, QStringList{ u"-cf"_s, dbFile, u"-C"_s, stage } + entries);
        QVERIFY(tar.waitForFinished());
        QCOMPARE(tar.exitCode(), 0);
    }

private slots:

    void initTestCase() {
        QVERIFY(m_root.isValid());
        if (QStandardPaths::findExecutable(u"pacman-conf"_s).isEmpty() ||
            QStandardPaths::findExecutable(u"tar"_s).isEmpty())
            QSKIP("pacman-conf or tar not available");

        qputenv("XDG_CACHE_HOME", m_root.filePath(u"cache"_s).toUtf8());
        qputenv("FAKE_LOG", m_root.filePath(u"paru.log"_s).toUtf8());

        const auto bin = m_root.filePath(u"bin"_s);
        writeFile(bin + u"/paru"_s, k_fakeParu);
        QVERIFY(::chmod((bin + u"/paru"_s).toUtf8().constData(), 0755) == 0);
        writeFile(bin + u"/makepkg"_s, k_fakeMakepkg);
        QVERIFY(::chmod((bin + u"/makepkg"_s).toUtf8().constData(), 0755) == 0);
        qputenv("PATH", (bin + u':' + qEnvironmentVariable("PATH")).toUtf8());

        writeFile(systemDb() + u"/local/ALPM_DB_VERSION"_s, "9\n");
        writeLocal(u"foo"_s, u"1.0-1"_s);
        writeLocal(u"bar"_s, u"1.0-1"_s);
        writeLocal(u"baz"_s, u"1.0-1"_s);
        writeSyncDb(m_root.filePath(u"repo/test.db"_s), { { u"foo"_s, u"2.0-1"_s }, { u"bar"_s, u"2.0-1"_s } });
        writeSyncDb(systemDb() + u"/sync/test.db"_s, { { u"foo"_s, u"1.5-1"_s } });
        QFile systemSync(systemDb() + u"/sync/test.db"_s);
        QVERIFY(systemSync.open(QIODevice::ReadWrite));
        QVERIFY(systemSync.setFileTime(QDateTime::currentDateTime().addSecs(-3600), QFileDevice::FileModificationTime));

        writeFile(confPath(), QStringLiteral(R"([options]
RootDir = %1
DBPath = %1/var/lib/pacman/
SigLevel = Never
Architecture = x86_64
IgnorePkg = bar

[test]
Server = file://%1/repo
)")
                                  .arg(m_root.path())
                                  .toUtf8());
    }

    void createRequiresConfig() {
        QVERIFY(!ArchBackend::create(Mode::Unattended, this, m_root.filePath(u"missing.conf"_s)));
        QVERIFY(ArchBackend::create(Mode::Unattended, this, confPath()));
    }

    void storesMode() {
        const auto* const b = ArchBackend::create(Mode::Terminal, this, confPath());
        QVERIFY(b);
        QCOMPARE(b->mode(), Mode::Terminal);
        QVERIFY(b->capabilities().testFlag(Capability::LocalPackages));
        QVERIFY(b->capabilities().testFlag(Capability::InstallReason));
    }

    void packageTravelsThroughVariant() {
        const QList<Package> list{ { .name = u"a"_s, .version = u"1"_s, .source = u"local"_s } };
        const QHash<QString, QList<Package>> hash{ { u"k"_s, list } };
        const auto roundTrip = QVariant::fromValue(hash).value<QHash<QString, QList<Package>>>();
        QVERIFY(roundTrip == hash);
    }

    void capabilitiesReflectHelper() {
        const auto* const backend = ArchBackend::create(Mode::Unattended, this, confPath());
        QVERIFY(backend);
        QCOMPARE(backend->name(), u"Arch"_s);
        const auto caps = backend->capabilities();
        QVERIFY(caps.testFlag(Capability::ListInstalled));
        QVERIFY(caps.testFlag(Capability::ListUpdates));
        QVERIFY(caps.testFlag(Capability::Install));
        QVERIFY(caps.testFlag(Capability::Remove));
        QVERIFY(caps.testFlag(Capability::Upgrade));
        QVERIFY(caps.testFlag(Capability::ManageForeign));
    }

    void coldCacheSeedsFromSystemSyncDb() {
        const auto* const backend = ArchBackend::create(Mode::Unattended, this, confPath());
        QVERIFY(backend);
        auto future = backend->updates(false);
        future.waitForFinished();

        const auto check = future.result();
        QVERIFY(check.warnings.isEmpty());
        QCOMPARE(check.updates.size(), 1);
        QCOMPARE(check.updates[0].package.name, u"foo"_s);
        QCOMPARE(check.updates[0].newVersion, u"1.5-1"_s);

        const QFileInfo seeded(m_root.filePath(u"cache/caelestia/packages/alpm/sync/test.db"_s));
        QVERIFY(seeded.exists());
        QCOMPARE(seeded.lastModified(), QFileInfo(systemDb() + u"/sync/test.db"_s).lastModified());
    }

    void refreshDownloadsSyncDb() {
        const auto* const backend = ArchBackend::create(Mode::Unattended, this, confPath());
        QVERIFY(backend);
        const auto staleLock = m_root.filePath(u"cache/caelestia/packages/alpm/db.lck"_s);
        writeFile(staleLock, "12345\n");

        auto future = backend->updates(true);
        future.waitForFinished();
        QVERIFY(future.result().warnings.isEmpty());
        QVERIFY(!QFileInfo::exists(staleLock));

        const auto dbPath = m_root.filePath(u"cache/caelestia/packages/alpm"_s);
        QVERIFY(QFileInfo::exists(dbPath + u"/sync/test.db"_s));
        QVERIFY(QFileInfo(dbPath + u"/local"_s).isSymLink());
    }

    void updatesMergeRepoAndAur() {
        const auto* const backend = ArchBackend::create(Mode::Unattended, this, confPath());
        QVERIFY(backend);
        QCOMPARE(readFile(m_root.filePath(u"paru.log"_s)).count(u"-Qua"_s), 1);
        auto future = backend->updates(false);
        future.waitForFinished();
        QCOMPARE(readFile(m_root.filePath(u"paru.log"_s)).count(u"-Qua"_s), 1);

        const auto updates = future.result().updates;
        QCOMPARE(updates.size(), 2);
        QCOMPARE(updates[0], (Update{ .package = { .name = u"foo"_s, .version = u"1.0-1"_s, .source = u"test"_s },
                                 .newVersion = u"2.0-1"_s }));
        QCOMPARE(updates[1], (Update{ .package = { .name = u"baz"_s, .version = u"1.0-1"_s, .source = u"aur"_s },
                                 .newVersion = u"1.1-1"_s }));
    }

    void failedAurQueryWarnsAndKeepsCache() {
        const auto* const backend = ArchBackend::create(Mode::Unattended, this, confPath());
        QVERIFY(backend);
        qputenv("FAKE_AUR_FAIL", "1");
        auto future = backend->updates(true);
        future.waitForFinished();
        qunsetenv("FAKE_AUR_FAIL");

        const auto check = future.result();
        QCOMPARE(check.warnings.size(), 1);
        QVERIFY(check.warnings[0].contains(u"aur down"_s));
        QCOMPARE(check.updates.size(), 2);
        QCOMPARE(check.updates[1].package.name, u"baz"_s);
    }

    void failedRefreshWarnsAndKeepsDbs() {
        const auto badConf = m_root.filePath(u"bad.conf"_s);
        writeFile(badConf, readFile(confPath()).replace(u"/repo"_s, u"/missing"_s).toUtf8());
        const auto* const backend = ArchBackend::create(Mode::Unattended, this, badConf);
        QVERIFY(backend);
        auto future = backend->updates(true);
        future.waitForFinished();

        const auto check = future.result();
        QCOMPARE(check.warnings.size(), 1);
        QVERIFY(check.warnings[0].startsWith(u"Unable to refresh databases"_s));
        QCOMPARE(check.updates[0].newVersion, u"2.0-1"_s);
    }

    void unusableConfigFailsFuture() {
        const auto brokenConf = m_root.filePath(u"broken.conf"_s);
        writeFile(brokenConf, "[options]\nDBPath = /nonexistent/path\n");
        const auto* const backend = ArchBackend::create(Mode::Unattended, this, brokenConf);
        QVERIFY(backend);
        auto future = backend->installed();
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, future.waitForFinished());
    }

    void installedListsSources() {
        const auto* const backend = ArchBackend::create(Mode::Unattended, this, confPath());
        QVERIFY(backend);
        auto future = backend->installed();
        future.waitForFinished();

        const auto packages = future.result();
        QCOMPARE(packages.size(), 3);
        QCOMPARE(packages[0], (Package{ .name = u"bar"_s, .version = u"1.0-1"_s, .source = u"test"_s }));
        QCOMPARE(packages[1], (Package{ .name = u"baz"_s, .version = u"1.0-1"_s, .source = QString() }));
        QCOMPARE(packages[2], (Package{ .name = u"foo"_s, .version = u"1.0-1"_s, .source = u"test"_s }));
    }

    void lookupFindsInstalled() {
        const auto* const backend = ArchBackend::create(Mode::Unattended, this, confPath());
        QVERIFY(backend);
        auto future = backend->lookup(u"foo"_s);
        future.waitForFinished();
        const QList<Package> expected{ { .name = u"foo"_s, .version = u"1.0-1"_s, .source = u"test"_s } };
        QVERIFY(future.result() == expected);
    }

    void lookupMissingIsEmpty() {
        const auto* const backend = ArchBackend::create(Mode::Unattended, this, confPath());
        QVERIFY(backend);
        auto future = backend->lookup(u"nope"_s);
        future.waitForFinished();
        QVERIFY(future.result().isEmpty());
    }

    void lookupLocalReadsSrcinfo() {
        const auto* const backend = ArchBackend::create(Mode::Unattended, this, confPath());
        QVERIFY(backend);
        const auto dir = m_root.filePath(u"pkg"_s);
        writeFile(dir + u"/PKGBUILD"_s, "");
        auto future = backend->lookup(u"local:"_s + dir);
        future.waitForFinished();
        const QList<Package> expected{
            { .name = u"loc"_s, .version = u"3.0-2"_s, .source = u"local"_s },
            { .name = u"foo"_s, .version = u"3.0-2"_s, .source = u"local"_s },
        };
        QVERIFY(future.result() == expected);
    }

    void lookupLocalUnreadableFails() {
        const auto* const backend = ArchBackend::create(Mode::Unattended, this, confPath());
        QVERIFY(backend);
        const auto dir = m_root.filePath(u"empty"_s);
        QVERIFY(QDir().mkpath(dir));
        auto future = backend->lookup(u"local:"_s + dir);
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, future.waitForFinished());
    }

    void rejectsInvalidNames() {
        const auto* const backend = ArchBackend::create(Mode::Unattended, this, confPath());
        QVERIFY(backend);
        const std::function<std::unique_ptr<Transaction>()> starters[] = {
            [&] {
                return backend->install({});
            },
            [&] {
                return backend->install({ u"--config=/tmp/x"_s });
            },
            [&] {
                return backend->remove({ u"foo"_s, u"-u"_s });
            },
        };
        for (const auto& start : starters) {
            const auto transaction = start();
            QSignalSpy finished(transaction.get(), &Transaction::finished);
            QVERIFY(finished.wait());
            QVERIFY(!transaction->succeeded());
        }
    }

    void installRunsHelper() {
        const auto* const backend = ArchBackend::create(Mode::Unattended, this, confPath());
        QVERIFY(backend);
        const auto transaction = backend->install({ u"foo"_s });
        QSignalSpy finished(transaction.get(), &Transaction::finished);
        QVERIFY(finished.wait());
        QVERIFY(transaction->succeeded());
        QVERIFY(transaction->output().join(u' ').contains(u"--skipreview -S --needed -- foo"_s));
    }

    void installSequencesRepoThenLocal() {
        const auto* const backend = ArchBackend::create(Mode::Unattended, this, confPath());
        QVERIFY(backend);
        const auto dir = m_root.filePath(u"seq"_s);
        writeFile(dir + u"/PKGBUILD"_s, "");
        const auto local = u"local:"_s + dir;
        const auto transaction = backend->install({ u"foo"_s, local });
        QSignalSpy finished(transaction.get(), &Transaction::finished);
        auto future = transaction->result();
        QVERIFY(finished.wait());
        QVERIFY(transaction->succeeded());

        const auto output = transaction->output().join(u'\n');
        QVERIFY(output.contains(u"-S --needed -- foo"_s));
        QVERIFY(output.contains(u"-S --needed --asdeps -- bar baz"_s));
        QVERIFY(output.indexOf(u"-- foo"_s) < output.indexOf(u"--asdeps"_s));
        QVERIFY(QFileInfo::exists(dir + u"/built-fsi---noconfirm---nocolor"_s));
        QVERIFY(!QFileInfo::exists(dir + u"/built.pkg.tar.zst"_s));
        QCOMPARE(readFile(dir + u"/srcinfo.calls"_s), u"called\n"_s);
        QCOMPARE(readFile(dir + u"/auth"_s), u"pkexec"_s);

        future.waitForFinished();
        const auto result = future.result().value<QHash<QString, QList<Package>>>();
        const QList<Package> foo{ { .name = u"foo"_s, .version = u"1.0-1"_s, .source = u"test"_s } };
        QCOMPARE(result.size(), 2);
        QVERIFY(result[u"foo"_s] == foo);
        QVERIFY(result[local] == foo);
    }

    void installLocalTerminalOmitsNoconfirm() {
        const auto* const backend = ArchBackend::create(Mode::Terminal, this, confPath());
        QVERIFY(backend);
        const auto dir = m_root.filePath(u"term"_s);
        writeFile(dir + u"/PKGBUILD"_s, "");
        const auto transaction = backend->install({ u"local:"_s + dir });
        QSignalSpy finished(transaction.get(), &Transaction::finished);
        QVERIFY(finished.wait());
        QVERIFY(transaction->succeeded());
        QVERIFY(QFileInfo::exists(dir + u"/built-fsi"_s));
        QVERIFY(!QFileInfo::exists(dir + u"/built-fsi---noconfirm"_s));
        QCOMPARE(readFile(dir + u"/auth"_s), u"sudo"_s);
    }

    void installDeduplicatesNames() {
        const auto* const backend = ArchBackend::create(Mode::Unattended, this, confPath());
        QVERIFY(backend);
        const auto dir = m_root.filePath(u"dup"_s);
        writeFile(dir + u"/PKGBUILD"_s, "");
        const auto local = u"local:"_s + dir;
        const auto transaction = backend->install({ u"foo"_s, local, u"foo"_s, local });
        QSignalSpy finished(transaction.get(), &Transaction::finished);
        auto future = transaction->result();
        QVERIFY(finished.wait());
        QVERIFY(transaction->succeeded());

        const auto output = transaction->output().join(u'\n');
        QCOMPARE(output.count(u"-S --needed -- foo"_s), 1);
        QCOMPARE(output.count(u"--asdeps"_s), 1);
        future.waitForFinished();
        const auto result = future.result().value<QHash<QString, QList<Package>>>();
        QCOMPARE(result.size(), 2);
    }

    void installLocalWithBadPkgbuildFails() {
        const auto* const backend = ArchBackend::create(Mode::Unattended, this, confPath());
        QVERIFY(backend);
        const auto dir = m_root.filePath(u"nobuild"_s);
        QVERIFY(QDir().mkpath(dir));
        const auto transaction = backend->install({ u"local:"_s + dir });
        QSignalSpy finished(transaction.get(), &Transaction::finished);
        QVERIFY(finished.wait());
        QVERIFY(!transaction->succeeded());
        QVERIFY(transaction->output().join(u' ').contains(u"no PKGBUILD"_s));
    }

    void installRejectsRelativeLocal() {
        const auto* const backend = ArchBackend::create(Mode::Unattended, this, confPath());
        QVERIFY(backend);
        const auto transaction = backend->install({ u"local:pkg"_s });
        QSignalSpy finished(transaction.get(), &Transaction::finished);
        QVERIFY(finished.wait());
        QVERIFY(!transaction->succeeded());
        QVERIFY(transaction->output().join(u' ').contains(u"Invalid package name"_s));
    }

    void installResultIsKeyedByRequest() {
        const auto* const backend = ArchBackend::create(Mode::Unattended, this, confPath());
        QVERIFY(backend);
        const auto transaction = backend->install({ u"foo"_s, u"nope"_s });
        QSignalSpy finished(transaction.get(), &Transaction::finished);
        auto future = transaction->result();
        QVERIFY(finished.wait());
        future.waitForFinished();
        const auto result = future.result().value<QHash<QString, QList<Package>>>();
        QCOMPARE(result.size(), 2);
        QVERIFY(result.contains(u"foo"_s));
        QVERIFY(result[u"nope"_s].isEmpty());
    }

    void markRunsDatabaseOp() {
        const auto* const backend = ArchBackend::create(Mode::Unattended, this, confPath());
        QVERIFY(backend);
        const auto transaction = backend->mark({ u"foo"_s }, InstallReason::Dependency);
        QSignalSpy finished(transaction.get(), &Transaction::finished);
        QVERIFY(finished.wait());
        QVERIFY(transaction->succeeded());
        QVERIFY(transaction->output().join(u' ').contains(u"-D --asdeps -- foo"_s));
    }

    void markExplicitRunsDatabaseOp() {
        const auto* const backend = ArchBackend::create(Mode::Unattended, this, confPath());
        QVERIFY(backend);
        const auto transaction = backend->mark({ u"foo"_s }, InstallReason::Explicit);
        QSignalSpy finished(transaction.get(), &Transaction::finished);
        QVERIFY(finished.wait());
        QVERIFY(transaction->succeeded());
        QVERIFY(transaction->output().join(u' ').contains(u"-D --asexplicit -- foo"_s));
    }

    void markRejectsEmptyAndInvalidNames() {
        const auto* const backend = ArchBackend::create(Mode::Unattended, this, confPath());
        QVERIFY(backend);
        for (const auto& names : { QStringList{}, QStringList{ u"-x"_s } }) {
            const auto transaction = backend->mark(names, InstallReason::Dependency);
            QSignalSpy finished(transaction.get(), &Transaction::finished);
            QVERIFY(finished.wait());
            QVERIFY(!transaction->succeeded());
            QVERIFY(!transaction->output().contains(u"--asdeps"_s));
        }
    }
};

QTEST_GUILESS_MAIN(TestArchBackend)
#include "arch_test.moc"
