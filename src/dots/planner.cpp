#include "planner.hpp"

#include <qbytearray.h>
#include <qdir.h>
#include <qfile.h>
#include <qfileinfo.h>
#include <qfuture.h>
#include <qhash.h>
#include <qlist.h>
#include <qset.h>

#include <algorithm>
#include <exception>
#include <optional>

#include "caelestia/dots/paths.hpp"
#include "util.hpp"

namespace caelestia::dots {

namespace {

using Qt::StringLiterals::operator""_s;

QList<packages::Package> lookup(const packages::Backend* backend, const QString& name) {
    return backend->lookup(name).result();
}

bool needsRebuild(const packages::Backend* backend, const QList<packages::Package>& stored, const QString& absDir) {
    QList<packages::Package> installed;
    for (const auto& pkg : stored)
        installed << lookup(backend, pkg.name);
    if (installed.isEmpty())
        return false;

    const auto repo = lookup(backend, packages::k_localPrefix + absDir);
    if (repo.isEmpty())
        return false;

    return std::ranges::any_of(installed, [&](const auto& pkg) {
        return pkg.version != repo.first().version;
    });
}

std::optional<QByteArray> readLocal(const QString& path) {
    if (QFileInfo(path).isDir())
        return std::nullopt;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return std::nullopt;
    auto data = file.readAll();
    if (file.error() != QFileDevice::NoError)
        return std::nullopt;
    return data;
}

struct Deploy {
    QHash<QString, QString> srcByDest;
    QStringList order;
};

Deploy collectDeploy(const Source& source, const QString& tip, const QList<Entry>& entries, QStringList& warnings) {
    Deploy deploy;
    for (const auto& entry : entries) {
        const auto src = QDir::cleanPath(entry.src);
        const auto repoFiles = source.filesAt(tip, src);
        const auto dests = expandDests(entry.dest);
        if (dests.isEmpty()) {
            warnings << u"Dest glob matched nothing, skipping: "_s + entry.dest;
            continue;
        }
        for (const auto& dest : dests) {
            for (const auto& repoFile : repoFiles) {
                const auto rel = repoFile == src ? QString() : repoFile.mid(src.size() + 1);
                const auto key = QDir::cleanPath(dest + u"/"_s + rel);
                if (!deploy.srcByDest.contains(key))
                    deploy.order << key;
                deploy.srcByDest.insert(key, repoFile);
            }
        }
    }
    return deploy;
}

class Classifier {
public:
    Classifier(Source& source, FilePlan& plan, const Deploy& deploy, const QString& base, const QString& tip,
        bool hasBase, const QSet<QString>& changed)
        : m_source(source)
        , m_plan(plan)
        , m_deploy(deploy)
        , m_base(base)
        , m_tip(tip)
        , m_hasBase(hasBase)
        , m_changed(changed) {}

    void deployed(const QString& dest, const QString& src) {
        const auto destKey = QDir::cleanPath(dest);
        const auto managed = m_deploy.srcByDest.constFind(destKey);
        if (managed == m_deploy.srcByDest.constEnd())
            unmanaged(dest, destKey, src);
        else
            managedFile(dest, destKey, src, managed.value());
    }

    void fresh(const QSet<QString>& deployedKeys) {
        for (const auto& dest : m_deploy.order) {
            if (deployedKeys.contains(dest))
                continue;
            const auto& src = m_deploy.srcByDest.value(dest);
            QByteArray content;
            try {
                content = m_source.blobAt(m_tip, src);
            } catch (const SourceError&) {
                m_plan.warnings << u"Could not read from source, skipping: "_s + src;
                continue;
            }
            const FileChange change{ .repoPath = src, .dest = dest };
            if (!QFileInfo::exists(dest) || content == readLocal(dest))
                m_plan.place << change;
            else
                m_plan.conflicts << change;
        }
    }

private:
    Source& m_source;
    FilePlan& m_plan;
    const Deploy& m_deploy;
    const QString& m_base;
    const QString& m_tip;
    bool m_hasBase;
    const QSet<QString>& m_changed;

    std::optional<QByteArray> tryRead(const QString& rev, const QString& path, const QString& destKey) {
        try {
            return m_source.blobAt(rev, path);
        } catch (const SourceError&) {
            m_plan.stale << destKey;
            return std::nullopt;
        }
    }

    void unmanaged(const QString& dest, const QString& destKey, const QString& src) {
        if (!QFileInfo::exists(dest)) {
            m_plan.untracked << destKey;
            return;
        }
        const auto local = readLocal(dest);
        if (!local || !m_hasBase) {
            m_plan.stale << destKey;
            return;
        }
        const auto old = tryRead(m_base, src, destKey);
        if (!old)
            return;
        if (*old == *local)
            m_plan.deletes << destKey;
        else
            m_plan.stale << destKey;
    }

    void managedFile(const QString& dest, const QString& destKey, const QString& src, const QString& newSrc) {
        const FileChange change{ .repoPath = newSrc, .dest = destKey };
        const bool unchanged = m_hasBase && newSrc == src && !m_changed.contains(newSrc);
        if (!QFileInfo::exists(dest)) {
            if (!unchanged)
                m_plan.deletedChanged << change;
            return;
        }
        if (unchanged)
            return;

        const auto content = readLocal(dest);
        if (!content) {
            m_plan.conflicts << change;
            return;
        }
        const auto latest = tryRead(m_tip, newSrc, destKey);
        if (!latest)
            return;
        if (*latest == *content) {
            if (newSrc != src)
                m_plan.remap << change;
            return;
        }
        if (!m_hasBase) {
            m_plan.conflicts << change;
            return;
        }
        const auto old = tryRead(m_base, src, destKey);
        if (!old)
            return;
        if (*old == *content)
            m_plan.place << change;
        else
            m_plan.conflicts << change;
    }
};

} // namespace

std::optional<Manifest> manifestAt(const Source& source, const QString& rev) {
    try {
        return parseManifest(source.textAt(rev, k_manifestFile.toString()));
    } catch (const SourceError&) {
        return std::nullopt;
    } catch (const ManifestError&) {
        return std::nullopt;
    }
}

bool Plan::isEmpty() const {
    return aurHelpersToInstall.isEmpty() && packagesToInstall.isEmpty() && packagesToRemove.isEmpty() &&
           place.isEmpty() && conflicts.isEmpty() && deletedChanged.isEmpty() && deletes.isEmpty() &&
           newlyEnabled.isEmpty() && dropped.isEmpty();
}

namespace {

void planRemovals(const QStringList& desired, const State& state, const packages::Backend* backend, PackagePlan& plan) {
    QSet<QString> retained;
    for (const auto& key : desired) {
        if (!key.startsWith(packages::k_localPrefix))
            retained << key;
    }
    for (auto it = state.packages.cbegin(); it != state.packages.cend(); ++it) {
        if (!desired.contains(it.key())) {
            plan.packagesToRemove << it.key();
            continue;
        }
        for (const auto& package : it.value())
            retained << package.name;
    }
    plan.packagesToRemove.sort();

    for (const auto& key : std::as_const(plan.packagesToRemove)) {
        QList<RemovedPackage> removed;
        const auto stored = state.packages.value(key);
        for (const auto& package : stored) {
            if (retained.contains(package.name))
                continue;
            RemovedPackage entry{ .name = package.name, .dependents = {} };
            try {
                entry.dependents = backend->dependents(package.name).result();
            } catch (const std::exception& e) {
                plan.warnings << u"Could not check what depends on "_s + package.name + u": "_s +
                                     QString::fromUtf8(e.what());
            }
            removed << entry;
        }
        plan.removedPackages.insert(key, removed);
    }
}

QStringList names(const QList<RemovedPackage>& packages) {
    QStringList out;
    for (const auto& package : packages)
        out << package.name;
    return out;
}

QStringList stayingDependents(const QStringList& dependents, const QStringList& own, const QSet<QString>& gone) {
    QStringList out;
    for (const auto& dependent : dependents) {
        if (!gone.contains(dependent) && !own.contains(dependent))
            out << dependent;
    }
    return out;
}

// Drops names required by a package staying installed until none are
QSet<QString> uninstallable(QSet<QString> gone, const QHash<QString, packages::Dependents>& dependents) {
    const auto stays = [&gone](const QString& name) {
        return !gone.contains(name);
    };
    for (bool changed = true; changed;) {
        changed = false;
        for (auto it = gone.begin(); it != gone.end();) {
            if (std::ranges::any_of(dependents.value(*it).required, stays)) {
                it = gone.erase(it);
                changed = true;
            } else {
                ++it;
            }
        }
    }
    return gone;
}

} // namespace

PackagePlan planPackages(const Manifest& manifest, const QStringList& enabled, const State& state,
    const QString& cloneDir, const packages::Backend* backend) {
    PackagePlan plan;
    plan.supported = backend && backend->capabilities().testFlag(packages::Capability::Install);
    if (!plan.supported) {
        plan.warnings << u"Package steps skipped: no package backend"_s;
        return plan;
    }

    const auto helpers = manifest.aurHelpersFor(enabled);
    for (const auto& helper : helpers) {
        if (lookup(backend, helper).isEmpty())
            plan.aurHelpersToInstall << helper;
    }

    const auto desired = manifest.packagesFor(enabled);
    QStringList rebuilds;
    for (const auto& key : desired) {
        const auto stored = state.packages.constFind(key);
        if (stored == state.packages.constEnd()) {
            plan.packagesToInstall << key;
            continue;
        }
        if (!key.startsWith(packages::k_localPrefix))
            continue;

        const auto rel = key.mid(packages::k_localPrefix.size());
        const auto absDir = cloneDir + u"/"_s + rel;
        if (!QFileInfo(absDir).isDir()) {
            plan.warnings << u"Missing in repo, skipping: "_s + rel;
            continue;
        }
        try {
            if (needsRebuild(backend, stored.value(), absDir))
                rebuilds << key;
        } catch (const std::exception& e) {
            plan.warnings << u"Could not check "_s + rel + u" for updates, leaving as-is: "_s +
                                 QString::fromUtf8(e.what());
        }
    }
    plan.packagesToInstall << rebuilds;

    planRemovals(desired, state, backend, plan);
    return plan;
}

Removals removals(const Plan& plan, const QSet<QString>& retained) {
    QHash<QString, packages::Dependents> dependents;
    QSet<QString> kept = retained;
    QSet<QString> letGo;
    for (const auto& key : std::as_const(plan.packagesToRemove)) {
        const bool keep = plan.packagesToKeep.contains(key);
        const auto removed = plan.removedPackages.value(key);
        for (const auto& package : removed) {
            dependents.insert(package.name, package.dependents);
            (keep ? kept : letGo) << package.name;
        }
    }
    letGo.subtract(kept);
    const auto gone = uninstallable(letGo, dependents);

    Removals out;
    for (const auto& key : std::as_const(plan.packagesToRemove)) {
        KeyRemoval removal;
        removal.action = plan.packagesToKeep.contains(key) ? RemovalAction::Keep : RemovalAction::Uninstall;
        const auto own = names(plan.removedPackages.value(key));
        for (const auto& name : own) {
            const auto found = dependents.value(name);
            removal.requiredBy << stayingDependents(found.required, own, gone);
            removal.optionalFor << stayingDependents(found.optional, own, gone);
            if (!letGo.contains(name))
                continue;
            if (gone.contains(name)) {
                out.uninstall << name;
            } else {
                out.markAsDependency << name;
                removal.action = RemovalAction::MarkAsDependency;
            }
        }
        removal.requiredBy.removeDuplicates();
        removal.optionalFor.removeDuplicates();
        out.keys.insert(key, removal);
    }
    out.uninstall.removeDuplicates();
    out.uninstall.sort();
    out.markAsDependency.removeDuplicates();
    out.markAsDependency.sort();
    return out;
}

FilePlan planFiles(Source& source, const QString& base, const QString& tip, const QList<Entry>& entries,
    const QHash<QString, QString>& deployed) {
    FilePlan plan;
    const bool hasBase = !base.isEmpty() && source.hasRev(base);
    if (!base.isEmpty() && !hasBase)
        plan.warnings << u"The previously applied revision is missing from the dots clone; files that differ from "
                         "the latest version will be written as .new instead of updated in place."_s;

    const auto deploy = collectDeploy(source, tip, entries, plan.warnings);
    if (base.isEmpty()) {
        for (const auto& dest : deploy.order)
            plan.place << FileChange{ .repoPath = deploy.srcByDest.value(dest), .dest = dest };
        return plan;
    }

    QSet<QString> changed;
    if (hasBase) {
        const auto files = source.changedFiles(base, tip);
        changed = QSet<QString>(files.begin(), files.end());
    }

    Classifier classifier(source, plan, deploy, base, tip, hasBase, changed);
    auto deployedDests = deployed.keys();
    deployedDests.sort();
    QSet<QString> deployedKeys;
    for (const auto& dest : std::as_const(deployedDests)) {
        deployedKeys << QDir::cleanPath(dest);
        classifier.deployed(dest, deployed.value(dest));
    }
    classifier.fresh(deployedKeys);
    return plan;
}

Plan plan(const Manifest& manifest, const Config& config, const State& state, Source& source, const QString& revision,
    const packages::Backend* backend) {
    if (const auto head = source.head(); head != revision)
        fail<SourceError>(u"Working tree is at "_s + head + u", check out "_s + revision + u" before planning"_s);

    const auto enabled = manifest.enabled(config);
    const auto pkg = planPackages(manifest, enabled, state, source.dir(), backend);
    const auto files = planFiles(source, state.appliedRev, revision, manifest.entriesFor(enabled), state.deployedFiles);

    auto previous = state.enabled;
    previous.sort();
    auto current = enabled;
    current.sort();

    Plan result;
    for (const auto& name : std::as_const(current)) {
        if (!previous.contains(name))
            result.newlyEnabled << name;
    }
    for (const auto& name : std::as_const(previous)) {
        if (!current.contains(name))
            result.dropped << name;
    }
    const auto enable = manifest.transitionsFor(result.newlyEnabled);
    result.transitions.preEnable = enable.preEnable;
    result.transitions.postEnable = enable.postEnable;
    if (!result.dropped.isEmpty()) {
        const auto installed =
            state.appliedRev == revision ? std::optional(manifest) : manifestAt(source, state.appliedRev);
        if (installed) {
            const auto disable = installed->transitionsFor(result.dropped);
            result.transitions.preDisable = disable.preDisable;
            result.transitions.postDisable = disable.postDisable;
        }
    }

    result.revision = revision;
    result.enabled = enabled;
    result.aurHelpersToInstall = pkg.aurHelpersToInstall;
    result.packagesToInstall = pkg.packagesToInstall;
    result.packagesToRemove = pkg.packagesToRemove;
    result.removedPackages = pkg.removedPackages;
    result.packagesSupported = pkg.supported;
    result.place = files.place;
    result.conflicts = files.conflicts;
    result.deletedChanged = files.deletedChanged;
    result.remap = files.remap;
    result.deletes = files.deletes;
    result.stale = files.stale;
    result.untracked = files.untracked;
    result.hooks = manifest.hooksFor(enabled);
    result.warnings = pkg.warnings + files.warnings;
    return result;
}

} // namespace caelestia::dots
