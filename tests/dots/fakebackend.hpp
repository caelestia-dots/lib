#pragma once

#include <qfuture.h>
#include <qhash.h>
#include <qlist.h>
#include <qmetaobject.h>
#include <qstring.h>
#include <qstringlist.h>
#include <qvariant.h>

#include <exception>
#include <functional>
#include <memory>
#include <stdexcept>
#include <utility>

#include "caelestia/packages/packages.hpp"

class FakeBackend : public caelestia::packages::Backend {
public:
    using Package = caelestia::packages::Package;
    using Transaction = caelestia::packages::Transaction;

    mutable QHash<QString, QList<Package>> installedPackages;
    QHash<QString, caelestia::packages::Dependents> dependentsOf;
    bool tracking = false;
    bool failInstall = false;
    bool failDependents = false;
    std::function<std::unique_ptr<Transaction>()> installTransaction;
    mutable QList<QStringList> installCalls;
    mutable QList<QStringList> removeCalls;
    mutable QList<QStringList> markCalls;
    mutable QList<caelestia::packages::InstallReason> markReasons;

    FakeBackend()
        : Backend(caelestia::packages::Mode::Unattended) {}

    [[nodiscard]] QString name() const override { return QStringLiteral("fake"); }

    [[nodiscard]] caelestia::packages::Capabilities capabilities() const override {
        using caelestia::packages::Capability;
        return Capability::Install | Capability::Remove | Capability::LocalPackages | Capability::InstallReason;
    }

    [[nodiscard]] QFuture<QList<Package>> installed() const override {
        QList<Package> all;
        auto keys = installedPackages.keys();
        keys.sort();
        for (const auto& key : std::as_const(keys))
            all << installedPackages.value(key);
        return QtFuture::makeReadyValueFuture(all);
    }

    [[nodiscard]] QFuture<caelestia::packages::UpdateCheck> updates(bool /*refresh*/) const override {
        return QtFuture::makeReadyValueFuture(caelestia::packages::UpdateCheck{});
    }

    [[nodiscard]] QFuture<QList<Package>> lookup(const QString& name) const override {
        return QtFuture::makeReadyValueFuture(installedPackages.value(name));
    }

    [[nodiscard]] QFuture<caelestia::packages::Dependents> dependents(const QString& name) const override {
        if (failDependents)
            return QtFuture::makeExceptionalFuture<caelestia::packages::Dependents>(
                std::make_exception_ptr(std::runtime_error("dependents exploded")));
        return QtFuture::makeReadyValueFuture(dependentsOf.value(name));
    }

    [[nodiscard]] std::unique_ptr<Transaction> upgrade() const override { return notImplemented(); }

    [[nodiscard]] std::unique_ptr<Transaction> install(const QStringList& names) const override {
        installCalls << names;
        if (installTransaction)
            return installTransaction();
        if (failInstall)
            return Transaction::failed(QStringLiteral("install exploded"));

        QHash<QString, QList<Package>> installedNames;
        for (const auto& name : names)
            installedNames.insert(
                name, { Package{ .name = name, .version = QStringLiteral("1"), .source = QStringLiteral("test") } });
        if (tracking)
            installedPackages.insert(installedNames);
        return std::make_unique<Succeeded>(QVariant::fromValue(installedNames));
    }

    [[nodiscard]] std::unique_ptr<Transaction> remove(const QStringList& names) const override {
        removeCalls << names;
        if (tracking) {
            for (const auto& name : names)
                installedPackages.remove(name);
        }
        return std::make_unique<Succeeded>(QVariant());
    }

    [[nodiscard]] std::unique_ptr<Transaction> mark(
        const QStringList& names, caelestia::packages::InstallReason reason) const override {
        markCalls << names;
        markReasons << reason;
        return std::make_unique<Succeeded>(QVariant());
    }

private:
    class Succeeded : public Transaction {
    public:
        explicit Succeeded(const QVariant& result) {
            QMetaObject::invokeMethod(
                this,
                [this, result] {
                    finish(true, result);
                },
                Qt::QueuedConnection);
        }
    };

    static std::unique_ptr<Transaction> notImplemented() {
        return Transaction::failed(QStringLiteral("not implemented"));
    }
};
