#pragma once

#include <qfuture.h>
#include <qhash.h>
#include <qlist.h>
#include <qstring.h>

#include <memory>
#include <utility>

#include "caelestia/packages/packages.hpp"

class FakeBackend : public caelestia::packages::Backend {
public:
    using Package = caelestia::packages::Package;
    using Transaction = caelestia::packages::Transaction;

    QHash<QString, QList<Package>> installedPackages;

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

    [[nodiscard]] std::unique_ptr<Transaction> upgrade() const override { return notImplemented(); }

    [[nodiscard]] std::unique_ptr<Transaction> install(const QStringList& /*names*/) const override {
        return notImplemented();
    }

    [[nodiscard]] std::unique_ptr<Transaction> remove(const QStringList& /*names*/) const override {
        return notImplemented();
    }

    [[nodiscard]] std::unique_ptr<Transaction> mark(
        const QStringList& /*names*/, caelestia::packages::InstallReason /*reason*/) const override {
        return notImplemented();
    }

private:
    static std::unique_ptr<Transaction> notImplemented() {
        return Transaction::failed(QStringLiteral("not implemented"));
    }
};
