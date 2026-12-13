#include "caelestia/dots/legacy.hpp"

#include <qdir.h>
#include <qfile.h>
#include <qfileinfo.h>
#include <qjsonarray.h>
#include <qjsondocument.h>
#include <qjsonobject.h>
#include <qjsonvalue.h>
#include <qprocess.h>
#include <qset.h>

#include <array>
#include <stdexcept>
#include <tuple>

#include "caelestia/dots/generator.hpp"
#include "caelestia/packages/packages.hpp"
#include "util.hpp"

using Qt::StringLiterals::operator""_L1;
using Qt::StringLiterals::operator""_s;

namespace caelestia::dots::legacy {

namespace {

using packages::Package;

Package named(const QString& name) {
    return Package{ .name = name, .version = {}, .source = {} };
}

QJsonObject readObject(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

SourceSpec readSource(const QString& cliJsonPath) {
    SourceSpec source;
    const auto dots = readObject(cliJsonPath).value(u"dots").toObject();
    if (const auto url = dots.value(u"url"); url.isString())
        source.url = url.toString();
    if (const auto branch = dots.value(u"branch"); branch.isString())
        source.branch = branch.toString();
    return source;
}

constexpr std::array<QLatin1StringView, 14> k_confs = {
    {
        "hypr"_L1,
        "starship.toml"_L1,
        "foot"_L1,
        "fish"_L1,
        "fastfetch"_L1,
        "uwsm"_L1,
        "btop"_L1,
        "spicetify"_L1,
        "Code/User/settings.json"_L1,
        "VSCodium/User/settings.json"_L1,
        "Code/User/keybindings.json"_L1,
        "VSCodium/User/keybindings.json"_L1,
        "code-flags.conf"_L1,
        "codium-flags.conf"_L1,
    },
};

bool isInside(const QString& path, const QString& dir) {
    return path.startsWith(QDir::cleanPath(dir) + u'/');
}

QString findRepo(QString path, const QString& home) {
    QProcess git;
    git.setStandardInputFile(QProcess::nullDevice());
    git.setStandardErrorFile(QProcess::nullDevice());
    git.start(u"git"_s, { u"-C"_s, path, u"remote"_s, u"get-url"_s, u"origin"_s });
    if (!git.waitForFinished(60000)) {
        git.kill();
        git.waitForFinished();
        return {};
    }
    if (git.exitStatus() != QProcess::NormalExit || git.exitCode() != 0)
        return {};
    if (QString::fromUtf8(git.readAllStandardOutput()).trimmed() != k_legacyUrl)
        return {};

    const auto root = QDir::cleanPath(home);
    if (!isInside(path, root))
        return {};

    while (path != root && !QFileInfo(path + u"/.git"_s).isDir())
        path = QFileInfo(path).path();
    return path != root ? path : QString();
}

QStringList filterLinks(const QStringList& candidates, const QString& legacyDir) {
    QStringList result;
    for (const auto& path : candidates) {
        const QFileInfo info(path);
        if (!info.isSymLink())
            continue;

        const auto target = info.exists() ? info.canonicalFilePath() : QDir::cleanPath(info.symLinkTarget());
        if (isInside(target, legacyDir))
            result << path;
    }
    return result;
}

QString copyArchive(const QString& from, const QString& to) {
    QProcess cp;
    cp.setStandardInputFile(QProcess::nullDevice());
    cp.start(u"cp"_s, { u"-a"_s, u"--"_s, from, to });
    if (!cp.waitForFinished(-1) || cp.exitStatus() != QProcess::NormalExit || cp.exitCode() != 0)
        return QString::fromUtf8(cp.readAllStandardError()).trimmed();
    return {};
}

void dereferenceLink(const QString& link, const QString& target) {
    const auto bak = link + u".bak"_s;
    if (!QFile::rename(link, bak))
        throw std::runtime_error("cannot rename link");

    const auto error = copyArchive(target, link);
    if (!error.isEmpty()) {
        if (!removePath(link) || !QFile::rename(bak, link))
            fail<std::runtime_error>(u"%1; link left at %2"_s.arg(error, bak));
        fail<std::runtime_error>(error);
    }
    std::ignore = QFile::remove(bak);
}

} // namespace

QString detect(const Dirs& dirs) {
    for (const auto& conf : k_confs) {
        const QFileInfo info(dirs.config + u'/' + conf);
        if (!info.isSymLink() || !info.exists())
            continue;

        const auto repo = findRepo(info.canonicalFilePath(), dirs.home);
        if (!repo.isEmpty())
            return repo;
    }
    return findRepo(QDir::cleanPath(dirs.data + u"/caelestia"_s), dirs.home);
}

QStringList symlinks(const QString& legacyDir, const Dirs& dirs) {
    if (legacyDir.isEmpty())
        return {};

    QStringList confs;
    for (const auto& conf : k_confs)
        confs << dirs.config + u'/' + conf;

    QStringList extras;
    const QDir zen(dirs.home + u"/.zen"_s);
    const auto profiles = zen.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const auto& profile : profiles)
        extras << zen.filePath(profile + u"/chrome/userChrome.css"_s);
    extras << dirs.home + u"/.local/lib/caelestia/caelestiafox"_s;

    return filterLinks(confs, legacyDir) + filterLinks(extras, legacyDir);
}

QStringList dereference(const QStringList& links) {
    QStringList warnings;
    for (const auto& link : links) {
        const auto target = QFileInfo(link).canonicalFilePath();
        if (target.isEmpty())
            continue;

        try {
            dereferenceLink(link, target);
        } catch (const std::exception& e) {
            warnings << u"failed to preserve %1: %2"_s.arg(link, QString::fromUtf8(e.what()));
        }
    }
    return warnings;
}

QStringList toDelete(const QString& legacyDir, const Dirs& dirs) {
    if (legacyDir.isEmpty())
        return {};

    auto result = symlinks(legacyDir, dirs);
    const auto host = dirs.home + u"/.mozilla/native-messaging-hosts/caelestiafox.json"_s;
    if (QFileInfo::exists(host))
        result << host;
    result << legacyDir;
    return result;
}

std::optional<Install> detectState(const QString& statePath, const QString& cliJsonPath, const QString& configPath) {
    if (QFile::exists(configPath))
        return std::nullopt;

    QFile file(statePath);
    if (!file.open(QIODevice::ReadOnly))
        return std::nullopt;

    const auto data = file.readAll();
    const auto doc = QJsonDocument::fromJson(data);
    if (!doc.isObject() || doc.object().contains(u"version"))
        return std::nullopt;

    return Install{ .state = data, .source = readSource(cliJsonPath) };
}

Config migrateConfig(const Install& install, const Manifest& manifest) {
    const auto root = QJsonDocument::fromJson(install.state).object();

    auto config = Generator(manifest).defaults();
    const auto defaultHelpers = config.groups[k_aurHelperGroup.toString()];
    for (auto& picks : config.groups)
        picks.clear();
    config.source = install.source;
    const auto helper = root.value(u"aur_helper").toString();
    config.groups[k_aurHelperGroup.toString()] = helper.isEmpty() ? defaultHelpers : QSet<QString>{ helper };

    const auto enabled = root.value(u"enabled_components").toArray();
    for (const auto& name : enabled) {
        const auto* group = manifest.groupOf(name.toString());
        if (group != nullptr && group->name != k_aurHelperGroup)
            config.groups[group->name] << name.toString();
    }
    return config;
}

State migrateState(const Install& install) {
    const auto root = QJsonDocument::fromJson(install.state).object();

    State state;
    state.appliedRev = root.value(u"applied_rev").toString();

    const auto pkgs = root.value(u"packages");
    if (pkgs.isArray()) {
        const auto names = pkgs.toArray();
        for (const auto& name : names) {
            if (name.isString())
                state.packages.insert(name.toString(), { named(name.toString()) });
        }
    } else {
        const auto object = pkgs.toObject();
        for (auto it = object.begin(); it != object.end(); ++it) {
            if (it.value().isString())
                state.packages.insert(it.key(), { named(it.value().toString()) });
        }
    }

    const auto local = root.value(u"local_packages").toObject();
    for (auto it = local.begin(); it != local.end(); ++it) {
        QList<Package> list;
        const auto names = it.value().toArray();
        for (const auto& name : names) {
            if (name.isString())
                list << named(name.toString());
        }
        state.packages.insert(packages::k_localPrefix + it.key(), list);
    }

    const auto files = root.value(u"deployed_files").toObject();
    for (auto it = files.begin(); it != files.end(); ++it) {
        if (it.value().isString())
            state.deployedFiles.insert(it.key(), it.value().toString());
    }

    return state;
}

} // namespace caelestia::dots::legacy
