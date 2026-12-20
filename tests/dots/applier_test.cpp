#include <qdir.h>
#include <qfile.h>
#include <qhash.h>
#include <qlockfile.h>
#include <qsignalspy.h>
#include <qstring.h>
#include <qstringlist.h>
#include <qtemporarydir.h>
#include <qtest.h>

#include <unistd.h>

#include <cerrno>
#include <csignal>
#include <memory>
#include <tuple>

#include "caelestia/dots/applier.hpp"
#include "caelestia/dots/check.hpp"
#include "caelestia/dots/config.hpp"
#include "caelestia/dots/generator.hpp"
#include "caelestia/dots/manifest.hpp"
#include "caelestia/dots/plan.hpp"
#include "caelestia/dots/source.hpp"
#include "caelestia/dots/state.hpp"
#include "caelestia/packages/packages.hpp"
#include "common.hpp"
#include "fakebackend.hpp"
#include "fixture.hpp"
#include "processtransaction.hpp"
#include "sequencetransaction.hpp"

using namespace caelestia::dots;
using caelestia::packages::Mode;
using caelestia::packages::Package;
using Qt::StringLiterals::operator""_ba;
using Qt::StringLiterals::operator""_s;

namespace {

const QString k_packagesSkipped = u"package management unavailable, skipping packages"_s;

FileChange change(const QString& repoPath, const QString& dest) {
    return { .repoPath = repoPath, .dest = dest };
}

Package pkg(const QString& name) {
    return { .name = name, .version = u"1"_s, .source = u"test"_s };
}

struct Env {
    FixtureRepo repo;
    QString statePath = repo.root.filePath(u"state.json"_s);
    QString log = repo.root.filePath(u"log"_s);
    QString home = QDir::homePath();
    QString rev;
    std::shared_ptr<Source> source;

    Env() {
        rev = repo.commit({ { u"a.txt"_s, "A"_ba }, { u"b.txt"_s, "B-new"_ba }, { u"c.txt"_s, "C"_ba } }, u"init"_s);
        source = std::make_shared<Source>(
            SourceSpec{ .url = repo.remote, .branch = u"main"_s }, repo.root.filePath(u"clone"_s));
        source->ensure();
    }

    [[nodiscard]] QString dest(const QString& name) const { return home + u"/.applier/"_s + name; }

    [[nodiscard]] QString hook(const QString& name) const { return u"echo %1 >> '%2'"_s.arg(name, log); }

    [[nodiscard]] QStringList logged() const { return readFile(log).split(u'\n', Qt::SkipEmptyParts); }

    [[nodiscard]] Plan plan() const {
        Plan result;
        result.revision = rev;
        result.packagesSupported = true;
        return result;
    }
};

struct Run {
    Applier applier;
    QList<Applier::Stage> stages;
    QStringList messages;
    QSignalSpy finished;

    Run(const Env& env, Plan plan, caelestia::packages::Backend* backend, State state = {},
        Applier::Phase phase = Applier::Phase::Install)
        : applier(std::move(plan), env.source, std::move(state), backend, Mode::Unattended, phase, env.statePath)
        , finished(&applier, &Applier::finished) {
        if (applier.state() != State{})
            saveState(applier.state(), env.statePath);
        QObject::connect(&applier, &Applier::stepStarted, &applier, [this](Applier::Stage stage) {
            stages << stage;
        });
        QObject::connect(&applier, &Applier::message, &applier, [this](const QString& line) {
            messages << line;
        });
    }

    [[nodiscard]] bool go() {
        applier.start();
        return finished.wait(30000);
    }

    [[nodiscard]] bool ok() const { return finished.at(0).at(0).toBool(); }

    [[nodiscard]] QString error() const { return finished.at(0).at(1).toString(); }
};

constexpr auto k_gawk = R"(
version = 1
packages = ["gawk"]
)";

constexpr auto k_bar = R"(
version = 1
packages = ["bar"]
)";

struct PlanEnv {
    FixtureRepo repo;
    QTemporaryDir tmp;
    FakeBackend backend;
    QString manifestText;
    QString tip;
    std::shared_ptr<Source> source;
    QString statePath = tmp.filePath(u"state.json"_s);

    explicit PlanEnv(const char* manifest)
        : manifestText(QString::fromUtf8(manifest)) {
        tip = repo.commit({ { u"manifest.toml"_s, QByteArray(manifest) } }, u"m"_s);
        source =
            std::make_shared<Source>(SourceSpec{ .url = repo.remote, .branch = u"main"_s }, tmp.filePath(u"clone"_s));
        source->ensure();
        source->checkout(tip);
    }

    [[nodiscard]] Plan plan(const State& state) {
        const auto parsed = parseManifest(manifestText);
        auto config = Generator(parsed).defaults();
        config.source = { .url = repo.remote, .branch = u"main"_s };
        return caelestia::dots::plan(parsed, config, state, *source, tip, &backend);
    }

    [[nodiscard]] std::unique_ptr<Applier> applier(
        const Plan& plan, const State& state, caelestia::packages::Backend* other = nullptr) {
        saveState(state, statePath);
        return std::make_unique<Applier>(
            plan, source, state, other ? other : &backend, Mode::Unattended, Applier::Phase::Update, statePath);
    }

    [[nodiscard]] bool apply(const Plan& plan, const State& state) {
        const auto run = applier(plan, state);
        QSignalSpy finished(run.get(), &Applier::finished);
        run->start();
        return finished.wait(30000) && finished.at(0).at(0).toBool();
    }
};

struct FailingMarkBackend : FakeBackend {
    [[nodiscard]] std::unique_ptr<Transaction> mark(
        const QStringList& names, caelestia::packages::InstallReason /*reason*/) const override {
        markCalls << names;
        return Transaction::failed(u"mark exploded"_s);
    }
};

bool processAlive(qint64 pid) {
    return ::kill(static_cast<pid_t>(pid), 0) == 0 || errno != ESRCH;
}

const QString k_lockHeld = u"another dots check or apply is running"_s;

QString parkHook(const Env& env, const QString& flag) {
    return u"echo parked >> '%1'; while [ ! -f '%2' ]; do sleep 0.05; done"_s.arg(env.log, flag);
}

bool lockFree(const Env& env) {
    QLockFile lock(env.source->dir() + u".lock"_s);
    lock.setStaleLockTime(0);
    return lock.tryLock(0);
}

struct HangingTransaction : caelestia::packages::Transaction {
    static inline int s_cancels = 0;

    void cancel() override { ++s_cancels; }
};

struct HangingBackend : FakeBackend {
    [[nodiscard]] std::unique_ptr<Transaction> install(const QStringList& names) const override {
        installCalls << names;
        return std::make_unique<HangingTransaction>();
    }
};

struct FailingBackend : FakeBackend {
    bool failRemove = false;
    bool failMark = false;

    [[nodiscard]] std::unique_ptr<Transaction> remove(const QStringList& names) const override {
        return failRemove ? Transaction::failed(u"remove exploded"_s) : FakeBackend::remove(names);
    }

    [[nodiscard]] std::unique_ptr<Transaction> mark(
        const QStringList& names, caelestia::packages::InstallReason reason) const override {
        return failMark ? Transaction::failed(u"mark exploded"_s) : FakeBackend::mark(names, reason);
    }
};

} // namespace

class TestApplier : public QObject {
    Q_OBJECT

private slots:

    void recordsEnabled() {
        const Env env;
        FakeBackend backend;
        auto plan = env.plan();
        plan.enabled = { u"b"_s, u"a"_s };

        Run run(env, plan, &backend);
        QVERIFY(run.go());

        QVERIFY(run.ok());
        const QStringList expected{ u"a"_s, u"b"_s };
        QCOMPARE(run.applier.state().enabled, expected);
        QCOMPARE(loadState(env.statePath).enabled, expected);
    }

    void runsStepsInOrder() {
        const Env env;
        FakeBackend backend;
        auto plan = env.plan();
        plan.packagesToInstall = { u"foo"_s };
        plan.packagesToRemove = { u"old"_s };
        plan.removedPackages[u"old"_s] = { RemovedPackage{ .name = u"old"_s, .dependents = {} } };
        plan.place = { change(u"a.txt"_s, env.dest(u"a"_s)) };
        plan.hooks.preInstall = { env.hook(u"pre-install"_s) };
        plan.transitions.preDisable = { env.hook(u"pre-disable"_s) };
        plan.transitions.preEnable = { env.hook(u"pre-enable"_s) };
        plan.transitions.postDisable = { env.hook(u"post-disable"_s) };
        plan.transitions.postEnable = { env.hook(u"post-enable"_s) };
        plan.hooks.prePackages = { env.hook(u"pre-packages"_s) };
        plan.hooks.postPackages = { env.hook(u"post-packages"_s) };
        plan.hooks.preFiles = { env.hook(u"pre-files"_s) };
        plan.hooks.postFiles = { env.hook(u"post-files"_s) };
        plan.hooks.postInstall = { env.hook(u"post-install"_s) };
        State state;
        state.packages[u"old"_s] = { pkg(u"old"_s) };

        Run run(env, plan, &backend, state);
        QVERIFY(run.go());

        QVERIFY(run.ok());
        const QList<Applier::Stage> expected{
            Applier::Stage::PreInstallHooks,
            Applier::Stage::PreDisableHooks,
            Applier::Stage::PreEnableHooks,
            Applier::Stage::PrePackagesHooks,
            Applier::Stage::InstallPackages,
            Applier::Stage::RemovePackages,
            Applier::Stage::PostPackagesHooks,
            Applier::Stage::PreFilesHooks,
            Applier::Stage::InstallFiles,
            Applier::Stage::PostFilesHooks,
            Applier::Stage::PostDisableHooks,
            Applier::Stage::PostEnableHooks,
            Applier::Stage::PostInstallHooks,
        };
        QCOMPARE(run.stages, expected);
        const QStringList hooks{
            u"pre-install"_s,
            u"pre-disable"_s,
            u"pre-enable"_s,
            u"pre-packages"_s,
            u"post-packages"_s,
            u"pre-files"_s,
            u"post-files"_s,
            u"post-disable"_s,
            u"post-enable"_s,
            u"post-install"_s,
        };
        QCOMPARE(env.logged(), hooks);
        QCOMPARE(backend.installCalls, QList<QStringList>{ { u"foo"_s } });
        QCOMPARE(backend.markCalls, QList<QStringList>{ { u"foo"_s } });
        QCOMPARE(backend.removeCalls, QList<QStringList>{ { u"old"_s } });
    }

    void updatePhaseUsesUpdateHooks() {
        const Env env;
        auto plan = env.plan();
        plan.hooks.preInstall = { env.hook(u"pre-install"_s) };
        plan.hooks.preUpdate = { env.hook(u"pre-update"_s) };
        plan.hooks.postUpdate = { env.hook(u"post-update"_s) };

        Run run(env, plan, nullptr, {}, Applier::Phase::Update);
        QVERIFY(run.go());

        QVERIFY(run.ok());
        const QList<Applier::Stage> stages{ Applier::Stage::PreUpdateHooks, Applier::Stage::PostUpdateHooks };
        QCOMPARE(run.stages, stages);
        const QStringList hooks{ u"pre-update"_s, u"post-update"_s };
        QCOMPARE(env.logged(), hooks);
    }

    void editPhaseSkipsCommandHooks() {
        const Env env;
        auto plan = env.plan();
        plan.hooks.preInstall = { env.hook(u"pre-install"_s) };
        plan.hooks.preUpdate = { env.hook(u"pre-update"_s) };
        plan.hooks.postInstall = { env.hook(u"post-install"_s) };
        plan.hooks.postUpdate = { env.hook(u"post-update"_s) };
        plan.hooks.prePackages = { env.hook(u"pre-packages"_s) };
        plan.transitions.preEnable = { env.hook(u"pre-enable"_s) };

        Run run(env, plan, nullptr, {}, Applier::Phase::Edit);
        QVERIFY(run.go());

        QVERIFY(run.ok());
        const QStringList hooks{ u"pre-enable"_s, u"pre-packages"_s };
        QCOMPARE(env.logged(), hooks);
    }

    void savesStateAfterPackages() {
        const Env env;
        FakeBackend backend;
        auto plan = env.plan();
        plan.packagesToInstall = { u"foo"_s };
        plan.packagesToRemove = { u"old"_s };
        plan.removedPackages[u"old"_s] = { RemovedPackage{ .name = u"old"_s, .dependents = {} } };
        plan.hooks.preFiles = {
            u"grep -q '\"foo\"' '%1' && ! grep -q '\"old\"' '%1' && echo saved >> '%2'"_s.arg(env.statePath, env.log),
        };
        State state;
        state.packages[u"old"_s] = { pkg(u"old"_s) };

        Run run(env, plan, &backend, state);
        QVERIFY(run.go());

        QVERIFY(run.ok());
        QCOMPARE(env.logged(), QStringList{ u"saved"_s });
        QCOMPARE(loadState(env.statePath), run.applier.state());
        QCOMPARE(run.applier.state().packages.value(u"foo"_s), QList<Package>{ pkg(u"foo"_s) });
    }

    void placesWritesNewAndDeletes() {
        const Env env;
        auto plan = env.plan();
        writeFile(env.dest(u"b.txt"_s), "user");
        writeFile(env.home + u"/.applierprune/sub/old.txt"_s, "old");
        const auto prunedFile = env.home + u"/.applierprune/sub/old.txt"_s;
        plan.place = { change(u"a.txt"_s, env.dest(u"a.txt"_s)), change(u"nope.txt"_s, env.dest(u"nope.txt"_s)) };
        plan.conflicts = { change(u"b.txt"_s, env.dest(u"b.txt"_s)) };
        plan.deletedChanged = { change(u"c.txt"_s, env.dest(u"c.txt"_s)) };
        plan.deletes = { prunedFile };
        plan.stale = { u"/stale"_s };
        plan.untracked = { u"/untracked"_s };
        plan.remap = { change(u"a2.txt"_s, u"/remapped"_s) };
        State state;
        state.deployedFiles = {
            { prunedFile, u"old.txt"_s },
            { u"/stale"_s, u"s"_s },
            { u"/untracked"_s, u"u"_s },
            { u"/remapped"_s, u"before"_s },
            { u"/kept"_s, u"k"_s },
        };

        Run run(env, plan, nullptr, state);
        QVERIFY(run.go());

        QVERIFY(run.ok());
        QCOMPARE(readFile(env.dest(u"a.txt"_s)), u"A"_s);
        QCOMPARE(readFile(env.dest(u"b.txt"_s)), u"user"_s);
        QCOMPARE(readFile(env.dest(u"b.txt.new"_s)), u"B-new"_s);
        QVERIFY(!QFile::exists(env.dest(u"c.txt"_s)));
        QCOMPARE(readFile(env.dest(u"c.txt.new"_s)), u"C"_s);
        QVERIFY(!QFile::exists(prunedFile));
        QVERIFY(!QFileInfo::exists(env.home + u"/.applierprune"_s));
        QVERIFY(run.messages.contains(u"missing in source, skipping: nope.txt"_s));
        QVERIFY(run.messages.filter(u"b.txt.new"_s).size() == 1);

        const QHash<QString, QString> deployed{
            { env.dest(u"a.txt"_s), u"a.txt"_s },
            { u"/remapped"_s, u"a2.txt"_s },
            { u"/kept"_s, u"k"_s },
        };
        QCOMPARE(run.applier.state().deployedFiles, deployed);
        QCOMPARE(run.applier.state().appliedRev, env.rev);
        QCOMPARE(loadState(env.statePath), run.applier.state());
    }

    void packageFailureAborts() {
        const Env env;
        FakeBackend backend;
        backend.failInstall = true;
        auto plan = env.plan();
        plan.packagesToInstall = { u"foo"_s };
        plan.place = { change(u"a.txt"_s, env.dest(u"a.txt"_s)) };
        plan.hooks.postPackages = { env.hook(u"post-packages"_s) };
        plan.hooks.postInstall = { env.hook(u"post-install"_s) };

        Run run(env, plan, &backend);
        QVERIFY(run.go());

        QCOMPARE(run.finished.size(), 1);
        QVERIFY(!run.ok());
        QCOMPARE(run.error(), u"install exploded"_s);
        QVERIFY(!QFile::exists(env.dest(u"a.txt"_s)));
        QVERIFY(env.logged().isEmpty());
        QVERIFY(backend.markCalls.isEmpty());
        QCOMPARE(loadState(env.statePath), State{});
    }

    void packageFailureReportsBackendError() {
        const Env env;
        FakeBackend backend;
        backend.installTransaction = [] {
            using namespace caelestia::packages;
            const SequenceTransaction::Step failing = [] {
                return std::make_unique<ProcessTransaction>(u"sh"_s,
                    QStringList{ u"-c"_s, u"echo \"error: target not found: foo\"; exit 1"_s },
                    QProcessEnvironment::systemEnvironment(), false);
            };
            return std::make_unique<SequenceTransaction>(QList<SequenceTransaction::Step>{ failing });
        };
        auto plan = env.plan();
        plan.packagesToInstall = { u"foo"_s };

        Run run(env, plan, &backend);
        QVERIFY(run.go());

        QVERIFY(!run.ok());
        QCOMPARE(run.error(), u"error: target not found: foo"_s);
    }

    void unattendedHelperFails() {
        const Env env;
        FakeBackend backend;
        auto plan = env.plan();
        plan.aurHelpersToInstall = { u"paru"_s };
        plan.packagesToInstall = { u"foo"_s };
        plan.hooks.preInstall = { env.hook(u"pre-install"_s) };

        Run run(env, plan, &backend);
        run.applier.start();
        QCOMPARE(run.finished.size(), 0);
        QVERIFY(run.finished.wait(30000));

        QCOMPARE(run.finished.size(), 1);
        QVERIFY(!run.ok());
        QCOMPARE(run.error(), u"AUR helper install needs a terminal"_s);
        QVERIFY(backend.installCalls.isEmpty());
        QVERIFY(env.logged().isEmpty());
        QVERIFY(run.stages.isEmpty());
    }

    void noBackendSkipsPackages_data() {
        QTest::addColumn<bool>("hasBackend");
        QTest::addColumn<bool>("supported");
        QTest::newRow("no backend") << false << true;
        QTest::newRow("unsupported") << true << false;
    }

    void noBackendSkipsPackages() {
        QFETCH(const bool, hasBackend);
        QFETCH(const bool, supported);
        const Env env;
        FakeBackend backend;
        auto plan = env.plan();
        plan.packagesSupported = supported;
        plan.packagesToInstall = { u"foo"_s };
        plan.packagesToRemove = { u"old"_s };
        plan.removedPackages[u"old"_s] = { RemovedPackage{ .name = u"old"_s, .dependents = {} } };
        plan.place = { change(u"a.txt"_s, env.dest(u"a.txt"_s)) };
        plan.hooks.prePackages = { env.hook(u"pre-packages"_s) };
        plan.hooks.postPackages = { env.hook(u"post-packages"_s) };

        Run run(env, plan, hasBackend ? &backend : nullptr);
        QVERIFY(run.go());

        QVERIFY(run.ok());
        QCOMPARE(run.messages.count(k_packagesSkipped), 1);
        QVERIFY(backend.installCalls.isEmpty());
        QVERIFY(backend.removeCalls.isEmpty());
        QVERIFY(backend.markCalls.isEmpty());
        const QStringList hooks{ u"pre-packages"_s, u"post-packages"_s };
        QCOMPARE(env.logged(), hooks);
        QCOMPARE(readFile(env.dest(u"a.txt"_s)), u"A"_s);
    }

    void appliesPlannedRevisionAfterFetch() {
        Env env;
        auto plan = env.plan();
        plan.place = { change(u"a.txt"_s, env.dest(u"a.txt"_s)) };
        const auto later = env.repo.commit({ { u"a.txt"_s, "A2"_ba } }, u"later"_s);
        env.source->ensure();
        env.source->checkout(later);

        Run run(env, plan, nullptr);
        QVERIFY(run.go());

        QVERIFY(run.ok());
        QCOMPARE(readFile(env.dest(u"a.txt"_s)), u"A"_s);
        QCOMPARE(run.applier.state().appliedRev, env.rev);
        QCOMPARE(env.source->head(), env.rev);
    }

    void changedStateFails() {
        const Env env;
        FakeBackend backend;
        auto plan = env.plan();
        plan.packagesToInstall = { u"foo"_s };
        plan.place = { change(u"a.txt"_s, env.dest(u"a.txt"_s)) };
        plan.hooks.preInstall = { env.hook(u"pre-install"_s) };
        State other;
        other.appliedRev = u"other"_s;
        saveState(other, env.statePath);

        Run run(env, plan, &backend);
        run.applier.start();
        QCOMPARE(run.finished.size(), 0);
        QVERIFY(run.finished.wait(30000));

        QCOMPARE(run.finished.size(), 1);
        QVERIFY(!run.ok());
        QCOMPARE(run.error(), u"dots state changed since the check; check again"_s);
        QVERIFY(backend.installCalls.isEmpty());
        QVERIFY(!QFile::exists(env.dest(u"a.txt"_s)));
        QVERIFY(env.logged().isEmpty());
        QCOMPARE(loadState(env.statePath), other);
    }

    void cancelStopsRun() {
        const Env env;
        const QString pidFile = env.repo.root.filePath(u"pid"_s);
        auto plan = env.plan();
        plan.place = { change(u"a.txt"_s, env.dest(u"a.txt"_s)) };
        plan.hooks.prePackages = { u"echo $$ > '%1'; exec sleep 30"_s.arg(pidFile) };
        plan.hooks.postPackages = { env.hook(u"post-packages"_s) };

        Run run(env, plan, nullptr);
        run.applier.start();
        QTRY_VERIFY(QFile::exists(pidFile) && !readFile(pidFile).trimmed().isEmpty());
        QCOMPARE(run.finished.size(), 0);

        const auto pid = readFile(pidFile).trimmed().toLongLong();
        QVERIFY(processAlive(pid));

        run.applier.cancel();

        QCOMPARE(run.finished.size(), 1);
        QVERIFY(!run.ok());
        QCOMPARE(run.error(), u"cancelled"_s);
        QTRY_VERIFY_WITH_TIMEOUT(!processAlive(pid), 5000);
        run.applier.cancel();
        QTest::qWait(300);
        QCOMPARE(run.finished.size(), 1);
        QVERIFY(env.logged().isEmpty());
        QVERIFY(!QFile::exists(env.dest(u"a.txt"_s)));
    }

    void placeFailureSavesPlacedFiles() {
        const Env env;
        writeFile(env.dest(u"blocker"_s), "x");
        auto plan = env.plan();
        plan.place = { change(u"a.txt"_s, env.dest(u"a.txt"_s)), change(u"c.txt"_s, env.dest(u"blocker/c.txt"_s)) };
        plan.hooks.postFiles = { env.hook(u"post-files"_s) };

        Run run(env, plan, nullptr);
        QVERIFY(run.go());
        QTest::qWait(200);
        QCOMPARE(run.finished.size(), 1);
        QVERIFY(!run.ok());
        QVERIFY(!run.error().isEmpty());
        QVERIFY(env.logged().isEmpty());
        QVERIFY(QFile::exists(env.dest(u"a.txt"_s)));
        QVERIFY(loadState(env.statePath).deployedFiles.contains(env.dest(u"a.txt"_s)));
        QCOMPARE(loadState(env.statePath).appliedRev, QString());
    }

    void deleteFailureSavesDeletions() {
        if (::geteuid() == 0)
            QSKIP("root ignores directory permissions");

        const Env env;
        const auto d1 = env.dest(u"d1/f"_s);
        const auto d2 = env.dest(u"d2/f"_s);
        writeFile(d1, "1");
        writeFile(d2, "2");
        QVERIFY(QFile::setPermissions(env.dest(u"d2"_s), QFileDevice::ReadOwner | QFileDevice::ExeOwner));
        auto plan = env.plan();
        plan.deletes = { d1, d2 };
        State state;
        state.deployedFiles = { { d1, u"f1"_s }, { d2, u"f2"_s } };

        Run run(env, plan, nullptr, state);
        QVERIFY(run.go());
        QFile::setPermissions(
            env.dest(u"d2"_s), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        QVERIFY(!run.ok());
        QVERIFY(!QFile::exists(d1));
        QVERIFY(!loadState(env.statePath).deployedFiles.contains(d1));
    }

    void localPackagesMapBackToManifestKeys() {
        const Env env;
        FakeBackend backend;
        auto plan = env.plan();
        plan.packagesToInstall = { u"local:pkgs/foo"_s, u"bar"_s };

        Run run(env, plan, &backend);
        QVERIFY(run.go());

        QVERIFY(run.ok());
        QCOMPARE(backend.installCalls.size(), 1);
        QVERIFY(backend.installCalls.first().contains(u"local:"_s + env.source->workingPath(u"pkgs/foo"_s)));
        QVERIFY(run.applier.state().packages.contains(u"local:pkgs/foo"_s));
        QVERIFY(!run.applier.state().packages.contains(u"local:"_s + env.source->workingPath(u"pkgs/foo"_s)));
        QCOMPARE(backend.markCalls, QList<QStringList>{ { u"bar"_s } });
    }

    void removeFailureAborts() {
        const Env env;
        FailingBackend backend;
        backend.failRemove = true;
        auto plan = env.plan();
        plan.packagesToRemove = { u"old"_s };
        plan.removedPackages[u"old"_s] = { RemovedPackage{ .name = u"old"_s, .dependents = {} } };
        plan.hooks.postPackages = { env.hook(u"post-packages"_s) };
        State state;
        state.packages[u"old"_s] = { pkg(u"old"_s) };

        Run run(env, plan, &backend, state);
        QVERIFY(run.go());

        QVERIFY(!run.ok());
        QCOMPARE(run.error(), u"remove exploded"_s);
        QVERIFY(env.logged().isEmpty());
        QVERIFY(loadState(env.statePath).packages.contains(u"old"_s));
    }

    void markFailureAborts() {
        const Env env;
        FailingBackend backend;
        backend.failMark = true;
        auto plan = env.plan();
        plan.packagesToInstall = { u"foo"_s };
        plan.hooks.postPackages = { env.hook(u"post-packages"_s) };

        Run run(env, plan, &backend);
        QVERIFY(run.go());

        QVERIFY(!run.ok());
        QCOMPARE(run.error(), u"mark exploded"_s);
        QVERIFY(env.logged().isEmpty());
    }

    void failingHooksDoNotStopRun() {
        const Env env;
        auto plan = env.plan();
        plan.hooks.prePackages = { u"exit 3"_s, env.hook(u"second"_s) };
        plan.hooks.postPackages = { u"nonexistent-cmd-xyz"_s, env.hook(u"third"_s) };

        Run run(env, plan, nullptr);
        QVERIFY(run.go());

        QVERIFY(run.ok());
        QCOMPARE(env.logged(), (QStringList{ u"second"_s, u"third"_s }));
    }

    void helperPrerequisiteFailureAborts() {
        const Env env;
        FakeBackend backend;
        backend.failInstall = true;
        auto plan = env.plan();
        plan.aurHelpersToInstall = { u"paru"_s };
        Applier applier(plan, env.source, {}, &backend, Mode::Terminal, Applier::Phase::Install, env.statePath);
        QList<Applier::Stage> stages;
        QSignalSpy finished(&applier, &Applier::finished);
        QObject::connect(&applier, &Applier::stepStarted, &applier, [&](Applier::Stage stage) {
            stages << stage;
        });
        applier.start();
        QVERIFY(finished.wait(30000));

        QVERIFY(!finished.at(0).at(0).toBool());
        QCOMPARE(stages, QList<Applier::Stage>{ Applier::Stage::InstallHelpers });
        QCOMPARE(backend.installCalls, (QList<QStringList>{ { u"git"_s, u"base-devel"_s } }));
    }

    void cancelCancelsRunningTransaction() {
        const Env env;
        HangingBackend backend;
        HangingTransaction::s_cancels = 0;
        auto plan = env.plan();
        plan.packagesToInstall = { u"foo"_s };
        plan.place = { change(u"a.txt"_s, env.dest(u"a.txt"_s)) };

        Run run(env, plan, &backend);
        run.applier.start();
        QTRY_VERIFY(!backend.installCalls.isEmpty());
        run.applier.cancel();

        QCOMPARE(run.finished.size(), 1);
        QCOMPARE(run.error(), u"cancelled"_s);
        QCOMPARE(HangingTransaction::s_cancels, 1);
        QTest::qWait(100);
        QVERIFY(!QFile::exists(env.dest(u"a.txt"_s)));
    }

    void cancelFromHookMessageStopsRun() {
        const Env env;
        auto plan = env.plan();
        plan.hooks.prePackages = { env.hook(u"first"_s), env.hook(u"second"_s) };
        plan.place = { change(u"a.txt"_s, env.dest(u"a.txt"_s)) };

        Run run(env, plan, nullptr);
        QObject::connect(&run.applier, &Applier::message, &run.applier, [&](const QString& line) {
            if (line.startsWith(u"Running hook"))
                run.applier.cancel();
        });
        run.applier.start();
        QVERIFY(run.finished.wait(30000));
        QTest::qWait(300);

        QCOMPARE(run.finished.size(), 1);
        QCOMPARE(run.error(), u"cancelled"_s);
        QVERIFY(env.logged().isEmpty());
        QVERIFY(!QFile::exists(env.dest(u"a.txt"_s)));
    }

    void cancelFromFilesStepStopsRun() {
        const Env env;
        auto plan = env.plan();
        plan.place = { change(u"a.txt"_s, env.dest(u"a.txt"_s)) };
        plan.hooks.postFiles = { env.hook(u"post-files"_s) };

        Run run(env, plan, nullptr);
        QObject::connect(&run.applier, &Applier::stepStarted, &run.applier, [&] {
            run.applier.cancel();
        });
        QVERIFY(run.go());
        QTest::qWait(200);

        QCOMPARE(run.finished.size(), 1);
        QCOMPARE(run.error(), u"cancelled"_s);
        QVERIFY(env.logged().isEmpty());
        QVERIFY(!QFile::exists(env.dest(u"a.txt"_s)));
    }

    void cancelFromHookStepStartedSkipsHook() {
        const Env env;
        auto plan = env.plan();
        plan.hooks.prePackages = { env.hook(u"should-not-run"_s) };

        Run run(env, plan, nullptr);
        QObject::connect(&run.applier, &Applier::stepStarted, &run.applier, [&] {
            run.applier.cancel();
        });
        QVERIFY(run.go());
        QTest::qWait(300);

        QCOMPARE(run.finished.size(), 1);
        QCOMPARE(run.error(), u"cancelled"_s);
        QVERIFY(env.logged().isEmpty());
    }

    void destroyDuringHookKillsProcessQuietly() {
        const Env env;
        const QString pidFile = env.repo.root.filePath(u"pid"_s);
        auto plan = env.plan();
        plan.hooks.prePackages = { u"echo $$ > '%1'; exec sleep 30"_s.arg(pidFile) };
        QTest::failOnWarning();

        auto* applier =
            new Applier(plan, env.source, {}, nullptr, Mode::Unattended, Applier::Phase::Install, env.statePath);
        const QSignalSpy finished(applier, &Applier::finished);
        applier->start();
        QTRY_VERIFY(QFile::exists(pidFile) && !readFile(pidFile).trimmed().isEmpty());
        const auto pid = readFile(pidFile).trimmed().toLongLong();

        delete applier;
        QCOMPARE(finished.size(), 0);
        QTRY_VERIFY_WITH_TIMEOUT(!processAlive(pid), 5000);
    }

    void destroyDuringTransactionCancelsIt() {
        const Env env;
        HangingBackend backend;
        HangingTransaction::s_cancels = 0;
        auto plan = env.plan();
        plan.packagesToInstall = { u"foo"_s };
        QTest::failOnWarning();

        auto* applier =
            new Applier(plan, env.source, {}, &backend, Mode::Unattended, Applier::Phase::Install, env.statePath);
        applier->start();
        QTRY_VERIFY(!backend.installCalls.isEmpty());

        delete applier;
        QTest::qWait(100);
        QCOMPARE(HangingTransaction::s_cancels, 1);
    }

    void cancelFromFinishedSlotIsIgnored() {
        const Env env;
        auto plan = env.plan();
        plan.place = { change(u"a.txt"_s, env.dest(u"a.txt"_s)) };

        Run run(env, plan, nullptr);
        int cancels = 0;
        QObject::connect(&run.applier, &Applier::finished, &run.applier, [&] {
            ++cancels;
            run.applier.cancel();
        });
        QVERIFY(run.go());
        QTest::qWait(100);

        QCOMPARE(run.finished.size(), 1);
        QVERIFY(run.ok());
        QCOMPARE(cancels, 1);
    }

    void startTwiceRunsOnce() {
        const Env env;
        auto plan = env.plan();
        plan.hooks.postInstall = { env.hook(u"once"_s) };

        Run run(env, plan, nullptr);
        run.applier.start();
        run.applier.start();
        QVERIFY(run.finished.wait(30000));
        run.applier.start();
        QTest::qWait(300);

        QCOMPARE(run.finished.size(), 1);
        QCOMPARE(env.logged(), QStringList{ u"once"_s });
    }

    void emptyPlanOnlyRecordsRevision() {
        const Env env;
        FakeBackend backend;
        Run run(env, env.plan(), &backend);
        QVERIFY(run.go());

        QVERIFY(run.ok());
        QVERIFY(run.stages.isEmpty());
        QVERIFY(run.messages.isEmpty());
        QCOMPARE(loadState(env.statePath).appliedRev, env.rev);
        QVERIFY(backend.installCalls.isEmpty() && backend.markCalls.isEmpty() && backend.removeCalls.isEmpty());
    }

    void heldLockFailsApply() {
        const Env env;
        FakeBackend backend;
        auto plan = env.plan();
        plan.packagesToInstall = { u"foo"_s };
        plan.place = { change(u"a.txt"_s, env.dest(u"a.txt"_s)) };
        plan.hooks.preInstall = { env.hook(u"pre-install"_s) };
        QLockFile held(env.source->dir() + u".lock"_s);
        held.setStaleLockTime(0);
        QVERIFY(held.tryLock(0));

        Run run(env, plan, &backend);
        run.applier.start();
        QCOMPARE(run.finished.size(), 0);
        QVERIFY(run.finished.wait(30000));

        QCOMPARE(run.finished.size(), 1);
        QVERIFY(!run.ok());
        QCOMPARE(run.error(), k_lockHeld);
        QVERIFY(run.stages.isEmpty());
        QVERIFY(backend.installCalls.isEmpty());
        QVERIFY(env.logged().isEmpty());
        QVERIFY(!QFile::exists(env.dest(u"a.txt"_s)));
        QVERIFY(!QFile::exists(env.statePath));
    }

    void checkDuringApplyFails() {
        Env env;
        const auto flag = env.repo.root.filePath(u"flag"_s);
        auto plan = env.plan();
        plan.place = { change(u"a.txt"_s, env.dest(u"a.txt"_s)) };
        plan.hooks.preFiles = { parkHook(env, flag) };
        Run run(env, plan, nullptr);
        run.applier.start();
        QTRY_VERIFY_WITH_TIMEOUT(!env.logged().isEmpty(), 10000);

        env.repo.commit({ { u"manifest.toml"_s, "version = 1\n"_ba }, { u"a.txt"_s, "A2"_ba } }, u"upstream"_s);
        const auto manifest = parseManifest(u"version = 1\n"_s);
        auto config = Generator(manifest).defaults();
        config.source = { .url = env.repo.remote, .branch = u"main"_s };
        FakeBackend backend;
        const auto future =
            checkForUpdates(config, &backend, env.source->dir(), env.repo.root.filePath(u"other.json"_s));
        QTRY_VERIFY_WITH_TIMEOUT(future.isFinished(), 20000);
        QVERIFY_THROWS_EXCEPTION(SourceError, future.result());
        try {
            std::ignore = future.result();
        } catch (const SourceError& e) {
            QCOMPARE(QString::fromUtf8(e.what()), k_lockHeld);
        }
        QCOMPARE(env.source->head(), env.rev);

        QVERIFY(QFile(flag).open(QIODevice::WriteOnly));
        QVERIFY(run.finished.wait(30000));
        QVERIFY(run.ok());
        QCOMPARE(readFile(env.dest(u"a.txt"_s)), u"A"_s);
        QCOMPARE(loadState(env.statePath).appliedRev, env.rev);
    }

    void secondApplyExcluded() {
        const Env env;
        const auto flag = env.repo.root.filePath(u"flag"_s);
        auto plan = env.plan();
        plan.hooks.preFiles = { parkHook(env, flag) };
        Run first(env, plan, nullptr);
        first.applier.start();
        QTRY_VERIFY_WITH_TIMEOUT(!env.logged().isEmpty(), 10000);

        auto other = env.plan();
        other.place = { change(u"a.txt"_s, env.dest(u"a.txt"_s)) };
        Run second(env, other, nullptr);
        QVERIFY(second.go());

        QVERIFY(!second.ok());
        QCOMPARE(second.error(), k_lockHeld);
        QVERIFY(!QFile::exists(env.dest(u"a.txt"_s)));
        QCOMPARE(first.finished.size(), 0);

        QVERIFY(QFile(flag).open(QIODevice::WriteOnly));
        QVERIFY(first.finished.wait(30000));
        QVERIFY(first.ok());
    }

    void applyReleasesLock_data() {
        QTest::addColumn<QString>("mode");
        for (const auto* mode : { "success", "package failure", "file step failure", "cancel", "destroyed" })
            QTest::newRow(mode) << QString::fromUtf8(mode);
    }

    void applyReleasesLock() {
        QFETCH(const QString, mode);
        const Env env;
        HangingBackend hanging;
        FakeBackend failing;
        failing.failInstall = true;
        writeFile(env.dest(u"blocker"_s), "x");
        auto plan = env.plan();
        if (mode == u"file step failure")
            plan.place = { change(u"c.txt"_s, env.dest(u"blocker/c.txt"_s)) };
        else if (mode != u"success")
            plan.packagesToInstall = { u"foo"_s };
        caelestia::packages::Backend* backend = nullptr;
        if (mode == u"package failure")
            backend = &failing;
        else if (mode == u"cancel" || mode == u"destroyed")
            backend = &hanging;

        if (mode == u"destroyed") {
            auto* applier =
                new Applier(plan, env.source, {}, backend, Mode::Unattended, Applier::Phase::Install, env.statePath);
            applier->start();
            QTRY_VERIFY(!hanging.installCalls.isEmpty());
            delete applier;
        } else {
            Run run(env, plan, backend);
            bool freeAtFinished = false;
            QObject::connect(&run.applier, &Applier::finished, &run.applier, [&] {
                freeAtFinished = lockFree(env);
            });
            run.applier.start();
            if (mode == u"cancel") {
                QTRY_VERIFY(!hanging.installCalls.isEmpty());
                run.applier.cancel();
            } else {
                QVERIFY(run.finished.wait(30000));
            }
            QCOMPARE(run.finished.size(), 1);
            QCOMPARE(run.ok(), mode == u"success");
            QVERIFY(freeAtFinished);
            return;
        }
        QVERIFY(lockFree(env));
    }

    void removalKeepsNameOwnedByRetainedKey() {
        const Env env;
        FakeBackend backend;
        auto plan = env.plan();
        plan.packagesToInstall = { u"gawk"_s };
        plan.packagesToRemove = { u"awk"_s };
        State state;
        state.packages[u"awk"_s] = { pkg(u"gawk"_s) };

        Run run(env, plan, &backend, state);
        QVERIFY(run.go());

        QVERIFY(run.ok());
        QVERIFY(backend.removeCalls.isEmpty());
        QVERIFY(run.stages.contains(Applier::Stage::RemovePackages));
        QVERIFY(!run.applier.state().packages.contains(u"awk"_s));
        QVERIFY(!loadState(env.statePath).packages.contains(u"awk"_s));
        QVERIFY(loadState(env.statePath).packages.contains(u"gawk"_s));
    }

    void removalKeepsProviderSwap() {
        PlanEnv env(k_gawk);
        State state;
        state.packages[u"awk"_s] = { pkg(u"gawk"_s) };
        const auto plan = env.plan(state);
        QCOMPARE(plan.packagesToInstall, QStringList{ u"gawk"_s });
        QCOMPARE(plan.packagesToRemove, QStringList{ u"awk"_s });

        QVERIFY(env.apply(plan, state));
        QVERIFY(env.backend.removeCalls.isEmpty());
    }

    void removalKeepsRepoPackageReplacingLocal() {
        PlanEnv env(R"(
version = 1
packages = ["x"]
)");
        State state;
        state.packages[u"local:packages/x"_s] = { pkg(u"x"_s) };
        const auto plan = env.plan(state);
        QCOMPARE(plan.packagesToInstall, QStringList{ u"x"_s });
        QCOMPARE(plan.packagesToRemove, QStringList{ u"local:packages/x"_s });

        QVERIFY(env.apply(plan, state));
        QVERIFY(env.backend.removeCalls.isEmpty());
    }

    void removalMarksRequiredAsDependency() {
        const Env env;
        FakeBackend backend;
        backend.dependentsOf[u"dep"_s] = { .required = { u"app"_s }, .optional = {} };
        auto plan = env.plan();
        plan.packagesToRemove = { u"dep"_s, u"old"_s, u"skip"_s };
        plan.packagesToKeep = { u"skip"_s };
        plan.removedPackages[u"dep"_s] = {
            RemovedPackage{ .name = u"dep"_s, .dependents = {} },
        };
        plan.removedPackages[u"old"_s] = { RemovedPackage{ .name = u"old"_s, .dependents = {} } };
        plan.removedPackages[u"skip"_s] = { RemovedPackage{ .name = u"skip"_s, .dependents = {} } };
        State state;
        state.packages[u"dep"_s] = { pkg(u"dep"_s) };
        state.packages[u"old"_s] = { pkg(u"old"_s) };
        state.packages[u"skip"_s] = { pkg(u"skip"_s) };

        Run run(env, plan, &backend, state);
        QVERIFY(run.go());

        QVERIFY(run.ok());
        QCOMPARE(backend.removeCalls, QList<QStringList>{ { u"old"_s } });
        QCOMPARE(backend.markCalls, QList<QStringList>{ { u"dep"_s } });
        QCOMPARE(backend.markReasons, QList{ caelestia::packages::InstallReason::Dependency });
        QVERIFY(loadState(env.statePath).packages.isEmpty());
    }

    void removalRechecksDependentsAfterInstall() {
        PlanEnv env(k_bar);
        State state;
        state.packages[u"foo"_s] = { pkg(u"foo"_s) };
        const auto plan = env.plan(state);
        QCOMPARE(plan.packagesToRemove, QStringList{ u"foo"_s });
        env.backend.dependentsOf[u"foo"_s] = { .required = { u"bar"_s }, .optional = {} };

        QVERIFY(env.apply(plan, state));
        QVERIFY(env.backend.removeCalls.isEmpty());
        QCOMPARE(env.backend.markCalls, (QList<QStringList>{ { u"bar"_s }, { u"foo"_s } }));
        QVERIFY(!loadState(env.statePath).packages.contains(u"foo"_s));
    }

    void removalFailsWhenDependentsUnreadable() {
        PlanEnv env(k_bar);
        State state;
        state.packages[u"foo"_s] = { pkg(u"foo"_s) };
        const auto plan = env.plan(state);
        env.backend.failDependents = true;

        QVERIFY(!env.apply(plan, state));
        QVERIFY(env.backend.removeCalls.isEmpty());
        QVERIFY(loadState(env.statePath).packages.contains(u"foo"_s));
    }

    void removalKeepsNameSharedByTwoKeys() {
        PlanEnv env(k_gawk);
        State state;
        state.packages[u"awk"_s] = { pkg(u"gawk"_s) };
        state.packages[u"gawk"_s] = { pkg(u"gawk"_s) };
        const auto plan = env.plan(state);
        QCOMPARE(plan.packagesToRemove, QStringList{ u"awk"_s });

        QVERIFY(env.apply(plan, state));
        QVERIFY(env.backend.removeCalls.isEmpty());
        QVERIFY(!loadState(env.statePath).packages.contains(u"awk"_s));
    }

    void removalRemovesUnsharedNames() {
        PlanEnv env(k_bar);
        State state;
        state.packages[u"foo"_s] = { pkg(u"foo"_s) };

        QVERIFY(env.apply(env.plan(state), state));
        QCOMPARE(env.backend.removeCalls, QList<QStringList>{ { u"foo"_s } });
    }

    void failedMarkIsRetriedByNextRun() {
        PlanEnv env(k_gawk);
        FailingMarkBackend backend;
        const auto first = env.plan({});
        QCOMPARE(first.packagesToInstall, QStringList{ u"gawk"_s });

        const auto run = env.applier(first, {}, &backend);
        QSignalSpy finished(run.get(), &Applier::finished);
        run->start();
        QVERIFY(finished.wait(30000));

        QVERIFY(!finished.at(0).at(0).toBool());
        QCOMPARE(finished.at(0).at(1).toString(), u"mark exploded"_s);
        QVERIFY(!loadState(env.statePath).packages.contains(u"gawk"_s));
        QVERIFY(!run->state().packages.contains(u"gawk"_s));
        QCOMPARE(env.plan(loadState(env.statePath)).packagesToInstall, QStringList{ u"gawk"_s });
    }

    void deletingInFinishedSlotIsSafe_data() {
        QTest::addColumn<QString>("mode");
        for (const auto* mode : { "success", "step failure", "after transaction" })
            QTest::newRow(mode) << QString::fromUtf8(mode);
    }

    void deletingInFinishedSlotIsSafe() {
        QFETCH(const QString, mode);
        const Env env;
        FakeBackend backend;
        writeFile(env.dest(u"blocker"_s), "x");
        auto plan = env.plan();
        if (mode == u"step failure")
            plan.place = { change(u"c.txt"_s, env.dest(u"blocker/c.txt"_s)) };
        else if (mode == u"after transaction")
            plan.packagesToInstall = { u"foo"_s };
        plan.hooks.postInstall = { u"true"_s };

        auto* applier =
            new Applier(plan, env.source, {}, &backend, Mode::Unattended, Applier::Phase::Install, env.statePath);
        const QSignalSpy destroyed(applier, &QObject::destroyed);
        connect(applier, &Applier::finished, applier, [applier] {
            delete applier;
        });
        applier->start();

        QTRY_COMPARE_WITH_TIMEOUT(destroyed.size(), 1, 10000);
        QTest::qWait(100);
    }

    void cancelBeforeStartCancelsRun() {
        const Env env;
        auto plan = env.plan();
        plan.hooks.preInstall = { env.hook(u"pre-install"_s) };

        Run run(env, plan, nullptr);
        run.applier.cancel();
        QCOMPARE(run.finished.size(), 0);
        run.applier.start();
        QCOMPARE(run.finished.size(), 0);
        QVERIFY(run.finished.wait(30000));
        QTest::qWait(100);

        QCOMPARE(run.finished.size(), 1);
        QVERIFY(!run.ok());
        QCOMPARE(run.error(), u"cancelled"_s);
        QVERIFY(run.stages.isEmpty());
        QVERIFY(env.logged().isEmpty());
        QVERIFY(!QFile::exists(env.statePath));
        QVERIFY(lockFree(env));
    }

    void cancelWithoutStartEmitsNothing() {
        const Env env;
        Run run(env, env.plan(), nullptr);
        run.applier.cancel();
        QTest::qWait(100);

        QCOMPARE(run.finished.size(), 0);
    }
};

QTEST_GUILESS_MAIN(TestApplier)
#include "applier_test.moc"
