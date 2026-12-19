#pragma once

#include <qstring.h>

#include <optional>

#include "caelestia/packages/packages.hpp"
#include "aurhelper.hpp"

namespace caelestia::packages {

class ArchBackend final : public Backend {
    Q_OBJECT

public:
    [[nodiscard]] static ArchBackend* create(Mode mode, QObject* parent = nullptr, const QString& configPath = {});

    [[nodiscard]] QString name() const override;
    [[nodiscard]] Capabilities capabilities() const override;
    [[nodiscard]] QFuture<QList<Package>> installed() const override;
    [[nodiscard]] QFuture<UpdateCheck> updates(bool refresh) const override;
    [[nodiscard]] QFuture<QList<Package>> lookup(const QString& name) const override;
    [[nodiscard]] QFuture<Dependents> dependents(const QString& name) const override;

    [[nodiscard]] std::unique_ptr<Transaction> upgrade() const override;
    [[nodiscard]] std::unique_ptr<Transaction> install(const QStringList& names) const override;
    [[nodiscard]] std::unique_ptr<Transaction> remove(const QStringList& names) const override;
    [[nodiscard]] std::unique_ptr<Transaction> mark(const QStringList& names, InstallReason reason) const override;

private:
    ArchBackend(Mode mode, QString configPath, std::optional<AurHelper> helper, QObject* parent);

    const QString m_configPath;
    const std::optional<AurHelper> m_helper;

    [[nodiscard]] std::unique_ptr<Transaction> run(const QStringList& operation) const;
    [[nodiscard]] std::unique_ptr<Transaction> runOnPackages(
        const QStringList& operation, const QStringList& names) const;
};

} // namespace caelestia::packages
