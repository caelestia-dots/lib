#include <qbytearray.h>
#include <qdatetime.h>
#include <qdir.h>
#include <qdiriterator.h>
#include <qfile.h>
#include <qfileinfo.h>
#include <qfuture.h>
#include <qhash.h>
#include <qlist.h>
#include <qsignalspy.h>
#include <qstring.h>
#include <qstringlist.h>
#include <qtemporarydir.h>
#include <qtest.h>

#include <algorithm>
#include <memory>
#include <utility>

#include "caelestia/dots/applier.hpp"
#include "caelestia/dots/check.hpp"
#include "caelestia/dots/config.hpp"
#include "caelestia/dots/generator.hpp"
#include "caelestia/dots/manifest.hpp"
#include "caelestia/dots/plan.hpp"
#include "caelestia/dots/state.hpp"
#include "common.hpp"
#include "fakebackend.hpp"
#include "fixture.hpp"

using namespace caelestia::dots;
using caelestia::packages::Mode;
using Qt::StringLiterals::operator""_ba;
using Qt::StringLiterals::operator""_s;

namespace {

QByteArray manifestText(const QStringList& packages, const QStringList& files) {
    QStringList quoted;
    for (const auto& name : packages)
        quoted << u"\"%1\""_s.arg(name);
    QString text = u"version = 1\npackages = [%1]\n\n[[groups]]\nname = \"shell\"\ndefault = [\"foot\"]\nmin = 1\n"
                   "max = 1\n[[groups.members]]\nname = \"foot\"\n"_s.arg(quoted.join(u", "_s));
    for (const auto& file : files)
        text += u"[[groups.members.entries]]\nsrc = \"%1\"\ndest = \"$HOME/.config/idem/%1\"\n"_s.arg(file);
    return text.toUtf8();
}

QString describe(const FileChange& change) {
    return change.repoPath + u">"_s + change.dest;
}

QStringList describe(const QList<FileChange>& changes) {
    QStringList lines;
    for (const auto& change : changes)
        lines << describe(change);
    return lines;
}

QStringList describe(const Plan& plan) {
    return {
        plan.revision,
        plan.enabled.join(u','),
        plan.aurHelpersToInstall.join(u','),
        plan.packagesToInstall.join(u','),
        plan.packagesToRemove.join(u','),
        describe(plan.place).join(u','),
        describe(plan.conflicts).join(u','),
        describe(plan.deletedChanged).join(u','),
        plan.deletes.join(u','),
        plan.stale.join(u','),
        plan.untracked.join(u','),
        describe(plan.remap).join(u','),
        plan.warnings.join(u','),
        QString::number(plan.packagesSupported),
        QString::number(plan.hooks == Hooks{}),
    };
}

QStringList describe(const Generator::Reconcile& reconcile) {
    QStringList lines;
    for (const auto& group : reconcile.newGroups)
        lines << u"new-group:"_s + group.name;
    for (auto it = reconcile.newMembers.cbegin(); it != reconcile.newMembers.cend(); ++it)
        lines << u"new-member:%1:%2"_s.arg(it.key(), it.value().join(u','));
    for (const auto& group : reconcile.removedGroups)
        lines << u"removed-group:"_s + group;
    for (auto it = reconcile.removedMembers.cbegin(); it != reconcile.removedMembers.cend(); ++it)
        lines << u"removed-member:%1:%2"_s.arg(it.key(), it.value().join(u','));
    lines.sort();
    return lines;
}

struct FileInfo {
    QByteArray bytes;
    QDateTime modified;

    bool operator==(const FileInfo&) const = default;
};

struct Outcome {
    QHash<QString, QByteArray> files;
    QHash<QString, QString> deployed;
    QHash<QString, QStringList> packages;
    QStringList installed;

    bool operator==(const Outcome&) const = default;
};

struct Env {
    FixtureRepo repo;
    QTemporaryDir tmp;
    FakeBackend backend;
    QString home = QDir::homePath();
    QString cloneDir = tmp.filePath(u"clone"_s);
    QString statePath = tmp.filePath(u"state.json"_s);

    Env() { backend.tracking = true; }

    [[nodiscard]] QString dest(const QString& name) const { return home + u"/.config/idem/"_s + name; }

    [[nodiscard]] SourceSpec spec() const { return { .url = repo.remote, .branch = u"main"_s }; }

    QString commit(const QStringList& packages, const QHash<QString, QByteArray>& files) {
        auto all = files;
        all.insert(u"manifest.toml"_s, manifestText(packages, files.keys()));
        for (const auto& name : std::as_const(m_dropped))
            all.insert(name, QByteArray());
        return repo.commit(all, u"commit"_s);
    }

    void drop(const QString& name) { m_dropped << name; }

    [[nodiscard]] Config config(const QStringList& packages, const QStringList& files) const {
        const auto parsed = parseManifest(QString::fromUtf8(manifestText(packages, files)));
        auto result = Generator(parsed).defaults();
        result.source = spec();
        return result;
    }

    [[nodiscard]] CheckResult check(const Config& config) {
        auto future = checkForUpdates(config, &backend, cloneDir, statePath);
        future.waitForFinished();
        return future.result();
    }

    [[nodiscard]] QPair<bool, QString> apply(const CheckResult& result) {
        Applier applier(result.plan, result.source, result.state, &backend, Mode::Unattended,
            result.state.appliedRev.isEmpty() ? Applier::Phase::Install : Applier::Phase::Update, statePath);
        QSignalSpy finished(&applier, &Applier::finished);
        applier.start();
        if (!finished.wait(30000))
            return { false, u"timeout"_s };
        return { finished.at(0).at(0).toBool(), finished.at(0).at(1).toString() };
    }

    [[nodiscard]] QHash<QString, FileInfo> snapshot() const {
        QHash<QString, FileInfo> files;
        QDirIterator it(home + u"/.config/idem"_s, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const auto path = it.next();
            files.insert(path, { .bytes = readFileBytes(path), .modified = it.fileInfo().lastModified() });
        }
        return files;
    }

    [[nodiscard]] Outcome outcome() const {
        Outcome result;
        const auto files = snapshot();
        for (auto it = files.cbegin(); it != files.cend(); ++it)
            result.files.insert(QDir(home).relativeFilePath(it.key()), it.value().bytes);
        const auto state = loadState(statePath);
        for (auto it = state.deployedFiles.cbegin(); it != state.deployedFiles.cend(); ++it)
            result.deployed.insert(QDir(home).relativeFilePath(it.key()), it.value());
        for (auto it = state.packages.cbegin(); it != state.packages.cend(); ++it) {
            QStringList names;
            for (const auto& package : it.value())
                names << package.name;
            result.packages.insert(it.key(), names);
        }
        result.installed = backend.installedPackages.keys();
        result.installed.sort();
        return result;
    }

    [[nodiscard]] static QByteArray readFileBytes(const QString& path) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

private:
    QStringList m_dropped;
};

} // namespace

class TestIdempotency : public QObject {
    Q_OBJECT

private slots:

    void checkTwiceIsIdentical() {
        Env env;
        env.commit({ u"base"_s }, { { u"foot.ini"_s, "a"_ba } });
        const auto config = env.config({ u"base"_s }, { u"foot.ini"_s });

        const auto first = env.check(config);
        const auto headAfterFirst = first.source->head();
        const bool stateAfterFirst = QFile::exists(env.statePath);
        const auto second = env.check(config);

        QCOMPARE(second.tipRev, first.tipRev);
        QCOMPARE(second.appliedRev, first.appliedRev);
        QCOMPARE(second.subjects, first.subjects);
        QCOMPARE(describe(second.plan), describe(first.plan));
        QCOMPARE(describe(second.reconcile), describe(first.reconcile));
        QCOMPARE(second.source->head(), headAfterFirst);
        QCOMPARE(QFile::exists(env.statePath), stateAfterFirst);
        QVERIFY(!stateAfterFirst);
    }

    void checkTwiceWithStateLeavesStateBytes() {
        Env env;
        const auto rev = env.commit({ u"base"_s }, { { u"foot.ini"_s, "a"_ba } });
        const auto config = env.config({ u"base"_s }, { u"foot.ini"_s });
        const auto applied = env.check(config);
        QVERIFY(env.apply(applied).first);
        const auto bytes = Env::readFileBytes(env.statePath);
        QVERIFY(!bytes.isEmpty());

        const auto first = env.check(config);
        const auto second = env.check(config);

        QCOMPARE(first.appliedRev, rev);
        QCOMPARE(describe(second.plan), describe(first.plan));
        QCOMPARE(second.source->head(), first.source->head());
        QCOMPARE(Env::readFileBytes(env.statePath), bytes);
    }

    void applyThenCheckIsUpToDate() {
        Env env;
        env.commit({ u"base"_s }, { { u"foot.ini"_s, "a"_ba } });
        const auto config = env.config({ u"base"_s }, { u"foot.ini"_s });

        const auto first = env.check(config);
        QVERIFY(!first.plan.isEmpty());
        const auto applied = env.apply(first);
        QVERIFY2(applied.first, qPrintable(applied.second));
        const auto second = env.check(config);

        QVERIFY(second.plan.isEmpty());
        QVERIFY(describe(second.reconcile).isEmpty());
        QCOMPARE(second.appliedRev, second.tipRev);
        QCOMPARE(Env::readFileBytes(env.dest(u"foot.ini"_s)), "a"_ba);
    }

    void applyingAgainChangesNothing() {
        Env env;
        env.commit({ u"base"_s }, { { u"foot.ini"_s, "a"_ba } });
        const auto config = env.config({ u"base"_s }, { u"foot.ini"_s });
        QVERIFY(env.apply(env.check(config)).first);
        const auto second = env.check(config);
        QVERIFY(second.plan.isEmpty());
        const auto before = env.snapshot();
        const auto stateBytes = Env::readFileBytes(env.statePath);
        const auto installs = env.backend.installCalls;
        const auto removes = env.backend.removeCalls;
        const auto marks = env.backend.markCalls;
        QTest::qWait(20);

        const auto applied = env.apply(second);

        QVERIFY2(applied.first, qPrintable(applied.second));
        QCOMPARE(env.backend.installCalls, installs);
        QCOMPARE(env.backend.removeCalls, removes);
        QCOMPARE(env.backend.markCalls, marks);
        QVERIFY(env.snapshot() == before);
        const auto files = env.snapshot().keys();
        QVERIFY(std::ranges::none_of(files, [](const QString& path) {
            return path.endsWith(u".new"_s);
        }));
        QCOMPARE(Env::readFileBytes(env.statePath), stateBytes);
    }

    void updateRoundTripConverges() {
        Env env;
        env.commit({ u"base"_s, u"gone"_s }, { { u"foot.ini"_s, "a"_ba }, { u"old.conf"_s, "o"_ba } });
        const auto configA = env.config({ u"base"_s, u"gone"_s }, { u"foot.ini"_s, u"old.conf"_s });
        QVERIFY(env.apply(env.check(configA)).first);
        QCOMPARE(env.backend.installedPackages.size(), 2);

        env.drop(u"old.conf"_s);
        env.commit({ u"base"_s, u"extra"_s }, { { u"foot.ini"_s, "b"_ba }, { u"new.conf"_s, "n"_ba } });
        const auto update = env.check(configA);
        QVERIFY(!update.plan.isEmpty());
        const auto applied = env.apply(update);
        QVERIFY2(applied.first, qPrintable(applied.second));

        QCOMPARE(Env::readFileBytes(env.dest(u"foot.ini"_s)), "b"_ba);
        QCOMPARE(Env::readFileBytes(env.dest(u"new.conf"_s)), "n"_ba);
        QVERIFY(!QFile::exists(env.dest(u"old.conf"_s)));
        auto names = env.backend.installedPackages.keys();
        names.sort();
        QCOMPARE(names, (QStringList{ u"base"_s, u"extra"_s }));

        const auto settled = env.check(configA);
        QVERIFY(settled.plan.isEmpty());
        QVERIFY(describe(settled.reconcile).isEmpty());
        QCOMPARE(settled.appliedRev, settled.tipRev);

        const auto before = env.snapshot();
        const auto stateBytes = Env::readFileBytes(env.statePath);
        const auto installs = env.backend.installCalls;
        const auto removes = env.backend.removeCalls;
        const auto marks = env.backend.markCalls;
        QTest::qWait(20);
        QVERIFY(env.apply(settled).first);
        QCOMPARE(env.backend.installCalls, installs);
        QCOMPARE(env.backend.removeCalls, removes);
        QCOMPARE(env.backend.markCalls, marks);
        QVERIFY(env.snapshot() == before);
        QCOMPARE(Env::readFileBytes(env.statePath), stateBytes);
    }

    void failedApplyConverges() {
        const QStringList files{ u"a.conf"_s, u"blocker/z.conf"_s };
        const QHash<QString, QByteArray> contents{ { u"a.conf"_s, "a"_ba }, { u"blocker/z.conf"_s, "z"_ba } };

        Outcome failedThenFixed;
        {
            Env env;
            env.commit({ u"base"_s }, contents);
            const auto config = env.config({ u"base"_s }, files);
            writeFile(env.dest(u"blocker"_s), "in the way");

            const auto failed = env.apply(env.check(config));
            QVERIFY(!failed.first);
            QVERIFY(QFile::remove(env.dest(u"blocker"_s)));

            const auto retry = env.check(config);
            const auto applied = env.apply(retry);
            QVERIFY2(applied.first, qPrintable(applied.second));
            failedThenFixed = env.outcome();
        }

        Outcome clean;
        {
            Env env;
            env.commit({ u"base"_s }, contents);
            const auto config = env.config({ u"base"_s }, files);
            const auto applied = env.apply(env.check(config));
            QVERIFY2(applied.first, qPrintable(applied.second));
            clean = env.outcome();
        }

        QCOMPARE(failedThenFixed.files, clean.files);
        QCOMPARE(failedThenFixed.deployed, clean.deployed);
        QCOMPARE(failedThenFixed.packages, clean.packages);
        QCOMPARE(failedThenFixed.installed, clean.installed);
        QVERIFY(!clean.files.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestIdempotency)
#include "idempotency_test.moc"
