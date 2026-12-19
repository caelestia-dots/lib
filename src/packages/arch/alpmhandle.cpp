#include "alpmhandle.hpp"

#include <qdir.h>
#include <qfile.h>
#include <qfileinfo.h>
#include <qlockfile.h>
#include <qloggingcategory.h>

#include <algorithm>
#include <cstdlib>

#include "caelestia/utils/cache.hpp"

namespace caelestia::packages {

using Qt::StringLiterals::operator""_s;

namespace {

Q_LOGGING_CATEGORY(lcAlpm, "caelestia.packages.alpm", QtInfoMsg)

QString dbPath() {
    return utils::Cache::cacheDir() + u"/packages/alpm"_s;
}

QString str(const char* value) {
    return QString::fromUtf8(value);
}

QStringList takeNames(alpm_list_t* list) {
    QStringList names;
    for (const auto* i = list; i; i = alpm_list_next(i))
        names << str(static_cast<const char*>(i->data));
    alpm_list_free_inner(list, std::free);
    alpm_list_free(list);
    return names;
}

bool linkLocalDb(const QString& systemDbPath, const QString& dbPath) {
    const auto target = QDir::cleanPath(QDir(systemDbPath).filePath(u"local"_s));
    const auto link = QDir(dbPath).filePath(u"local"_s);
    if (!QFileInfo::exists(target)) {
        qCWarning(lcAlpm) << "Local database" << target << "does not exist";
        return false;
    }

    const QFileInfo info(link);
    if (info.isSymLink() && info.symLinkTarget() == target)
        return true;

    QFile::remove(link);
    return QFile::link(target, link);
}

bool seedFile(const QString& source, const QString& target) {
    const QFileInfo sourceInfo(source);
    const QFileInfo targetInfo(target);
    if (!sourceInfo.exists() || (targetInfo.exists() && targetInfo.lastModified() >= sourceInfo.lastModified()))
        return true;

    QFile::remove(target);
    if (!QFile::copy(source, target))
        return false;

    QFile copy(target);
    return copy.open(QIODevice::ReadWrite) &&
           copy.setFileTime(sourceInfo.lastModified(), QFileDevice::FileModificationTime);
}

void seedSyncDbs(const PacmanConf& conf, const QString& dbPath) {
    const QDir system(QDir(conf.dbPath).filePath(u"sync"_s));
    const QDir target(QDir(dbPath).filePath(u"sync"_s));
    if (!QDir().mkpath(target.path()))
        return;

    for (const auto& repo : conf.repos) {
        for (const auto& suffix : { u".db"_s, u".db.sig"_s }) {
            const auto name = repo.name + suffix;
            if (!seedFile(system.filePath(name), target.filePath(name)))
                qCWarning(lcAlpm) << "Unable to seed" << name << "from" << system.path();
        }
    }
}

bool registerRepo(alpm_handle_t* handle, const Repo& repo) {
    auto* db = alpm_register_syncdb(handle, repo.name.toUtf8().constData(), repo.sigLevel);
    if (!db)
        return false;

    alpm_db_set_usage(db, repo.usage);
    return std::ranges::all_of(repo.servers, [db](const QString& server) {
        return alpm_db_add_server(db, server.toUtf8().constData()) == 0;
    });
}

} // namespace

AlpmHandle::AlpmHandle(alpm_handle_t* handle)
    : m_handle(handle) {}

AlpmHandle::~AlpmHandle() {
    alpm_release(m_handle);
}

std::unique_ptr<AlpmHandle> AlpmHandle::open(const PacmanConf& conf) {
    const auto path = dbPath();
    if (!QDir().mkpath(path) || !linkLocalDb(conf.dbPath, path)) {
        qCWarning(lcAlpm) << "Unable to prepare database directory" << path;
        return nullptr;
    }
    seedSyncDbs(conf, path);

    alpm_errno_t err{};
    auto* raw = alpm_initialize(conf.rootDir.toUtf8().constData(), path.toUtf8().constData(), &err);
    if (!raw) {
        qCWarning(lcAlpm) << "Unable to initialise libalpm:" << alpm_strerror(err);
        return nullptr;
    }

    std::unique_ptr<AlpmHandle> handle(new AlpmHandle(raw));
    alpm_option_set_logfile(raw, QDir(path).filePath(u"alpm.log"_s).toUtf8().constData());
    if (!conf.gpgDir.isEmpty())
        alpm_option_set_gpgdir(raw, conf.gpgDir.toUtf8().constData());
    for (const auto& arch : conf.architectures)
        alpm_option_add_architecture(raw, arch.toUtf8().constData());
    for (const auto& pkg : conf.ignorePkgs)
        alpm_option_add_ignorepkg(raw, pkg.toUtf8().constData());
    for (const auto& group : conf.ignoreGroups)
        alpm_option_add_ignoregroup(raw, group.toUtf8().constData());
    if (conf.parallelDownloads > 0)
        alpm_option_set_parallel_downloads(raw, static_cast<unsigned int>(conf.parallelDownloads));

    for (const auto& repo : conf.repos) {
        if (!registerRepo(raw, repo)) {
            qCWarning(lcAlpm) << "Unable to register repository" << repo.name << handle->error();
            return nullptr;
        }
    }

    return handle;
}

QString AlpmHandle::error() const {
    return QString::fromUtf8(alpm_strerror(alpm_errno(m_handle)));
}

alpm_db_t* AlpmHandle::syncDbFor(alpm_pkg_t* local) const {
    for (const auto* i = alpm_get_syncdbs(m_handle); i; i = alpm_list_next(i)) {
        auto* const db = static_cast<alpm_db_t*>(i->data);
        if (alpm_db_get_pkg(db, alpm_pkg_get_name(local)))
            return db;
    }
    return nullptr;
}

std::optional<QString> AlpmHandle::refresh() {
    const QDir dir(dbPath());
    QLockFile lock(dir.filePath(u"refresh.lock"_s));
    QString failure;
    if (!lock.tryLock()) {
        failure = u"Another refresh is in progress"_s;
    } else {
        QFile::remove(dir.filePath(u"db.lck"_s));
        if (alpm_db_update(m_handle, alpm_get_syncdbs(m_handle), 0) < 0)
            failure = u"Unable to refresh databases: "_s + error();
    }

    if (failure.isEmpty())
        return std::nullopt;
    qCWarning(lcAlpm).noquote() << failure;
    return failure;
}

Package AlpmHandle::toPackage(alpm_pkg_t* local) const {
    const auto* db = syncDbFor(local);
    return {
        .name = str(alpm_pkg_get_name(local)),
        .version = str(alpm_pkg_get_version(local)),
        .source = db ? str(alpm_db_get_name(db)) : QString(),
    };
}

QList<Package> AlpmHandle::installed() const {
    QList<Package> packages;
    for (const auto* i = alpm_db_get_pkgcache(alpm_get_localdb(m_handle)); i; i = alpm_list_next(i))
        packages << toPackage(static_cast<alpm_pkg_t*>(i->data));
    return packages;
}

std::optional<Package> AlpmHandle::satisfier(const QString& name) const {
    auto* const local =
        alpm_find_satisfier(alpm_db_get_pkgcache(alpm_get_localdb(m_handle)), name.toUtf8().constData());
    if (!local)
        return std::nullopt;
    return toPackage(local);
}

Dependents AlpmHandle::dependents(const QString& name) const {
    auto* const local = alpm_db_get_pkg(alpm_get_localdb(m_handle), name.toUtf8().constData());
    if (!local)
        return {};
    return {
        .required = takeNames(alpm_pkg_compute_requiredby(local)),
        .optional = takeNames(alpm_pkg_compute_optionalfor(local)),
    };
}

QList<Update> AlpmHandle::updates() const {
    QList<Update> updates;
    auto* const syncDbs = alpm_get_syncdbs(m_handle);
    for (const auto* i = alpm_db_get_pkgcache(alpm_get_localdb(m_handle)); i; i = alpm_list_next(i)) {
        auto* const local = static_cast<alpm_pkg_t*>(i->data);
        if (alpm_pkg_should_ignore(m_handle, local))
            continue;

        auto* const candidate = alpm_sync_get_new_version(local, syncDbs);
        if (!candidate)
            continue;

        updates << Update{
            .package = {
                .name = str(alpm_pkg_get_name(local)),
                .version = str(alpm_pkg_get_version(local)),
                .source = str(alpm_db_get_name(alpm_pkg_get_db(candidate))),
            },
            .newVersion = str(alpm_pkg_get_version(candidate)),
        };
    }
    return updates;
}

} // namespace caelestia::packages
