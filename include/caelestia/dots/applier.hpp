#pragma once

#include <qhash.h>
#include <qlist.h>
#include <qobject.h>
#include <qstring.h>
#include <qstringlist.h>
#include <qtypes.h>

#include <functional>
#include <memory>

#include "caelestia/dots/plan.hpp"
#include "caelestia/dots/source.hpp"
#include "caelestia/dots/state.hpp"
#include "caelestia/packages/packages.hpp"

class QLockFile;

namespace caelestia::dots {

class Deployer;

class Applier : public QObject {
    Q_OBJECT

public:
    enum class Phase : quint8 {
        Install,
        Update,
        Edit,
    };

    enum class Stage : quint8 {
        PreInstallHooks,
        PreUpdateHooks,
        PreDisableHooks,
        PreEnableHooks,
        PrePackagesHooks,
        InstallHelpers,
        InstallPackages,
        RemovePackages,
        PostPackagesHooks,
        PreFilesHooks,
        InstallFiles,
        PostFilesHooks,
        PostDisableHooks,
        PostEnableHooks,
        PostInstallHooks,
        PostUpdateHooks,
    };

    Applier(Plan plan, std::shared_ptr<Source> source, State state, packages::Backend* backend, packages::Mode mode,
        Phase phase, QString statePath = dots::statePath(), QObject* parent = nullptr);
    ~Applier() override;

    void start();
    void cancel();

    [[nodiscard]] const State& state() const;

signals:
    void stepStarted(caelestia::dots::Applier::Stage stage);
    void message(const QString& line);
    void finished(bool ok, const QString& error);

private:
    using Step = std::function<void()>;

    void begin();
    void next();
    void failLater(const QString& error);
    void complete(bool ok, const QString& error);
    void save();
    void saveBestEffort() noexcept;

    void runHooks(Stage stage, const QStringList& commands);
    void runTransaction(
        std::unique_ptr<packages::Transaction> transaction, std::function<void(packages::Transaction&)> onSuccess);
    void onTransactionFinished(bool ok, const std::function<void(packages::Transaction&)>& onSuccess);

    [[nodiscard]] bool packagesActive() const;
    void checkout();
    void announcePackagesSkipped();
    void installHelpers();
    void buildHelper(qsizetype index);
    void refreshBackend();
    void installPackages();
    void markPackages();
    [[nodiscard]] bool canMark() const;
    void commitInstalled(const QHash<QString, QList<packages::Package>>& installed);
    void removePackages();
    void uninstall(const Removals& actions);
    void installFiles();
    [[nodiscard]] bool sourceAvailable(const QString& repoPath);
    void placeFiles();
    void writeNewFiles();
    void deleteFiles(Deployer& deployer);
    void updateBookkeeping();
    void recordRevision();

    Plan m_plan;
    std::shared_ptr<Source> m_source;
    State m_state;
    packages::Backend* m_backend;
    packages::Mode m_mode;
    Phase m_phase;
    QString m_statePath;

    QList<Step> m_steps;
    qsizetype m_index = 0;
    bool m_started = false;
    bool m_cancelRequested = false;
    bool m_running = false;
    bool m_waiting = false;
    std::unique_ptr<QLockFile> m_lock;
    std::unique_ptr<packages::Transaction> m_transaction;
    QStringList m_markNames;
    QHash<QString, QList<packages::Package>> m_pendingInstalled;
};

} // namespace caelestia::dots
