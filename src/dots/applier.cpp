#include "caelestia/dots/applier.hpp"

#include <qdir.h>
#include <qfileinfo.h>
#include <qfuture.h>
#include <qhash.h>
#include <qlockfile.h>
#include <qmetaobject.h>
#include <qset.h>

#include <exception>
#include <stdexcept>
#include <utility>

#include "aurhelper.hpp"
#include "deployer.hpp"
#include "hooks.hpp"
#include "lock.hpp"
#include "util.hpp"

namespace caelestia::dots {

namespace {

using Qt::StringLiterals::operator""_s;
using packages::Transaction;

bool isLocal(const QString& key) {
    return key.startsWith(packages::k_localPrefix);
}

} // namespace

Applier::Applier(Plan plan, std::shared_ptr<Source> source, State state, packages::Backend* backend,
    packages::Mode mode, Phase phase, QString statePath, QObject* parent)
    : QObject(parent)
    , m_plan(std::move(plan))
    , m_source(std::move(source))
    , m_state(std::move(state))
    , m_backend(backend)
    , m_mode(mode)
    , m_phase(phase)
    , m_statePath(std::move(statePath)) {}

Applier::~Applier() {
    if (m_transaction) {
        m_transaction->disconnect(this);
        m_transaction->cancel();
    }
}

const State& Applier::state() const {
    return m_state;
}

void Applier::start() {
    if (m_started)
        return;

    m_started = true;
    m_running = true;

    if (m_cancelRequested) {
        failLater(u"cancelled"_s);
        return;
    }

    try {
        m_lock = acquireCloneLock(m_source->dir());
    } catch (const std::exception& e) {
        failLater(QString::fromUtf8(e.what()));
        return;
    }
    if (!m_lock) {
        failLater(k_lockHeldMessage);
        return;
    }

    const bool install = m_phase == Phase::Install;
    const bool edit = m_phase == Phase::Edit;
    const auto& hooks = m_plan.hooks;
    const auto phaseName = install ? u"install"_s : u"update"_s;
    const auto phaseCommands = [&](const QStringList& installCommands, const QStringList& updateCommands) {
        if (edit)
            return QStringList{};
        return install ? installCommands : updateCommands;
    };
    m_steps = {
        [this] {
            checkout();
        },
        [this, phaseName, commands = phaseCommands(hooks.preInstall, hooks.preUpdate)] {
            runHooks(u"Running pre-%1 hooks"_s.arg(phaseName), commands);
        },
        [this] {
            runHooks(u"Running pre-disable hooks"_s, m_plan.transitions.preDisable);
        },
        [this] {
            runHooks(u"Running pre-enable hooks"_s, m_plan.transitions.preEnable);
        },
        [this] {
            runHooks(u"Running pre-packages hooks"_s, m_plan.hooks.prePackages);
        },
        [this] {
            announcePackagesSkipped();
        },
        [this] {
            installHelpers();
        },
        [this] {
            installPackages();
        },
        [this] {
            markPackages();
        },
        [this] {
            removePackages();
        },
        [this] {
            runHooks(u"Running post-packages hooks"_s, m_plan.hooks.postPackages);
        },
        [this] {
            runHooks(u"Running pre-files hooks"_s, m_plan.hooks.preFiles);
        },
        [this] {
            installFiles();
        },
        [this] {
            runHooks(u"Running post-files hooks"_s, m_plan.hooks.postFiles);
        },
        [this] {
            runHooks(u"Running post-disable hooks"_s, m_plan.transitions.postDisable);
        },
        [this] {
            runHooks(u"Running post-enable hooks"_s, m_plan.transitions.postEnable);
        },
        [this] {
            recordRevision();
        },
        [this, phaseName, commands = phaseCommands(hooks.postInstall, hooks.postUpdate)] {
            runHooks(u"Running post-%1 hooks"_s.arg(phaseName), commands);
        },
    };

    QMetaObject::invokeMethod(this, &Applier::begin, Qt::QueuedConnection);
}

void Applier::failLater(const QString& error) {
    QMetaObject::invokeMethod(
        this,
        [this, error] {
            complete(false, error);
        },
        Qt::QueuedConnection);
}

void Applier::cancel() {
    if (!m_started) {
        m_cancelRequested = true;
        return;
    }
    if (!m_running)
        return;

    if (auto* const transaction = m_transaction.release()) {
        transaction->disconnect(this);
        transaction->cancel();
        transaction->deleteLater();
    }
    complete(false, u"cancelled"_s);
}

void Applier::begin() {
    if (!m_running)
        return;

    if (packagesActive() && !m_plan.aurHelpersToInstall.isEmpty() && m_mode == packages::Mode::Unattended) {
        complete(false, u"AUR helper install needs a terminal"_s);
        return;
    }
    if (loadState(m_statePath) != m_state) {
        complete(false, u"dots state changed since the check; check again"_s);
        return;
    }
    next();
}

void Applier::next() {
    m_waiting = false;
    while (m_running && !m_waiting && m_index < m_steps.size()) {
        const auto step = m_steps.at(m_index++);
        try {
            step();
        } catch (const std::exception& e) {
            complete(false, QString::fromUtf8(e.what()));
            return;
        }
    }
    if (m_running && !m_waiting)
        complete(true, {});
}

void Applier::complete(bool ok, const QString& error) {
    if (!m_running)
        return;
    m_running = false;
    m_lock.reset();
    emit finished(ok, error);
}

void Applier::save() {
    saveState(m_state, m_statePath);
}

void Applier::saveBestEffort() noexcept {
    try {
        save();
    } catch (const std::exception&) {
        return;
    }
}

void Applier::runHooks(const QString& title, const QStringList& commands) {
    if (commands.isEmpty())
        return;

    emit stepStarted(title);
    if (!m_running)
        return;

    runTransaction(hookTransaction(commands, m_source->dir(), m_mode), {});
}

void Applier::runTransaction(std::unique_ptr<Transaction> transaction, std::function<void(Transaction&)> onSuccess) {
    m_waiting = true;
    m_transaction = std::move(transaction);
    connect(m_transaction.get(), &Transaction::outputLine, this, &Applier::message);
    connect(m_transaction.get(), &Transaction::finished, this, [this, onSuccess = std::move(onSuccess)](bool ok) {
        onTransactionFinished(ok, onSuccess);
    });
}

void Applier::onTransactionFinished(bool ok, const std::function<void(Transaction&)>& onSuccess) {
    auto* const transaction = m_transaction.release();
    if (!transaction)
        return;
    transaction->deleteLater();
    m_waiting = false;

    if (!ok) {
        complete(false, transaction->output().isEmpty() ? u"package operation failed"_s : transaction->output().last());
        return;
    }

    try {
        if (onSuccess)
            onSuccess(*transaction);
    } catch (const std::exception& e) {
        complete(false, QString::fromUtf8(e.what()));
        return;
    }
    if (!m_waiting)
        next();
}

bool Applier::packagesActive() const {
    return m_backend && m_plan.packagesSupported;
}

void Applier::checkout() {
    m_source->checkout(m_plan.revision);
}

void Applier::announcePackagesSkipped() {
    if (!packagesActive())
        emit message(u"package management unavailable, skipping packages"_s);
}

void Applier::installHelpers() {
    if (!packagesActive() || m_plan.aurHelpersToInstall.isEmpty())
        return;

    emit stepStarted(u"Installing AUR helper"_s);
    if (!m_running)
        return;

    runTransaction(m_backend->install({ u"git"_s, u"base-devel"_s }), [this](Transaction&) {
        buildHelper(0);
    });
}

void Applier::buildHelper(qsizetype index) {
    if (index >= m_plan.aurHelpersToInstall.size()) {
        refreshBackend();
        return;
    }

    runTransaction(buildAurHelper(m_plan.aurHelpersToInstall.at(index), m_mode), [this, index](Transaction&) {
        buildHelper(index + 1);
    });
}

void Applier::refreshBackend() {
    const auto found = packages::backends(m_mode, this);
    if (found.isEmpty()) {
        fail<std::runtime_error>(u"no package backend found after installing the AUR helper"_s);
    }
    m_backend = found.first();
}

void Applier::installPackages() {
    if (!packagesActive() || m_plan.packagesToInstall.isEmpty())
        return;

    emit stepStarted(u"Installing packages"_s);
    if (!m_running)
        return;

    QStringList requested;
    QHash<QString, QString> keys;
    for (const auto& key : std::as_const(m_plan.packagesToInstall)) {
        const auto name = isLocal(key) ? u"%1%2"_s.arg(packages::k_localPrefix,
                                             m_source->workingPath(key.mid(packages::k_localPrefix.size())))
                                       : key;
        requested << name;
        keys[name] = key;
    }

    runTransaction(m_backend->install(requested), [this, keys](Transaction& transaction) {
        const auto installed = transaction.result().result().value<QHash<QString, QList<packages::Package>>>();
        QHash<QString, QList<packages::Package>> byKey;
        for (auto it = installed.cbegin(); it != installed.cend(); ++it) {
            const auto key = keys.value(it.key(), it.key());
            byKey.insert(key, it.value());
            if (isLocal(key))
                continue;
            for (const auto& package : it.value())
                m_markNames << package.name;
        }
        m_markNames.removeDuplicates();
        if (canMark() && !m_markNames.isEmpty())
            m_pendingInstalled = std::move(byKey);
        else
            commitInstalled(byKey);
    });
}

void Applier::markPackages() {
    if (m_markNames.isEmpty() || !canMark())
        return;

    runTransaction(m_backend->mark(m_markNames, packages::InstallReason::Explicit), [this](Transaction&) {
        commitInstalled(std::exchange(m_pendingInstalled, {}));
    });
}

bool Applier::canMark() const {
    return packagesActive() && m_backend->capabilities().testFlag(packages::Capability::InstallReason);
}

void Applier::commitInstalled(const QHash<QString, QList<packages::Package>>& installed) {
    m_state.packages.insert(installed);
    save();
}

void Applier::removePackages() {
    if (!packagesActive() || m_plan.packagesToRemove.isEmpty())
        return;

    emit stepStarted(u"Removing packages"_s);
    if (!m_running)
        return;

    QSet<QString> retained;
    for (auto it = m_state.packages.cbegin(); it != m_state.packages.cend(); ++it) {
        if (m_plan.packagesToRemove.contains(it.key()))
            continue;
        for (const auto& package : it.value())
            retained << package.name;
    }

    Plan current;
    current.packagesToRemove = m_plan.packagesToRemove;
    current.packagesToKeep = m_plan.packagesToKeep;
    current.removedPackages = m_plan.removedPackages;
    QStringList names;
    for (const auto& removed : std::as_const(current.removedPackages)) {
        for (const auto& package : removed)
            names << package.name;
    }
    names.removeDuplicates();

    QList<QFuture<packages::Dependents>> queries;
    for (const auto& name : std::as_const(names))
        queries << m_backend->dependents(name);

    m_waiting = true;
    QtFuture::whenAll(queries.begin(), queries.end())
        .then(this, [this, current, retained, names](const QList<QFuture<packages::Dependents>>& done) mutable {
            if (!m_running)
                return;
            m_waiting = false;
            try {
                QHash<QString, packages::Dependents> found;
                for (qsizetype i = 0; i < names.size(); ++i)
                    found.insert(names.at(i), done.at(i).result());
                for (auto& removed : current.removedPackages) {
                    for (auto& package : removed)
                        package.dependents = found.value(package.name);
                }
                uninstall(removals(current, retained));
            } catch (const std::exception& e) {
                complete(false, QString::fromUtf8(e.what()));
                return;
            }
            if (!m_waiting)
                next();
        });
}

void Applier::uninstall(const Removals& actions) {
    const auto forget = [this] {
        for (const auto& key : std::as_const(m_plan.packagesToRemove))
            m_state.packages.remove(key);
        save();
    };
    const auto demote = [this, forget, names = actions.markAsDependency] {
        if (names.isEmpty() || !canMark()) {
            forget();
            return;
        }
        runTransaction(m_backend->mark(names, packages::InstallReason::Dependency), [forget](Transaction&) {
            forget();
        });
    };
    if (actions.uninstall.isEmpty()) {
        demote();
        return;
    }
    runTransaction(m_backend->remove(actions.uninstall), [demote](Transaction&) {
        demote();
    });
}

void Applier::installFiles() {
    const bool hasWork = !(m_plan.place.isEmpty() && m_plan.conflicts.isEmpty() && m_plan.deletedChanged.isEmpty() &&
                           m_plan.deletes.isEmpty());
    if (hasWork) {
        emit stepStarted(u"Installing configs"_s);
        if (!m_running)
            return;
    }

    Deployer deployer;
    placeFiles();
    if (!m_running)
        return;
    writeNewFiles();
    if (!m_running)
        return;
    deleteFiles(deployer);
    if (!m_running)
        return;
    updateBookkeeping();
}

bool Applier::sourceAvailable(const QString& repoPath) {
    if (QFileInfo::exists(m_source->workingPath(repoPath)))
        return true;
    emit message(u"missing in source, skipping: %1"_s.arg(repoPath));
    return false;
}

void Applier::placeFiles() {
    try {
        for (const auto& change : std::as_const(m_plan.place)) {
            if (sourceAvailable(change.repoPath)) {
                Deployer::placeFile(m_source->workingPath(change.repoPath), change.dest);
                m_state.deployedFiles.insert(change.dest, change.repoPath);
            }
            if (!m_running)
                break;
        }
    } catch (const std::exception&) {
        saveBestEffort();
        throw;
    }
    if (!m_plan.place.isEmpty())
        save();
}

void Applier::writeNewFiles() {
    const auto changes = m_plan.conflicts + m_plan.deletedChanged;
    for (const auto& change : changes) {
        if (sourceAvailable(change.repoPath))
            emit message(u"wrote %1"_s.arg(Deployer::writeNew(m_source->workingPath(change.repoPath), change.dest)));
        if (!m_running)
            return;
    }
}

void Applier::deleteFiles(Deployer& deployer) {
    try {
        for (const auto& dest : std::as_const(m_plan.deletes)) {
            Deployer::remove(dest);
            deployer.pruneEmptyDirs(dest, QDir::homePath());
            m_state.deployedFiles.remove(dest);
        }
    } catch (const std::exception&) {
        saveBestEffort();
        throw;
    }
    if (!m_plan.deletes.isEmpty())
        save();
}

void Applier::updateBookkeeping() {
    const auto gone = m_plan.stale + m_plan.untracked;
    for (const auto& dest : gone)
        m_state.deployedFiles.remove(dest);
    for (const auto& change : std::as_const(m_plan.remap))
        m_state.deployedFiles.insert(change.dest, change.repoPath);
    if (!(m_plan.stale.isEmpty() && m_plan.untracked.isEmpty() && m_plan.remap.isEmpty()))
        save();
}

void Applier::recordRevision() {
    m_state.appliedRev = m_plan.revision;
    m_state.enabled = m_plan.enabled;
    m_state.enabled.sort();
    save();
}

} // namespace caelestia::dots
