#pragma once

#include <qhash.h>
#include <qlist.h>
#include <qset.h>
#include <qstring.h>
#include <qstringlist.h>
#include <qtypes.h>

#include "caelestia/dots/config.hpp"
#include "caelestia/dots/manifest.hpp"
#include "caelestia/dots/source.hpp"
#include "caelestia/dots/state.hpp"
#include "caelestia/packages/packages.hpp"

namespace caelestia::dots {

struct FileChange {
    QString repoPath;
    QString dest;
};

struct RemovedPackage {
    QString name;
    packages::Dependents dependents;
};

struct Plan {
    QString revision;
    QStringList enabled;
    QStringList aurHelpersToInstall;
    QStringList packagesToInstall;
    QStringList packagesToRemove;                          // Keys dropped from state
    QStringList packagesToKeep;                            // Of packagesToRemove, left installed as explicit
    QHash<QString, QList<RemovedPackage>> removedPackages; // By key in packagesToRemove
    QList<FileChange> place;
    QList<FileChange> conflicts;
    QList<FileChange> deletedChanged;
    QStringList deletes;
    QStringList stale;
    QStringList untracked;
    QList<FileChange> remap;
    Hooks hooks;
    QStringList newlyEnabled;
    QStringList dropped;
    Transitions transitions;
    bool packagesSupported = false;
    QStringList warnings;

    [[nodiscard]] bool isEmpty() const;
};

enum class RemovalAction : quint8 {
    Keep,
    Uninstall,
    MarkAsDependency,
};

struct KeyRemoval {
    RemovalAction action = RemovalAction::Keep;
    QStringList requiredBy; // Dependents staying installed
    QStringList optionalFor;
};

struct Removals {
    QHash<QString, KeyRemoval> keys; // By key in packagesToRemove
    QStringList uninstall;
    QStringList markAsDependency;
};

// Packages still required by one that stays installed are marked as dependencies instead of uninstalled
[[nodiscard]] Removals removals(const Plan& plan, const QSet<QString>& retained = {});

[[nodiscard]] Plan plan(const Manifest& manifest, const Config& config, const State& state, Source& source,
    const QString& revision, const packages::Backend* backend);

} // namespace caelestia::dots
