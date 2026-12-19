#pragma once

#include <qfuture.h>
#include <qlist.h>
#include <qobject.h>
#include <qobjectdefs.h>
#include <qstring.h>
#include <qstringlist.h>
#include <qstringview.h>
#include <qtypes.h>
#include <qvariant.h>

#include <memory>

namespace caelestia::packages {

enum class Mode : quint8 {
    Unattended,
    Terminal,
    TerminalNoConfirm,
};

enum class InstallReason : quint8 {
    Explicit,
    Dependency,
};

enum class Capability : quint8 {
    None = 0x0,
    ListInstalled = 0x1,
    ListUpdates = 0x2,
    Upgrade = 0x4,
    Install = 0x8,
    Remove = 0x10,
    ManageForeign = 0x20, // Packages outside the sync repos
    LocalPackages = 0x40,
    InstallReason = 0x80,
};
Q_DECLARE_FLAGS(Capabilities, Capability)

struct Package {
    Q_GADGET

public:
    QString name;
    QString version;
    QString source; // Sync db name, "aur", "local", or empty when foreign

    bool operator==(const Package&) const = default;
};

struct Update {
    Package package;
    QString newVersion;

    bool operator==(const Update&) const = default;
};

struct Dependents {
    QStringList required;
    QStringList optional;

    bool operator==(const Dependents&) const = default;
};

struct UpdateCheck {
    QList<Update> updates;
    QStringList warnings; // Non-fatal problems, e.g. a failed refresh; updates may be stale

    bool operator==(const UpdateCheck&) const = default;
};

constexpr QStringView k_localPrefix = u"local:";

class Transaction : public QObject {
    Q_OBJECT

public:
    Transaction();
    ~Transaction() override;

    [[nodiscard]] static std::unique_ptr<Transaction> failed(const QString& reason);

    [[nodiscard]] bool running() const;
    [[nodiscard]] bool succeeded() const;
    [[nodiscard]] const QStringList& output() const;
    // Fails with std::runtime_error carrying the output when the transaction fails
    [[nodiscard]] QFuture<QVariant> result() const;

    virtual void cancel() {}

signals:
    void outputLine(const QString& line);
    void finished(bool ok);

protected:
    void append(const QString& line);
    void finish(bool ok, const QVariant& result = {});

private:
    struct Promise;

    QStringList m_output;
    std::unique_ptr<Promise> m_promise;
    bool m_running = true;
    bool m_succeeded = false;
};

class Backend : public QObject {
    Q_OBJECT

public:
    explicit Backend(Mode mode, QObject* parent = nullptr)
        : QObject(parent)
        , m_mode(mode) {}

    [[nodiscard]] Mode mode() const { return m_mode; }

    [[nodiscard]] virtual QString name() const = 0;
    [[nodiscard]] virtual Capabilities capabilities() const = 0;
    // Futures fail with std::runtime_error when the backend cannot be used at all
    [[nodiscard]] virtual QFuture<QList<Package>> installed() const = 0;
    [[nodiscard]] virtual QFuture<UpdateCheck> updates(bool refresh) const = 0;
    // Installed packages satisfying name, or what a "local:<dir>" PKGBUILD would build
    [[nodiscard]] virtual QFuture<QList<Package>> lookup(const QString& name) const = 0;
    // Installed packages depending on the installed package name
    [[nodiscard]] virtual QFuture<Dependents> dependents(const QString& name) const = 0;

    [[nodiscard]] virtual std::unique_ptr<Transaction> upgrade() const = 0;
    [[nodiscard]] virtual std::unique_ptr<Transaction> install(const QStringList& names) const = 0;
    [[nodiscard]] virtual std::unique_ptr<Transaction> remove(const QStringList& names) const = 0;
    [[nodiscard]] virtual std::unique_ptr<Transaction> mark(const QStringList& names, InstallReason reason) const = 0;

private:
    const Mode m_mode;
};

[[nodiscard]] QList<Backend*> backends(Mode mode, QObject* parent = nullptr);

} // namespace caelestia::packages

Q_DECLARE_OPERATORS_FOR_FLAGS(caelestia::packages::Capabilities)
