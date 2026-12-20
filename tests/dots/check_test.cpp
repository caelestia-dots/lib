#include <qbytearray.h>
#include <qdir.h>
#include <qfile.h>
#include <qfileinfo.h>
#include <qfuture.h>
#include <qlist.h>
#include <qlockfile.h>
#include <qscopeguard.h>
#include <qsemaphore.h>
#include <qstring.h>
#include <qstringlist.h>
#include <qtemporarydir.h>
#include <qtest.h>
#include <qthread.h>
#include <qthreadpool.h>

#include <exception>
#include <memory>
#include <tuple>

#include "caelestia/dots/check.hpp"
#include "caelestia/dots/config.hpp"
#include "caelestia/dots/generator.hpp"
#include "caelestia/dots/manifest.hpp"
#include "caelestia/dots/source.hpp"
#include "caelestia/dots/state.hpp"
#include "fakebackend.hpp"
#include "fixture.hpp"

using namespace caelestia::dots;
using caelestia::packages::Package;
using Qt::StringLiterals::operator""_s;

namespace {

constexpr auto k_v1 = R"(
version = 1
packages = ["base"]

[[groups]]
name = "editor"
default = ["vim"]
min = 1
max = 1
[[groups.members]]
name = "vim"
packages = ["vim"]
)";

constexpr auto k_v2 = R"(
version = 1
packages = ["base"]

[[groups]]
name = "editor"
default = ["vim"]
min = 1
max = 1
[[groups.members]]
name = "vim"
packages = ["vim"]
[[groups.members]]
name = "micro"
packages = ["micro"]

[[groups]]
name = "shell"
default = ["foot"]
min = 1
max = 1
[[groups.members]]
name = "foot"
packages = ["foot"]
)";

Package pkg(const QString& name) {
    return { .name = name, .version = u"1"_s, .source = u"local"_s };
}

QByteArray readAll(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

const QString k_lockHeld = u"Another dots check or apply is running"_s;

struct BlockingBackend : FakeBackend {
    mutable QSemaphore entered;
    mutable QSemaphore gate;

    [[nodiscard]] caelestia::packages::Capabilities capabilities() const override {
        entered.release();
        gate.acquire();
        gate.release();
        return FakeBackend::capabilities();
    }
};

struct HeldLock {
    QLockFile file;

    explicit HeldLock(const QString& cloneDir)
        : file(cloneDir + u".lock"_s) {
        file.setStaleLockTime(0);
    }

    [[nodiscard]] bool take() { return file.tryLock(0); }
};

QString failureOf(const QFuture<CheckResult>& future) {
    try {
        std::ignore = future.result();
    } catch (const SourceError& e) {
        return QString::fromUtf8(e.what());
    }
    return {};
}

void waitQuietly(const QFuture<CheckResult>& future) {
    while (future.isStarted() && !future.isFinished())
        QThread::msleep(1);
}

struct Env {
    FixtureRepo repo;
    QTemporaryDir tmp;
    FakeBackend backend;

    [[nodiscard]] QString cloneDir() const { return tmp.filePath(u"clone"_s); }

    [[nodiscard]] QString statePath() const { return tmp.filePath(u"state.json"_s); }

    [[nodiscard]] SourceSpec spec() const { return { .url = repo.remote, .branch = u"main"_s }; }

    void cloneNow() const { Source(spec(), cloneDir()).ensure(); }

    [[nodiscard]] Config defaults(const char* manifest) const {
        const auto parsed = parseManifest(QString::fromUtf8(manifest));
        auto config = Generator(parsed).defaults();
        config.source = spec();
        return config;
    }

    State applied(const QString& rev) const {
        State state;
        state.appliedRev = rev;
        state.packages[u"base"_s] = { pkg(u"base"_s) };
        state.packages[u"vim"_s] = { pkg(u"vim"_s) };
        saveState(state, statePath());
        return state;
    }

    [[nodiscard]] QFuture<CheckResult> check(const Config& config) {
        return checkForUpdates(config, &backend, cloneDir(), statePath());
    }
};

} // namespace

class TestCheck : public QObject {
    Q_OBJECT

private slots:

    void upToDateHasEmptyPlan() {
        Env env;
        const auto tip = env.repo.commit({ { u"manifest.toml"_s, QByteArray(k_v1) } }, u"first"_s);
        env.cloneNow();
        auto state = env.applied(tip);
        state.enabled = { u"vim"_s };
        saveState(state, env.statePath());

        const auto future = env.check(env.defaults(k_v1));
        QTRY_VERIFY(future.isFinished());
        const auto result = future.result();

        QCOMPARE(result.appliedRev, tip);
        QCOMPARE(result.tipRev, tip);
        QVERIFY(result.subjects.isEmpty());
        QVERIFY(result.plan.isEmpty());
        QCOMPARE(result.plan.revision, tip);
        QVERIFY(result.reconcile.newGroups.isEmpty());
        QVERIFY(result.reconcile.newMembers.isEmpty());
    }

    void reportsSubjectsAndNewComponents() {
        Env env;
        const auto first = env.repo.commit({ { u"manifest.toml"_s, QByteArray(k_v1) } }, u"first"_s);
        env.cloneNow();
        const auto state = env.applied(first);
        env.repo.commit({ { u"a.txt"_s, "a" } }, u"second"_s);
        const auto tip = env.repo.commit({ { u"manifest.toml"_s, QByteArray(k_v2) } }, u"third"_s);

        const auto future = env.check(env.defaults(k_v1));
        QTRY_VERIFY(future.isFinished());
        const auto result = future.result();

        QCOMPARE(result.appliedRev, first);
        QCOMPARE(result.tipRev, tip);
        QCOMPARE(result.subjects, (QStringList{ u"third"_s, u"second"_s }));
        QCOMPARE(result.plan.revision, tip);
        QCOMPARE(result.reconcile.newGroups.size(), 1);
        QCOMPARE(result.reconcile.newGroups.first().name, u"shell"_s);
        QCOMPARE(result.reconcile.newMembers.value(u"editor"_s), QStringList{ u"micro"_s });
        QCOMPARE(result.state, state);
        QCOMPARE(result.state, loadState(env.statePath()));
        QVERIFY(result.source);
        QCOMPARE(result.source->head(), tip);
    }

    void unparseableOldManifestReconcilesNothing() {
        Env env;
        const auto first = env.repo.commit({ { u"manifest.toml"_s, "this is [not toml" } }, u"first"_s);
        env.cloneNow();
        env.applied(first);
        const auto tip = env.repo.commit({ { u"manifest.toml"_s, QByteArray(k_v2) } }, u"second"_s);

        const auto future = env.check(env.defaults(k_v1));
        QTRY_VERIFY(future.isFinished());
        const auto result = future.result();

        QCOMPARE(result.tipRev, tip);
        QCOMPARE(result.subjects, QStringList{ u"second"_s });
        QVERIFY(result.reconcile.newGroups.isEmpty());
        QVERIFY(result.reconcile.newMembers.isEmpty());
        QVERIFY(result.reconcile.removedGroups.isEmpty());
        QVERIFY(result.reconcile.removedMembers.isEmpty());
        QCOMPARE(result.plan.revision, tip);
    }

    void neverWritesState() {
        Env env;
        const auto first = env.repo.commit({ { u"manifest.toml"_s, QByteArray(k_v1) } }, u"first"_s);
        env.cloneNow();

        const auto absent = env.check(env.defaults(k_v1));
        QTRY_VERIFY(absent.isFinished());
        QCOMPARE(absent.result().tipRev, first);
        QVERIFY(!QFile::exists(env.statePath()));

        env.applied(first);
        env.repo.commit({ { u"manifest.toml"_s, QByteArray(k_v2) } }, u"second"_s);
        const auto before = readAll(env.statePath());
        QVERIFY(!before.isEmpty());

        const auto present = env.check(env.defaults(k_v1));
        QTRY_VERIFY(present.isFinished());
        QCOMPARE(present.result().subjects, QStringList{ u"second"_s });
        QCOMPARE(readAll(env.statePath()), before);
    }

    void missingAppliedRevIsNotAnError() {
        Env env;
        const auto tip = env.repo.commit({ { u"manifest.toml"_s, QByteArray(k_v2) } }, u"first"_s);
        env.cloneNow();
        const QString missing = u"0123456789abcdef0123456789abcdef01234567"_s;
        env.applied(missing);

        const auto future = env.check(env.defaults(k_v1));
        QTRY_VERIFY(future.isFinished());
        const auto result = future.result();

        QCOMPARE(result.appliedRev, missing);
        QCOMPARE(result.tipRev, tip);
        QVERIFY(result.subjects.isEmpty());
        QVERIFY(result.reconcile.newGroups.isEmpty());
        QVERIFY(result.reconcile.newMembers.isEmpty());
        QCOMPARE(result.plan.revision, tip);
    }

    void fetchFailureFailsFuture() {
        Env env;
        auto config = env.defaults(k_v1);
        config.source.url = env.tmp.filePath(u"does-not-exist"_s);

        const auto future = env.check(config);
        QTRY_VERIFY(future.isFinished());
        QVERIFY_THROWS_EXCEPTION(std::exception, future.result());
    }

    void heldLockFailsCheck() {
        Env env;
        env.repo.commit({ { u"manifest.toml"_s, QByteArray(k_v1) } }, u"first"_s);
        HeldLock held(env.cloneDir());
        QVERIFY(held.take());

        const auto future = env.check(env.defaults(k_v1));
        QTRY_VERIFY(future.isFinished());

        QCOMPARE(failureOf(future), k_lockHeld);
        QVERIFY(!QFileInfo::exists(env.cloneDir()));
        QVERIFY(!QFile::exists(env.statePath()));
    }

    void checkReleasesLock() {
        Env env;
        const auto tip = env.repo.commit({ { u"manifest.toml"_s, QByteArray(k_v1) } }, u"first"_s);
        env.cloneNow();

        for (int i = 0; i < 2; ++i) {
            const auto future = env.check(env.defaults(k_v1));
            QTRY_VERIFY(future.isFinished());
            QCOMPARE(future.result().tipRev, tip);
        }

        HeldLock after(env.cloneDir());
        QVERIFY(after.take());
    }

    void checkReleasesLockOnFailure() {
        Env env;
        auto config = env.defaults(k_v1);
        config.source.url = env.tmp.filePath(u"does-not-exist"_s);

        const auto future = env.check(config);
        QTRY_VERIFY(future.isFinished());
        QVERIFY_THROWS_EXCEPTION(std::exception, future.result());

        HeldLock after(env.cloneDir());
        QVERIFY(after.take());
    }

    void concurrentChecksExcludeEachOther() {
        auto* const pool = QThreadPool::globalInstance();
        const int previousThreads = pool->maxThreadCount();
        pool->setMaxThreadCount(qMax(previousThreads, 2));
        const auto restorePool = qScopeGuard([pool, previousThreads] {
            pool->setMaxThreadCount(previousThreads);
        });

        Env env;
        const auto tip = env.repo.commit({ { u"manifest.toml"_s, QByteArray(k_v1) } }, u"first"_s);
        env.cloneNow();
        BlockingBackend blocking;

        auto first = checkForUpdates(env.defaults(k_v1), &blocking, env.cloneDir(), env.statePath());
        QFuture<CheckResult> second;
        const auto drain = qScopeGuard([&] {
            blocking.gate.release();
            waitQuietly(first);
            waitQuietly(second);
        });
        QVERIFY(blocking.entered.tryAcquire(1, 20000));

        second = env.check(env.defaults(k_v1));
        QTRY_VERIFY(second.isFinished());
        QCOMPARE(failureOf(second), k_lockHeld);
        QVERIFY(!first.isFinished());

        blocking.gate.release();
        QTRY_VERIFY(first.isFinished());
        QCOMPARE(first.result().tipRev, tip);
    }
};

QTEST_GUILESS_MAIN(TestCheck)

#include "check_test.moc"
