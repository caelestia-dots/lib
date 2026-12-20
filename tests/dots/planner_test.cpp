#include <qbytearray.h>
#include <qdir.h>
#include <qfileinfo.h>
#include <qfuture.h>
#include <qhash.h>
#include <qprocess.h>
#include <qstring.h>
#include <qstringlist.h>
#include <qtemporarydir.h>
#include <qtest.h>

#include <exception>
#include <stdexcept>
#include <tuple>
#include <utility>

#include "caelestia/dots/config.hpp"
#include "caelestia/dots/manifest.hpp"
#include "caelestia/dots/plan.hpp"
#include "caelestia/dots/source.hpp"
#include "caelestia/dots/state.hpp"
#include "common.hpp"
#include "deployer.hpp"
#include "fakebackend.hpp"
#include "fixture.hpp"
#include "planner.hpp"

using namespace caelestia::dots;
using caelestia::packages::Package;
using Qt::StringLiterals::operator""_ba;
using Qt::StringLiterals::operator""_s;

namespace {

constexpr auto k_manifest = R"(
version = 1
packages = ["base"]

[[groups]]
name = "aur_helper"
default = ["paru"]
min = 1
max = 1
[[groups.members]]
name = "paru"
packages = ["paru"]
[[groups.members]]
name = "yay"
packages = ["yay"]

[[groups]]
name = "extras"
min = 0
max = 2
[[groups.members]]
name = "browser"
packages = ["firefox"]
[[groups.members]]
name = "local"
packages = ["local:packages/x"]
)";

Package pkg(const QString& name, const QString& version) {
    return { .name = name, .version = version, .source = u"local"_s };
}

constexpr auto k_fileManifest = R"(
version = 1

[hooks]
post_files = ["echo files"]

[[groups]]
name = "shell"
default = ["foot"]
min = 1
max = 1
[[groups.members]]
name = "foot"
packages = ["foot"]
hooks.post_packages = ["echo foot"]
[[groups.members.entries]]
src = "foot"
dest = "$HOME/.config/foot"
)";

constexpr auto k_transitionManifest = R"(
version = 1

[[groups]]
name = "extras"
default = ["a", "b"]
min = 0
max = 2
[[groups.members]]
name = "a"
hooks.pre_enable = ["pre a"]
[[groups.members]]
name = "b"
hooks.pre_enable = ["pre b"]
)";

constexpr auto k_droppableManifest = R"(
version = 1

[[groups]]
name = "extras"
default = ["x", "y"]
min = 0
max = 2
[[groups.members]]
name = "x"
hooks.pre_disable = ["old"]
[[groups.members]]
name = "y"
)";

constexpr auto k_keptManifest = R"(
version = 1

[[groups]]
name = "extras"
default = ["y"]
min = 0
max = 2
[[groups.members]]
name = "y"
)";

struct Clone {
    QTemporaryDir tmp;
    Source source;

    explicit Clone(const FixtureRepo& repo)
        : source(SourceSpec{ .url = repo.remote, .branch = u"main"_s }, tmp.filePath(u"clone"_s)) {
        source.ensure();
    }

    [[nodiscard]] QString dest(const QString& name = u"out.txt"_s) const { return tmp.filePath(u"dest/"_s + name); }
};

QList<Entry> fileEntry(const QString& src, const QString& dest) {
    return { Entry{ .src = src, .dest = dest } };
}

constexpr auto k_localManifest = R"(
version = 1

[[groups]]
name = "extras"
default = ["lx", "ly"]
min = 0
max = 2
[[groups.members]]
name = "lx"
packages = ["local:packages/x"]
[[groups.members]]
name = "ly"
packages = ["local:packages/y"]
)";

constexpr auto k_treeManifest = R"(
version = 1

[[groups]]
name = "shell"
default = ["foot"]
min = 1
max = 1
[[groups.members]]
name = "foot"
[[groups.members.entries]]
src = "foot"
dest = "$HOME/.config/foot"
[[groups.members.entries]]
src = "ff/user.js"
dest = "$HOME/.mozilla/firefox/*.default*/user.js"
[[groups.members.entries]]
src = "starship.toml"
dest = "$HOME/.config/starship.toml"
)";

class TreeBackend : public FakeBackend {
public:
    QStringList failing;

    [[nodiscard]] QFuture<QList<Package>> lookup(const QString& name) const override {
        if (!name.startsWith(caelestia::packages::k_localPrefix))
            return FakeBackend::lookup(name);

        const auto dir = name.mid(caelestia::packages::k_localPrefix.size());
        const auto base = QFileInfo(dir).fileName();
        if (failing.contains(base))
            return QtFuture::makeExceptionalFuture<QList<Package>>(
                std::make_exception_ptr(std::runtime_error("Unable to read PKGBUILD in " + dir.toStdString())));

        const auto version = readFile(dir + u"/VERSION"_s).trimmed();
        if (version.isEmpty())
            return QtFuture::makeReadyValueFuture(QList<Package>{});
        return QtFuture::makeReadyValueFuture(QList<Package>{ pkg(base, version) });
    }
};

struct HomeGuard {
    QByteArray previous = qgetenv("HOME");

    explicit HomeGuard(const QString& home) { qputenv("HOME", home.toUtf8()); }

    ~HomeGuard() { qputenv("HOME", previous); }
    Q_DISABLE_COPY_MOVE(HomeGuard)
};

State localState(const QString& xVersion) {
    State state;
    state.packages[u"local:packages/x"_s] = { pkg(u"x"_s, xVersion) };
    return state;
}

QString git(const QString& dir, const QStringList& args) {
    QProcess process;
    process.start(u"git"_s, QStringList{ u"-C"_s, dir } + args);
    if (!process.waitForFinished() || process.exitCode() != 0)
        qFatal("git %s failed", qPrintable(args.join(u' ')));
    return QString::fromUtf8(process.readAllStandardOutput()).trimmed();
}

Manifest treeManifest() {
    return parseManifest(QString::fromUtf8(k_treeManifest).replace(u"/.config/starship"_s, u"//.config//starship"_s));
}

Plan removalPlan(const QList<std::pair<QString, caelestia::packages::Dependents>>& packages) {
    Plan plan;
    for (const auto& [name, dependents] : packages) {
        plan.packagesToRemove << name;
        plan.removedPackages[name] = { RemovedPackage{ .name = name, .dependents = dependents } };
    }
    return plan;
}

bool noFilePlanEntries(const Plan& plan) {
    return plan.isEmpty() && plan.stale.isEmpty() && plan.untracked.isEmpty() && plan.remap.isEmpty() &&
           plan.warnings.isEmpty();
}

} // namespace

class TestPlanner : public QObject {
    Q_OBJECT

private slots:

    void installsNewRemovesDropped() {
        const auto manifest = parseManifest(QString::fromUtf8(k_manifest));
        State state;
        state.packages[u"base"_s] = { pkg(u"base"_s, u"1"_s) };
        state.packages[u"zz"_s] = { pkg(u"zz"_s, u"1"_s) };
        state.packages[u"old"_s] = { pkg(u"old"_s, u"1"_s) };
        FakeBackend backend;

        const auto plan = planPackages(manifest, { u"paru"_s, u"browser"_s }, state, {}, &backend);

        QVERIFY(plan.supported);
        QCOMPARE(plan.packagesToInstall, QStringList{ u"firefox"_s });
        QCOMPARE(plan.packagesToRemove, (QStringList{ u"old"_s, u"zz"_s }));
    }

    void helpersOnlyWhenNotInstalled() {
        const auto manifest = parseManifest(QString::fromUtf8(k_manifest));
        FakeBackend backend;

        auto plan = planPackages(manifest, { u"paru"_s }, State(), QString(), &backend);
        QCOMPARE(plan.aurHelpersToInstall, QStringList{ u"paru"_s });

        backend.installedPackages[u"paru"_s] = { pkg(u"paru"_s, u"2"_s) };
        plan = planPackages(manifest, { u"paru"_s }, State(), QString(), &backend);
        QVERIFY(plan.aurHelpersToInstall.isEmpty());
    }

    void localRebuildOnVersionChange() {
        const QTemporaryDir tmp;
        QVERIFY(QDir().mkpath(tmp.filePath(u"packages/x"_s)));
        const auto manifest = parseManifest(QString::fromUtf8(k_manifest));
        State state;
        state.packages[u"base"_s] = { pkg(u"base"_s, u"1"_s) };
        state.packages[u"local:packages/x"_s] = { pkg(u"x"_s, u"1.0-1"_s) };
        FakeBackend backend;
        backend.installedPackages[u"x"_s] = { pkg(u"x"_s, u"1.0-1"_s) };
        backend.installedPackages[u"local:"_s + tmp.filePath(u"packages/x"_s)] = { pkg(u"x"_s, u"1.1-1"_s) };

        const auto plan = planPackages(manifest, { u"paru"_s, u"local"_s }, state, tmp.path(), &backend);

        QCOMPARE(plan.packagesToInstall, QStringList{ u"local:packages/x"_s });
        QVERIFY(plan.warnings.isEmpty());
    }

    void rebuildWhenInstalledIsNewer() {
        const QTemporaryDir tmp;
        QVERIFY(QDir().mkpath(tmp.filePath(u"packages/x"_s)));
        const auto manifest = parseManifest(QString::fromUtf8(k_manifest));
        State state;
        state.packages[u"base"_s] = { pkg(u"base"_s, u"1"_s) };
        state.packages[u"local:packages/x"_s] = { pkg(u"x"_s, u"1.2-1"_s) };
        FakeBackend backend;
        backend.installedPackages[u"x"_s] = { pkg(u"x"_s, u"1.2-1"_s) };
        backend.installedPackages[u"local:"_s + tmp.filePath(u"packages/x"_s)] = { pkg(u"x"_s, u"1.1-1"_s) };

        const auto plan = planPackages(manifest, { u"paru"_s, u"local"_s }, state, tmp.path(), &backend);

        QCOMPARE(plan.packagesToInstall, QStringList{ u"local:packages/x"_s });
    }

    void noRebuildWhenRepoLookupEmpty() {
        const QTemporaryDir tmp;
        QVERIFY(QDir().mkpath(tmp.filePath(u"packages/x"_s)));
        const auto manifest = parseManifest(QString::fromUtf8(k_manifest));
        State state;
        state.packages[u"base"_s] = { pkg(u"base"_s, u"1"_s) };
        state.packages[u"local:packages/x"_s] = { pkg(u"x"_s, u"1.0-1"_s) };
        FakeBackend backend;
        backend.installedPackages[u"x"_s] = { pkg(u"x"_s, u"1.0-1"_s) };

        const auto plan = planPackages(manifest, { u"paru"_s, u"local"_s }, state, tmp.path(), &backend);

        QVERIFY(plan.packagesToInstall.isEmpty());
    }

    void installsThenRebuildsInOrder() {
        const QTemporaryDir tmp;
        QVERIFY(QDir().mkpath(tmp.filePath(u"packages/x"_s)));
        const auto manifest = parseManifest(QString::fromUtf8(k_manifest));
        State state;
        state.packages[u"base"_s] = { pkg(u"base"_s, u"1"_s) };
        state.packages[u"local:packages/x"_s] = { pkg(u"x"_s, u"1.0-1"_s) };
        FakeBackend backend;
        backend.installedPackages[u"x"_s] = { pkg(u"x"_s, u"1.0-1"_s) };
        backend.installedPackages[u"local:"_s + tmp.filePath(u"packages/x"_s)] = { pkg(u"x"_s, u"1.1-1"_s) };

        const auto plan = planPackages(manifest, { u"paru"_s, u"browser"_s, u"local"_s }, state, tmp.path(), &backend);

        QCOMPARE(plan.packagesToInstall, (QStringList{ u"firefox"_s, u"local:packages/x"_s }));
    }

    void localRemovedByUserIsLeftAlone() {
        const QTemporaryDir tmp;
        QVERIFY(QDir().mkpath(tmp.filePath(u"packages/x"_s)));
        const auto manifest = parseManifest(QString::fromUtf8(k_manifest));
        State state;
        state.packages[u"base"_s] = { pkg(u"base"_s, u"1"_s) };
        state.packages[u"local:packages/x"_s] = { pkg(u"x"_s, u"1.0-1"_s) };
        FakeBackend backend;
        backend.installedPackages[u"local:"_s + tmp.filePath(u"packages/x"_s)] = { pkg(u"x"_s, u"1.1-1"_s) };

        const auto plan = planPackages(manifest, { u"paru"_s, u"local"_s }, state, tmp.path(), &backend);

        QVERIFY(plan.packagesToInstall.isEmpty());
    }

    void localMissingDirWarns() {
        const QTemporaryDir tmp;
        const auto manifest = parseManifest(QString::fromUtf8(k_manifest));
        State state;
        state.packages[u"base"_s] = { pkg(u"base"_s, u"1"_s) };
        state.packages[u"local:packages/x"_s] = { pkg(u"x"_s, u"1.0-1"_s) };
        FakeBackend backend;
        backend.installedPackages[u"x"_s] = { pkg(u"x"_s, u"0.9-1"_s) };

        const auto plan = planPackages(manifest, { u"paru"_s, u"local"_s }, state, tmp.path(), &backend);

        QCOMPARE(plan.warnings, QStringList{ u"Missing in repo, skipping: packages/x"_s });
        QVERIFY(plan.packagesToInstall.isEmpty());
        QVERIFY(plan.packagesToRemove.isEmpty());
    }

    void removalRecordsDependents() {
        const auto manifest = parseManifest(QString::fromUtf8(k_manifest));
        State state;
        state.packages[u"base"_s] = { pkg(u"base"_s, u"1"_s) };
        state.packages[u"old"_s] = { pkg(u"old"_s, u"1"_s), pkg(u"base"_s, u"1"_s) };
        FakeBackend backend;
        backend.dependentsOf[u"old"_s] = { .required = { u"app"_s }, .optional = { u"tool"_s } };

        const auto plan = planPackages(manifest, { u"paru"_s, u"browser"_s }, state, {}, &backend);

        QCOMPARE(plan.packagesToRemove, QStringList{ u"old"_s });
        const auto removed = plan.removedPackages.value(u"old"_s);
        QCOMPARE(removed.size(), 1);
        QCOMPARE(removed.first().name, u"old"_s);
        QCOMPARE(removed.first().dependents.required, QStringList{ u"app"_s });
        QCOMPARE(removed.first().dependents.optional, QStringList{ u"tool"_s });
    }

    void removalWarnsWhenDependentsUnreadable() {
        const auto manifest = parseManifest(QString::fromUtf8(k_manifest));
        State state;
        state.packages[u"old"_s] = { pkg(u"old"_s, u"1"_s) };
        FakeBackend backend;
        backend.failDependents = true;

        PackagePlan plan;
        QVERIFY_THROWS_NO_EXCEPTION(plan = planPackages(manifest, { u"paru"_s, u"browser"_s }, state, {}, &backend));

        QCOMPARE(plan.packagesToRemove, QStringList{ u"old"_s });
        QCOMPARE(plan.warnings, QStringList{ u"Could not check what depends on old: dependents exploded"_s });
    }

    void removalsMarkRequiredAsDependency() {
        const auto plan = removalPlan({
            { u"a"_s, { .required = { u"external"_s }, .optional = {} } },
            { u"b"_s, {} },
        });

        const auto actions = removals(plan);

        QCOMPARE(actions.uninstall, QStringList{ u"b"_s });
        QCOMPARE(actions.markAsDependency, QStringList{ u"a"_s });
        QCOMPARE(actions.keys.value(u"a"_s).action, RemovalAction::MarkAsDependency);
        QCOMPARE(actions.keys.value(u"a"_s).requiredBy, QStringList{ u"external"_s });
        QCOMPARE(actions.keys.value(u"b"_s).action, RemovalAction::Uninstall);
    }

    void removalsUninstallDependentsRemovedTogether() {
        const auto plan = removalPlan({
            { u"a"_s, { .required = { u"b"_s }, .optional = {} } },
            { u"b"_s, {} },
        });

        const auto actions = removals(plan);

        QCOMPARE(actions.uninstall, (QStringList{ u"a"_s, u"b"_s }));
        QVERIFY(actions.markAsDependency.isEmpty());
        QVERIFY(actions.keys.value(u"a"_s).requiredBy.isEmpty());
    }

    void removalsFollowBlockedChains() {
        const auto plan = removalPlan({
            { u"a"_s, { .required = { u"b"_s }, .optional = {} } },
            { u"b"_s, { .required = { u"external"_s }, .optional = {} } },
        });

        const auto actions = removals(plan);

        QVERIFY(actions.uninstall.isEmpty());
        QCOMPARE(actions.markAsDependency, (QStringList{ u"a"_s, u"b"_s }));
        QCOMPARE(actions.keys.value(u"a"_s).requiredBy, QStringList{ u"b"_s });
    }

    void removalsKeepLeavesPackageAndBlocksDependencies() {
        auto plan = removalPlan({
            { u"a"_s, { .required = { u"b"_s }, .optional = {} } },
            { u"b"_s, {} },
        });
        plan.packagesToKeep = { u"b"_s };

        const auto actions = removals(plan);

        QVERIFY(actions.uninstall.isEmpty());
        QCOMPARE(actions.markAsDependency, QStringList{ u"a"_s });
        QCOMPARE(actions.keys.value(u"b"_s).action, RemovalAction::Keep);
    }

    void removalsRetainedNamesBlockAndStay() {
        const auto plan = removalPlan({
            { u"a"_s, { .required = { u"kept"_s }, .optional = {} } },
            { u"kept"_s, {} },
        });

        const auto actions = removals(plan, { u"kept"_s });

        QVERIFY(actions.uninstall.isEmpty());
        QCOMPARE(actions.markAsDependency, QStringList{ u"a"_s });
    }

    void removalsCountStayingOptionalDependents() {
        const auto plan = removalPlan({
            { u"a"_s, { .required = {}, .optional = { u"b"_s, u"external"_s } } },
            { u"b"_s, {} },
        });

        const auto actions = removals(plan);

        QCOMPARE(actions.uninstall, (QStringList{ u"a"_s, u"b"_s }));
        QCOMPARE(actions.keys.value(u"a"_s).optionalFor, QStringList{ u"external"_s });
    }

    void nullBackendSkipsPackages() {
        const auto manifest = parseManifest(QString::fromUtf8(k_manifest));

        const auto plan = planPackages(manifest, { u"paru"_s, u"browser"_s }, State(), QString(), nullptr);

        QVERIFY(!plan.supported);
        QVERIFY(plan.packagesToInstall.isEmpty());
        QVERIFY(plan.aurHelpersToInstall.isEmpty());
        QCOMPARE(plan.warnings, QStringList{ u"Package steps skipped: no package backend"_s });
    }

    void firstInstallPlacesEverything() {
        FixtureRepo repo;
        const auto tip = repo.commit({ { u"a.txt"_s, "1" } }, u"first"_s);
        Clone clone(repo);
        writeFile(clone.dest(), "existing");

        const auto plan = planFiles(clone.source, QString(), tip, fileEntry(u"a.txt"_s, clone.dest()), {});

        QCOMPARE(plan.place.size(), 1);
        QCOMPARE(plan.place.first().repoPath, u"a.txt"_s);
        QCOMPARE(plan.place.first().dest, clone.dest());
        QVERIFY(plan.conflicts.isEmpty());
        QVERIFY(plan.warnings.isEmpty());
    }

    void unchangedUpstreamIsSkipped() {
        FixtureRepo repo;
        const auto base = repo.commit({ { u"a.txt"_s, "1" }, { u"b.txt"_s, "1" } }, u"first"_s);
        const auto tip = repo.commit({ { u"b.txt"_s, "2" } }, u"second"_s);
        Clone clone(repo);
        writeFile(clone.dest(), "edited");

        const auto plan =
            planFiles(clone.source, base, tip, fileEntry(u"a.txt"_s, clone.dest()), { { clone.dest(), u"a.txt"_s } });

        QVERIFY(plan.place.isEmpty());
        QVERIFY(plan.conflicts.isEmpty());
        QVERIFY(plan.stale.isEmpty());
    }

    void fastForwardsUneditedFile() {
        FixtureRepo repo;
        const auto base = repo.commit({ { u"a.txt"_s, "1" } }, u"first"_s);
        const auto tip = repo.commit({ { u"a.txt"_s, "2" } }, u"second"_s);
        Clone clone(repo);
        writeFile(clone.dest(), "1");

        const auto plan =
            planFiles(clone.source, base, tip, fileEntry(u"a.txt"_s, clone.dest()), { { clone.dest(), u"a.txt"_s } });

        QCOMPARE(plan.place.size(), 1);
        QCOMPARE(plan.place.first().dest, clone.dest());
        QVERIFY(plan.conflicts.isEmpty());
    }

    void editedFileConflicts() {
        FixtureRepo repo;
        const auto base = repo.commit({ { u"a.txt"_s, "1" } }, u"first"_s);
        const auto tip = repo.commit({ { u"a.txt"_s, "2" } }, u"second"_s);
        Clone clone(repo);
        writeFile(clone.dest(), "mine");

        const auto plan =
            planFiles(clone.source, base, tip, fileEntry(u"a.txt"_s, clone.dest()), { { clone.dest(), u"a.txt"_s } });

        QCOMPARE(plan.conflicts.size(), 1);
        QVERIFY(plan.place.isEmpty());
    }

    void deletedUpstreamUnmodifiedDeletes() {
        FixtureRepo repo;
        const auto base = repo.commit({ { u"a.txt"_s, "1" } }, u"first"_s);
        const auto tip = repo.commit({ { u"a.txt"_s, QByteArray() } }, u"second"_s);
        Clone clone(repo);
        writeFile(clone.dest(), "1");

        const auto plan = planFiles(clone.source, base, tip, {}, { { clone.dest(), u"a.txt"_s } });

        QCOMPARE(plan.deletes, QStringList{ clone.dest() });
        QVERIFY(plan.stale.isEmpty());
    }

    void deletedUpstreamEditedIsStale() {
        FixtureRepo repo;
        const auto base = repo.commit({ { u"a.txt"_s, "1" } }, u"first"_s);
        const auto tip = repo.commit({ { u"a.txt"_s, QByteArray() } }, u"second"_s);
        Clone clone(repo);
        writeFile(clone.dest(), "mine");

        const auto plan = planFiles(clone.source, base, tip, {}, { { clone.dest(), u"a.txt"_s } });

        QCOMPARE(plan.stale, QStringList{ clone.dest() });
        QVERIFY(plan.deletes.isEmpty());
    }

    void userDeletedUpstreamChangedIsNew() {
        FixtureRepo repo;
        const auto base = repo.commit({ { u"a.txt"_s, "1" } }, u"first"_s);
        const auto tip = repo.commit({ { u"a.txt"_s, "2" } }, u"second"_s);
        Clone clone(repo);

        const auto plan =
            planFiles(clone.source, base, tip, fileEntry(u"a.txt"_s, clone.dest()), { { clone.dest(), u"a.txt"_s } });

        QCOMPARE(plan.deletedChanged.size(), 1);
        QCOMPARE(plan.deletedChanged.first().repoPath, u"a.txt"_s);
        QVERIFY(plan.place.isEmpty());
    }

    void userDeletedUpstreamSameIsRespected() {
        FixtureRepo repo;
        const auto base = repo.commit({ { u"a.txt"_s, "1" }, { u"b.txt"_s, "1" } }, u"first"_s);
        const auto tip = repo.commit({ { u"b.txt"_s, "2" } }, u"second"_s);
        Clone clone(repo);

        const auto plan =
            planFiles(clone.source, base, tip, fileEntry(u"a.txt"_s, clone.dest()), { { clone.dest(), u"a.txt"_s } });

        QVERIFY(plan.deletedChanged.isEmpty());
        QVERIFY(plan.place.isEmpty());
        QVERIFY(plan.untracked.isEmpty());
    }

    void goneAndUnmanagedIsUntracked() {
        FixtureRepo repo;
        const auto base = repo.commit({ { u"a.txt"_s, "1" } }, u"first"_s);
        const auto tip = repo.commit({ { u"a.txt"_s, QByteArray() } }, u"second"_s);
        Clone clone(repo);

        const auto plan = planFiles(clone.source, base, tip, {}, { { clone.dest(), u"a.txt"_s } });

        QCOMPARE(plan.untracked, QStringList{ clone.dest() });
    }

    void equalContentMovedSrcRemaps() {
        FixtureRepo repo;
        const auto base = repo.commit({ { u"old.txt"_s, "1" } }, u"first"_s);
        const auto tip = repo.commit({ { u"old.txt"_s, QByteArray() }, { u"new.txt"_s, "1" } }, u"move"_s);
        Clone clone(repo);
        writeFile(clone.dest(), "1");

        const auto plan = planFiles(
            clone.source, base, tip, fileEntry(u"new.txt"_s, clone.dest()), { { clone.dest(), u"old.txt"_s } });

        QCOMPARE(plan.remap.size(), 1);
        QCOMPARE(plan.remap.first().repoPath, u"new.txt"_s);
        QVERIFY(plan.place.isEmpty());
        QVERIFY(plan.conflicts.isEmpty());
    }

    void destBecameDirConflicts() {
        FixtureRepo repo;
        const auto base = repo.commit({ { u"a.txt"_s, "1" } }, u"first"_s);
        const auto tip = repo.commit({ { u"a.txt"_s, ""_ba } }, u"second"_s);
        Clone clone(repo);
        QVERIFY(QDir().mkpath(clone.dest()));

        const auto plan =
            planFiles(clone.source, base, tip, fileEntry(u"a.txt"_s, clone.dest()), { { clone.dest(), u"a.txt"_s } });

        QCOMPARE(plan.conflicts.size(), 1);
        QVERIFY(plan.place.isEmpty());
    }

    void unmanagedUnreadableIsStale() {
        FixtureRepo repo;
        const auto base = repo.commit({ { u"a.txt"_s, "1" } }, u"first"_s);
        const auto tip = repo.commit({ { u"a.txt"_s, QByteArray() } }, u"second"_s);
        Clone clone(repo);
        QVERIFY(QDir().mkpath(clone.dest()));

        const auto plan = planFiles(clone.source, base, tip, {}, { { clone.dest(), u"a.txt"_s } });

        QCOMPARE(plan.stale, QStringList{ clone.dest() });
        QVERIFY(plan.untracked.isEmpty());
        QVERIFY(plan.deletes.isEmpty());
    }

    void unreadableSourceWarnsAndSkips() {
        FixtureRepo repo;
        const auto base = repo.commit({ { u"a.txt"_s, "1" } }, u"first"_s);
        const auto git = [&](const QStringList& args) {
            QProcess process;
            process.setWorkingDirectory(repo.work);
            process.start(u"git"_s, args);
            QVERIFY(process.waitForFinished() && process.exitCode() == 0);
        };
        git({ u"update-index"_s, u"--add"_s, u"--cacheinfo"_s, u"160000,"_s + QString(40, u'a') + u",sub"_s });
        git({ u"commit"_s, u"-m"_s, u"submodule"_s });
        git({ u"push"_s, u"origin"_s, u"HEAD:refs/heads/main"_s });
        Clone clone(repo);
        const auto tip = clone.source.tip();

        const auto plan = planFiles(clone.source, base, tip, fileEntry(u"sub"_s, clone.dest()), {});

        QCOMPARE(plan.warnings, QStringList{ u"Could not read from source, skipping: sub"_s });
        QVERIFY(plan.place.isEmpty());
        QVERIFY(plan.conflicts.isEmpty());
    }

    void missingBaseWritesNewAndWarns() {
        FixtureRepo repo;
        const auto tip = repo.commit({ { u"a.txt"_s, "2" } }, u"first"_s);
        Clone clone(repo);
        writeFile(clone.dest(), "mine");

        const auto plan = planFiles(clone.source, QString(40, u'a'), tip, fileEntry(u"a.txt"_s, clone.dest()),
            { { clone.dest(), u"a.txt"_s } });

        QCOMPARE(plan.conflicts.size(), 1);
        QVERIFY(plan.place.isEmpty());
        QCOMPARE(plan.warnings.size(), 1);
        QCOMPARE(plan.warnings.first(),
            u"The previously applied revision is missing from the dots clone; files that differ from the latest "
            "version will be written as .new instead of updated in place."_s);
    }

    void missingBaseBlobIsStale() {
        FixtureRepo repo;
        const auto base = repo.commit({ { u"other.txt"_s, "1" } }, u"first"_s);
        const auto tip = repo.commit({ { u"other.txt"_s, "2" } }, u"second"_s);
        Clone clone(repo);
        writeFile(clone.dest(), "mine");

        const auto plan = planFiles(clone.source, base, tip, {}, { { clone.dest(), u"gone.txt"_s } });

        QCOMPARE(plan.stale, QStringList{ clone.dest() });
        QVERIFY(plan.deletes.isEmpty());
        QVERIFY(plan.place.isEmpty());
        QVERIFY(plan.conflicts.isEmpty());
        QVERIFY(plan.untracked.isEmpty());
    }

    void newFileDifferingDestConflicts() {
        FixtureRepo repo;
        const auto base = repo.commit({ { u"a.txt"_s, "1" } }, u"first"_s);
        const auto tip = repo.commit({ { u"b.txt"_s, "new" } }, u"second"_s);
        Clone clone(repo);
        writeFile(clone.dest(u"differs.txt"_s), "mine");
        writeFile(clone.dest(u"same.txt"_s), "new");

        auto plan = planFiles(clone.source, base, tip, fileEntry(u"b.txt"_s, clone.dest(u"differs.txt"_s)), {});
        QCOMPARE(plan.conflicts.size(), 1);
        QVERIFY(plan.place.isEmpty());

        plan = planFiles(clone.source, base, tip, fileEntry(u"b.txt"_s, clone.dest(u"same.txt"_s)), {});
        QCOMPARE(plan.place.size(), 1);
        QVERIFY(plan.conflicts.isEmpty());
    }

    void srcWithTrailingSlashIsNormalised() {
        FixtureRepo repo;
        const auto tip = repo.commit({ { u"foot/foot.ini"_s, "x" } }, u"first"_s);
        Clone clone(repo);
        const auto dest = clone.tmp.filePath(u"dest"_s);

        const auto plain = planFiles(clone.source, QString(), tip, fileEntry(u"foot"_s, dest), {});
        const auto slashed = planFiles(clone.source, QString(), tip, fileEntry(u"foot/"_s, dest), {});

        QCOMPARE(plain.place.size(), 1);
        QCOMPARE(plain.place.first().dest, dest + u"/foot.ini"_s);
        QCOMPARE(slashed.place.size(), 1);
        QCOMPARE(slashed.place.first().dest, plain.place.first().dest);
        QCOMPARE(slashed.place.first().repoPath, plain.place.first().repoPath);
    }

    void emptyGlobWarnsAndSkips() {
        FixtureRepo repo;
        const auto tip = repo.commit({ { u"a.txt"_s, "1" } }, u"first"_s);
        Clone clone(repo);
        const auto glob = clone.tmp.filePath(u"nothing-*/a.txt"_s);

        const auto plan = planFiles(clone.source, QString(), tip, fileEntry(u"a.txt"_s, glob), {});

        QVERIFY(plan.place.isEmpty());
        QCOMPARE(plan.warnings, QStringList{ u"Dest glob matched nothing, skipping: "_s + glob });
    }

    void planCombinesSections() {
        FixtureRepo repo;
        const auto tip = repo.commit({ { u"foot/foot.ini"_s, "x" } }, u"first"_s);
        Clone clone(repo);
        const auto manifest = parseManifest(QString::fromUtf8(k_fileManifest));
        const auto home = clone.tmp.filePath(u"home"_s);
        qputenv("HOME", home.toUtf8());

        auto plan = caelestia::dots::plan(manifest, Config(), State(), clone.source, tip, nullptr);
        qputenv("HOME", QDir::tempPath().toUtf8());

        QCOMPARE(plan.revision, tip);
        QCOMPARE(plan.enabled, QStringList{ u"foot"_s });
        QCOMPARE(plan.hooks.postFiles, QStringList{ u"echo files"_s });
        QCOMPARE(plan.hooks.postPackages, QStringList{ u"echo foot"_s });
        QVERIFY(!plan.packagesSupported);
        QCOMPARE(plan.place.size(), 1);
        QCOMPARE(plan.place.first().dest, home + u"/.config/foot/foot.ini"_s);
        QVERIFY(!plan.isEmpty());

        plan.place.clear();
        QVERIFY(!plan.isEmpty());

        plan.newlyEnabled.clear();
        QVERIFY(plan.isEmpty());
    }

    void planRejectsWorkingTreeBehindRevision() {
        FixtureRepo repo;
        repo.commit({ { u"packages/x/VERSION"_s, "1.0-1\n" } }, u"first"_s);
        Clone clone(repo);
        const auto second = repo.commit({ { u"packages/x/VERSION"_s, "1.1-1\n" } }, u"second"_s);
        clone.source.ensure();
        const auto manifest = parseManifest(QString::fromUtf8(k_localManifest));
        TreeBackend backend;

        QVERIFY_THROWS_EXCEPTION(SourceError,
            std::ignore = plan(manifest, Config(), localState(u"1.0-1"_s), clone.source, second, &backend));
    }

    void localBumpPlannedAfterCheckout() {
        FixtureRepo repo;
        repo.commit({ { u"packages/x/VERSION"_s, "1.0-1\n" } }, u"first"_s);
        Clone clone(repo);
        const auto second = repo.commit({ { u"packages/x/VERSION"_s, "1.1-1\n" } }, u"second"_s);
        clone.source.ensure();
        clone.source.checkout(second);
        const auto manifest = parseManifest(QString::fromUtf8(k_localManifest));
        TreeBackend backend;
        backend.installedPackages[u"x"_s] = { pkg(u"x"_s, u"1.0-1"_s) };

        const auto result = plan(manifest, Config(), localState(u"1.0-1"_s), clone.source, second, &backend);

        QCOMPARE(result.packagesToInstall, (QStringList{ u"local:packages/y"_s, u"local:packages/x"_s }));
    }

    void localDeletedPlannedAfterCheckout() {
        FixtureRepo repo;
        repo.commit({ { u"packages/x/VERSION"_s, "1.0-1\n" } }, u"first"_s);
        Clone clone(repo);
        const auto second = repo.commit({ { u"packages/x/VERSION"_s, QByteArray() } }, u"second"_s);
        QFile::remove(QDir(repo.work).filePath(u"packages/x/VERSION"_s));
        clone.source.ensure();
        clone.source.checkout(second);
        const auto manifest = parseManifest(QString::fromUtf8(k_localManifest));
        TreeBackend backend;
        backend.installedPackages[u"x"_s] = { pkg(u"x"_s, u"0.9-1"_s) };

        const auto result = plan(manifest, Config(), localState(u"0.9-1"_s), clone.source, second, &backend);

        QVERIFY(result.warnings.contains(u"Missing in repo, skipping: packages/x"_s));
        QVERIFY(!result.packagesToInstall.contains(u"local:packages/x"_s));
    }

    void failingLookupWarnsAndContinues() {
        FixtureRepo repo;
        const auto tip =
            repo.commit({ { u"packages/x/VERSION"_s, "1.0-1\n" }, { u"packages/y/VERSION"_s, "1.1-1\n" } }, u"first"_s);
        Clone clone(repo);
        const auto manifest = parseManifest(QString::fromUtf8(k_localManifest));
        auto state = localState(u"1.0-1"_s);
        state.packages[u"local:packages/y"_s] = { pkg(u"y"_s, u"1.0-1"_s) };
        TreeBackend backend;
        backend.failing = { u"x"_s };
        backend.installedPackages[u"x"_s] = { pkg(u"x"_s, u"1.0-1"_s) };
        backend.installedPackages[u"y"_s] = { pkg(u"y"_s, u"1.0-1"_s) };

        Plan result;
        QVERIFY_THROWS_NO_EXCEPTION(result = plan(manifest, Config(), state, clone.source, tip, &backend));

        QCOMPARE(result.packagesToInstall, QStringList{ u"local:packages/y"_s });
        QCOMPARE(result.warnings.size(), 1);
        QVERIFY(result.warnings.first().startsWith(u"Could not check packages/x for updates, leaving as-is: "_s));
        QVERIFY(result.warnings.first().contains(u"Unable to read PKGBUILD"_s));
    }

    void missingBaseNeverDeletesUnmanaged() {
        FixtureRepo repo;
        const auto tip = repo.commit({ { u"a.txt"_s, "1" } }, u"first"_s);
        Clone clone(repo);
        writeFile(clone.dest(u"same.txt"_s), "1");
        writeFile(clone.dest(u"differs.txt"_s), "mine");

        const auto plan = planFiles(clone.source, QString(40, u'a'), tip, {},
            { { clone.dest(u"same.txt"_s), u"a.txt"_s }, { clone.dest(u"differs.txt"_s), u"a.txt"_s } });

        QVERIFY(plan.deletes.isEmpty());
        QCOMPARE(plan.stale.size(), 2);
    }

    void nonCommitBaseNeverDeletesUnmanaged() {
        FixtureRepo repo;
        const auto tip = repo.commit({ { u"a.txt"_s, "1" } }, u"first"_s);
        Clone clone(repo);
        const auto tree = git(clone.source.dir(), { u"rev-parse"_s, tip + u"^{tree}"_s });
        QVERIFY(!clone.source.hasRev(tree));
        writeFile(clone.dest(), "1");

        const auto plan = planFiles(clone.source, tree, tip, {}, { { clone.dest(), u"a.txt"_s } });

        QVERIFY(plan.deletes.isEmpty());
        QCOMPARE(plan.stale, QStringList{ clone.dest() });
    }

    void deployedStateRoundTripsToEmptyPlan() {
        FixtureRepo repo;
        const auto tip = repo.commit(
            {
                { u"foot/foot.ini"_s, "a" },
                { u"foot/sub/x.conf"_s, "b" },
                { u"ff/user.js"_s, "c" },
                { u"starship.toml"_s, "d" },
            },
            u"first"_s);
        Clone clone(repo);
        const auto home = clone.tmp.filePath(u"home"_s);
        QVERIFY(QDir().mkpath(home + u"/.mozilla/firefox/abc.default-release"_s));
        const HomeGuard guard(home);
        const auto manifest = treeManifest();
        FakeBackend backend;

        const auto first = plan(manifest, Config(), State(), clone.source, tip, &backend);
        QCOMPARE(first.place.size(), 4);
        State state;
        for (const auto& change : first.place) {
            Deployer::placeFile(clone.source.workingPath(change.repoPath), change.dest);
            state.deployedFiles.insert(change.dest, change.repoPath);
        }
        state.appliedRev = tip;
        state.enabled = first.enabled;

        const auto second = plan(manifest, Config(), state, clone.source, tip, &backend);

        QVERIFY2(noFilePlanEntries(second), "second plan is not empty");
    }

    void deployedStateFastForwardsAtNewRevision() {
        FixtureRepo repo;
        const auto first = repo.commit(
            {
                { u"foot/foot.ini"_s, "a" },
                { u"foot/sub/x.conf"_s, "b" },
                { u"ff/user.js"_s, "c" },
                { u"starship.toml"_s, "d" },
            },
            u"first"_s);
        Clone clone(repo);
        const auto home = clone.tmp.filePath(u"home"_s);
        QVERIFY(QDir().mkpath(home + u"/.mozilla/firefox/abc.default-release"_s));
        const HomeGuard guard(home);
        const auto manifest = treeManifest();
        FakeBackend backend;
        const auto initial = plan(manifest, Config(), State(), clone.source, first, &backend);
        State state;
        for (const auto& change : initial.place) {
            Deployer::placeFile(clone.source.workingPath(change.repoPath), change.dest);
            state.deployedFiles.insert(change.dest, change.repoPath);
        }
        state.appliedRev = first;
        const auto second = repo.commit({ { u"foot/sub/x.conf"_s, "b2" } }, u"second"_s);
        clone.source.ensure();
        clone.source.checkout(second);

        const auto result = plan(manifest, Config(), state, clone.source, second, &backend);

        QCOMPARE(result.place.size(), 1);
        QCOMPARE(result.place.first().repoPath, u"foot/sub/x.conf"_s);
        QVERIFY(result.conflicts.isEmpty());
        QVERIFY(result.warnings.isEmpty());
    }

    void deployedStateWithUnknownAppliedRevConflicts() {
        FixtureRepo repo;
        const auto tip = repo.commit(
            {
                { u"foot/foot.ini"_s, "a" },
                { u"foot/sub/x.conf"_s, "b" },
                { u"ff/user.js"_s, "c" },
                { u"starship.toml"_s, "d" },
            },
            u"first"_s);
        Clone clone(repo);
        const auto home = clone.tmp.filePath(u"home"_s);
        QVERIFY(QDir().mkpath(home + u"/.mozilla/firefox/abc.default-release"_s));
        const HomeGuard guard(home);
        const auto manifest = treeManifest();
        FakeBackend backend;
        const auto initial = plan(manifest, Config(), State(), clone.source, tip, &backend);
        State state;
        for (const auto& change : initial.place) {
            Deployer::placeFile(clone.source.workingPath(change.repoPath), change.dest);
            state.deployedFiles.insert(change.dest, change.repoPath);
        }
        state.appliedRev = QString(40, u'a');
        writeFile(home + u"/.config/foot/foot.ini"_s, "edited");

        const auto result = plan(manifest, Config(), state, clone.source, tip, &backend);

        QCOMPARE(result.conflicts.size(), 1);
        QCOMPARE(result.conflicts.first().dest, home + u"/.config/foot/foot.ini"_s);
        QVERIFY(result.place.isEmpty());
        QCOMPARE(result.warnings.size(), 1);
        QVERIFY(result.warnings.first().startsWith(u"The previously applied revision is missing"_s));
    }

    void overlappingDestsLastEntryWins() {
        FixtureRepo repo;
        const auto tip = repo.commit({ { u"d/a.txt"_s, "dir" }, { u"other/a.txt"_s, "file" } }, u"first"_s);
        Clone clone(repo);
        const auto dir = clone.tmp.filePath(u"dest"_s);
        const QList<Entry> entries{
            Entry{ .src = u"d"_s, .dest = dir },
            Entry{ .src = u"other/a.txt"_s, .dest = dir + u"/a.txt"_s },
        };

        const auto plan = planFiles(clone.source, QString(), tip, entries, {});

        QCOMPARE(plan.place.size(), 1);
        QCOMPARE(plan.place.first().repoPath, u"other/a.txt"_s);
    }

    void planIsEmptyIgnoresInformational() {
        Plan plan;
        plan.warnings << u"w"_s;
        plan.stale << u"s"_s;
        plan.untracked << u"u"_s;
        plan.remap << FileChange{ .repoPath = u"r"_s, .dest = u"d"_s };
        QVERIFY(plan.isEmpty());

        plan.place << FileChange{ .repoPath = u"r"_s, .dest = u"d"_s };
        QVERIFY(!plan.isEmpty());
    }

    void firstPlanEnablesEverything() {
        FixtureRepo repo;
        const auto tip = repo.commit({ { u"manifest.toml"_s, k_transitionManifest } }, u"first"_s);
        Clone clone(repo);
        const auto manifest = parseManifest(QString::fromUtf8(k_transitionManifest));

        const auto result = plan(manifest, Config(), State(), clone.source, tip, nullptr);

        QCOMPARE(result.newlyEnabled, (QStringList{ u"a"_s, u"b"_s }));
        QVERIFY(result.dropped.isEmpty());
        QCOMPARE(result.transitions.preEnable, (QStringList{ u"pre a"_s, u"pre b"_s }));
    }

    void stillEnabledIsQuiet() {
        FixtureRepo repo;
        const auto tip = repo.commit({ { u"manifest.toml"_s, k_transitionManifest } }, u"first"_s);
        Clone clone(repo);
        const auto manifest = parseManifest(QString::fromUtf8(k_transitionManifest));
        State state;
        state.enabled = { u"a"_s, u"b"_s };

        const auto result = plan(manifest, Config(), state, clone.source, tip, nullptr);

        QVERIFY(result.newlyEnabled.isEmpty());
        QVERIFY(result.dropped.isEmpty());
        QCOMPARE(result.transitions, Transitions{});
    }

    void droppedUsesInstalledManifest() {
        FixtureRepo repo;
        const auto first = repo.commit({ { u"manifest.toml"_s, k_droppableManifest } }, u"first"_s);
        const auto second = repo.commit({ { u"manifest.toml"_s, k_keptManifest } }, u"second"_s);
        Clone clone(repo);
        const auto manifest = parseManifest(QString::fromUtf8(k_keptManifest));
        State state;
        state.appliedRev = first;
        state.enabled = { u"x"_s };

        const auto result = plan(manifest, Config(), state, clone.source, second, nullptr);

        QCOMPARE(result.dropped, QStringList{ u"x"_s });
        QCOMPARE(result.transitions.preDisable, QStringList{ u"old"_s });
    }

    void missingInstalledRevHasNoDisableHooks() {
        FixtureRepo repo;
        const auto tip = repo.commit({ { u"manifest.toml"_s, k_keptManifest } }, u"first"_s);
        Clone clone(repo);
        const auto manifest = parseManifest(QString::fromUtf8(k_keptManifest));
        State state;
        state.appliedRev = QString(40, u'1');
        state.enabled = { u"x"_s };

        Plan result;
        QVERIFY_THROWS_NO_EXCEPTION(result = plan(manifest, Config(), state, clone.source, tip, nullptr));

        QCOMPARE(result.dropped, QStringList{ u"x"_s });
        QVERIFY(result.transitions.preDisable.isEmpty());
        QVERIFY(result.transitions.postDisable.isEmpty());
    }

    void componentChangeIsNotEmpty() {
        Plan added;
        added.newlyEnabled << u"a"_s;
        QVERIFY(!added.isEmpty());

        Plan removed;
        removed.dropped << u"a"_s;
        QVERIFY(!removed.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestPlanner)
#include "planner_test.moc"
