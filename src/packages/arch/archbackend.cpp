#include "archbackend.hpp"

#include <qdir.h>
#include <qfileinfo.h>
#include <qfuture.h>
#include <qhash.h>
#include <qregularexpression.h>
#include <qstandardpaths.h>

#include <memory>
#include <stdexcept>
#include <utility>

#include "../processtransaction.hpp"
#include "../sequencetransaction.hpp"
#include "alpmhandle.hpp"
#include "pacmanconf.hpp"
#include "srcinfo.hpp"

namespace caelestia::packages {

using Qt::StringLiterals::operator""_s;

namespace {

constexpr QStringView k_defaultConfig = u"/etc/pacman.conf";

std::unique_ptr<AlpmHandle> openHandle(const QString& configPath) {
    const auto conf = readPacmanConf(configPath);
    if (!conf)
        throw std::runtime_error("Unable to read pacman configuration");

    auto handle = AlpmHandle::open(*conf);
    if (!handle)
        throw std::runtime_error("Unable to open package databases");
    return handle;
}

QString localDirectory(const QString& name) {
    return name.mid(k_localPrefix.size());
}

void removePackageArchives(const QString& dir) {
    QDir directory(dir);
    const auto archives = directory.entryList({ u"*.pkg.tar*"_s }, QDir::Files);
    for (const auto& archive : archives)
        directory.remove(archive);
}

std::unique_ptr<Transaction> runCommand(Mode mode, std::optional<AurHelper> helper, const QStringList& operation) {
    const auto cmd = command(mode, helper, operation);
    return std::make_unique<ProcessTransaction>(
        cmd.program, cmd.arguments, transactionEnvironment(mode), mode != Mode::Unattended);
}

std::unique_ptr<Transaction> runOnPackageNames(
    Mode mode, std::optional<AurHelper> helper, const QStringList& operation, const QStringList& names) {
    if (names.isEmpty())
        return Transaction::failed(u"No packages given"_s);
    for (const auto& name : names) {
        if (!isPackageName(name))
            return Transaction::failed(u"Invalid package name: "_s + name);
    }
    return runCommand(mode, helper, operation + QStringList{ u"--"_s } + names);
}

QString dependencyName(const QString& spec) {
    return spec.left(spec.indexOf(QRegularExpression(u"[<>=]"_s)));
}

std::unique_ptr<Transaction> buildLocal(Mode mode, const QString& dir) {
    auto arguments = QStringList{ u"-fsi"_s };
    if (mode != Mode::Terminal)
        arguments << u"--noconfirm"_s;
    if (mode == Mode::Unattended)
        arguments << u"--nocolor"_s;

    auto build = std::make_unique<ProcessTransaction>(
        u"makepkg"_s, arguments, transactionEnvironment(mode), mode != Mode::Unattended, dir);
    QObject::connect(build.get(), &Transaction::finished, build.get(), [dir] {
        removePackageArchives(dir);
    });
    return build;
}

std::unique_ptr<Transaction> installLocal(
    Mode mode, std::optional<AurHelper> helper, const QString& dir, SrcInfo& info) {
    try {
        info = readSrcInfo(dir);
    } catch (const std::runtime_error& e) {
        return Transaction::failed(QString::fromUtf8(e.what()));
    }

    QList<SequenceTransaction::Step> steps;
    if (!info.depends.isEmpty()) {
        QStringList depends;
        for (const auto& spec : std::as_const(info.depends))
            depends << dependencyName(spec);
        steps << [mode, helper, depends = std::move(depends)] {
            return runOnPackageNames(mode, helper, { u"-S"_s, u"--needed"_s, u"--asdeps"_s }, depends);
        };
    }
    steps << [mode, dir] {
        return buildLocal(mode, dir);
    };
    return std::make_unique<SequenceTransaction>(std::move(steps));
}

} // namespace

std::unique_ptr<Transaction> ArchBackend::run(const QStringList& operation) const {
    return runCommand(mode(), m_helper, operation);
}

std::unique_ptr<Transaction> ArchBackend::runOnPackages(const QStringList& operation, const QStringList& names) const {
    return runOnPackageNames(mode(), m_helper, operation, names);
}

ArchBackend::ArchBackend(Mode mode, QString configPath, std::optional<AurHelper> helper, QObject* parent)
    : Backend(mode, parent)
    , m_configPath(std::move(configPath))
    , m_helper(helper) {}

ArchBackend* ArchBackend::create(Mode mode, QObject* parent, const QString& configPath) {
    const auto config = configPath.isEmpty() ? k_defaultConfig.toString() : configPath;
    if (!QFileInfo::exists(config) || QStandardPaths::findExecutable(u"pacman-conf"_s).isEmpty())
        return nullptr;
    return new ArchBackend(mode, config, findAurHelper(), parent);
}

QString ArchBackend::name() const {
    return u"Arch"_s;
}

Capabilities ArchBackend::capabilities() const {
    Capabilities flags = Capability::ListInstalled | Capability::ListUpdates | Capability::Upgrade |
                         Capability::Install | Capability::Remove | Capability::LocalPackages |
                         Capability::InstallReason;
    if (m_helper)
        flags |= Capability::ManageForeign;
    return flags;
}

QFuture<QList<Package>> ArchBackend::installed() const {
    return QtFuture::makeReadyVoidFuture().then(QtFuture::Launch::Async, [config = m_configPath] {
        return openHandle(config)->installed();
    });
}

QFuture<UpdateCheck> ArchBackend::updates(bool refresh) const {
    return QtFuture::makeReadyVoidFuture().then(
        QtFuture::Launch::Async, [config = m_configPath, helper = m_helper, mode = mode(), refresh] {
            std::optional<AurUpdateQuery> aur;
            if (refresh && helper)
                aur.emplace(*helper, mode);

            UpdateCheck check;
            const auto handle = openHandle(config);
            if (refresh) {
                if (const auto error = handle->refresh())
                    check.warnings.append(*error);
            }
            check.updates = handle->updates();

            if (aur) {
                const auto result = aur->finish();
                if (result.ok())
                    cacheAurUpdates(result.updates);
                else
                    check.warnings.append(result.error);
            }
            check.updates += cachedAurUpdates();
            return check;
        });
}

QFuture<QList<Package>> ArchBackend::lookup(const QString& name) const {
    return QtFuture::makeReadyVoidFuture().then(QtFuture::Launch::Async, [config = m_configPath, name] {
        if (!isLocalPackage(name)) {
            const auto found = openHandle(config)->satisfier(name);
            return found ? QList<Package>{ *found } : QList<Package>{};
        }

        const auto info = readSrcInfo(name.mid(k_localPrefix.size()));
        QList<Package> built;
        for (const auto& pkg : info.names)
            built << Package{ .name = pkg, .version = info.version, .source = u"local"_s };
        return built;
    });
}

QFuture<Dependents> ArchBackend::dependents(const QString& name) const {
    return QtFuture::makeReadyVoidFuture().then(QtFuture::Launch::Async, [config = m_configPath, name] {
        return openHandle(config)->dependents(name);
    });
}

std::unique_ptr<Transaction> ArchBackend::upgrade() const {
    return run({ u"-Syu"_s });
}

std::unique_ptr<Transaction> ArchBackend::install(const QStringList& names) const {
    if (names.isEmpty())
        return Transaction::failed(u"No packages given"_s);

    QStringList ordinary;
    QStringList locals;
    for (const auto& name : names) {
        if (isLocalPackage(name))
            locals << name;
        else if (isPackageName(name))
            ordinary << name;
        else
            return Transaction::failed(u"Invalid package name: "_s + name);
    }
    ordinary.removeDuplicates();
    locals.removeDuplicates();

    QList<SequenceTransaction::Step> steps;
    if (!ordinary.isEmpty()) {
        steps << [mode = mode(), helper = m_helper, ordinary] {
            return runOnPackageNames(mode, helper, { u"-S"_s, u"--needed"_s }, ordinary);
        };
    }
    QList<std::pair<QString, std::shared_ptr<SrcInfo>>> localInfos;
    for (const auto& local : std::as_const(locals)) {
        const auto info = std::make_shared<SrcInfo>();
        localInfos.append({ local, info });
        steps << [mode = mode(), helper = m_helper, dir = localDirectory(local), info] {
            return installLocal(mode, helper, dir, *info);
        };
    }

    return std::make_unique<SequenceTransaction>(std::move(steps), [config = m_configPath, ordinary, localInfos] {
        const auto handle = openHandle(config);
        QHash<QString, QList<Package>> installed;
        for (const auto& name : ordinary) {
            const auto found = handle->satisfier(name);
            installed.insert(name, found ? QList<Package>{ *found } : QList<Package>{});
        }
        for (const auto& [local, info] : localInfos) {
            QList<Package> built;
            for (const auto& pkg : std::as_const(info->names)) {
                if (const auto found = handle->satisfier(pkg))
                    built << *found;
            }
            installed.insert(local, built);
        }
        return QVariant::fromValue(installed);
    });
}

std::unique_ptr<Transaction> ArchBackend::remove(const QStringList& names) const {
    return runOnPackages({ u"-Rns"_s }, names);
}

std::unique_ptr<Transaction> ArchBackend::mark(const QStringList& names, InstallReason reason) const {
    const auto flag = reason == InstallReason::Explicit ? u"--asexplicit"_s : u"--asdeps"_s;
    return runOnPackages({ u"-D"_s, flag }, names);
}

} // namespace caelestia::packages
