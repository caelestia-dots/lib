#include "aurhelper.hpp"

#include <qdir.h>
#include <qfile.h>
#include <qfileinfo.h>
#include <qjsonarray.h>
#include <qjsondocument.h>
#include <qjsonobject.h>
#include <qloggingcategory.h>
#include <qregularexpression.h>
#include <qsavefile.h>
#include <qstandardpaths.h>

#include "caelestia/utils/cache.hpp"

namespace caelestia::packages {

using Qt::StringLiterals::operator""_s;

namespace {

Q_LOGGING_CATEGORY(lcAurHelper, "caelestia.packages.aur", QtInfoMsg)

constexpr int k_queryTimeoutMs = 120000;

QString cachePath() {
    return utils::Cache::cacheDir() + u"/packages/aur.json"_s;
}

QString programName(AurHelper helper) {
    switch (helper) {
    case AurHelper::Paru:
        return u"paru"_s;
    case AurHelper::Yay:
        return u"yay"_s;
    }
    Q_UNREACHABLE_RETURN({});
}

QString privilegeProgram(Mode mode) {
    return mode == Mode::Unattended ? u"pkexec"_s : u"sudo"_s;
}

QStringList noColour(QStringList flags = {}) {
    return flags << u"--color"_s << u"never"_s;
}

QStringList commonFlags(Mode mode) {
    QStringList flags;
    if (mode == Mode::Unattended)
        flags = noColour();
    if (mode != Mode::Terminal)
        flags << u"--noconfirm"_s;
    return flags;
}

QStringList helperFlags(AurHelper helper, Mode mode) {
    auto flags = commonFlags(mode) << u"--sudo"_s << privilegeProgram(mode);
    if (mode == Mode::Terminal)
        return flags;

    switch (helper) {
    case AurHelper::Paru:
        flags << u"--skipreview"_s;
        break;
    case AurHelper::Yay:
        flags << u"--answerdiff"_s << u"None"_s << u"--answerclean"_s << u"None"_s << u"--answeredit"_s << u"None"_s
              << u"--answerupgrade"_s << u"None"_s;
        break;
    }
    return flags;
}

} // namespace

AurUpdateQuery::AurUpdateQuery(AurHelper helper, Mode mode) {
    m_process.setProcessEnvironment(transactionEnvironment(mode));
    m_process.setStandardInputFile(QProcess::nullDevice());
    m_process.start(programName(helper), noColour({ u"-Qua"_s }));
}

AurQueryResult AurUpdateQuery::finish() {
    QString failure;
    if (!m_process.waitForFinished(k_queryTimeoutMs) || m_process.exitStatus() != QProcess::NormalExit) {
        failure = m_process.errorString();
    } else {
        // Helpers exit with 1 when there are no updates
        const auto stderr = QString::fromUtf8(m_process.readAllStandardError()).trimmed();
        if (m_process.exitCode() > 1 || (m_process.exitCode() == 1 && !stderr.isEmpty()))
            failure = stderr.isEmpty() ? m_process.errorString() : stderr;
    }

    if (failure.isEmpty())
        return { .updates = parseAurUpdates(QString::fromUtf8(m_process.readAllStandardOutput())), .error = {} };

    const auto error = u"AUR update check failed: "_s + failure;
    qCWarning(lcAurHelper).noquote() << error;
    return { .updates = {}, .error = error };
}

std::optional<AurHelper> findAurHelper() {
    for (const auto helper : { AurHelper::Paru, AurHelper::Yay }) {
        if (!QStandardPaths::findExecutable(programName(helper)).isEmpty())
            return helper;
    }
    return std::nullopt;
}

bool isPackageName(const QString& name) {
    static const QRegularExpression k_name(
        uR"(^(?:[A-Za-z0-9@_+][A-Za-z0-9@._+-]*/)?[A-Za-z0-9@_+][A-Za-z0-9@._+-]*$)"_s);
    return k_name.match(name).hasMatch();
}

bool isLocalPackage(const QString& name) {
    return name.startsWith(k_localPrefix) && QDir::isAbsolutePath(name.mid(k_localPrefix.size()));
}

QProcessEnvironment transactionEnvironment(Mode mode) {
    auto env = QProcessEnvironment::systemEnvironment();
    env.remove(u"LC_ALL"_s);
    env.insert(u"LC_MESSAGES"_s, u"C"_s);
    env.insert(u"PACMAN_AUTH"_s, privilegeProgram(mode));
    return env;
}

Command command(Mode mode, std::optional<AurHelper> helper, const QStringList& operation) {
    if (helper)
        return { .program = programName(*helper), .arguments = helperFlags(*helper, mode) + operation };

    return {
        .program = privilegeProgram(mode),
        .arguments = QStringList{ u"/usr/bin/pacman"_s } + commonFlags(mode) + operation,
    };
}

QList<Update> parseAurUpdates(const QString& output) {
    static const QRegularExpression k_line(uR"(^(\S+)\s+(\S+)\s+->\s+(\S+)$)"_s);

    QList<Update> updates;
    const auto lines = output.split(u'\n', Qt::SkipEmptyParts);
    for (const auto& line : lines) {
        const auto match = k_line.match(line.trimmed());
        if (!match.hasMatch())
            continue;

        updates << Update{
            .package = { .name = match.captured(1), .version = match.captured(2), .source = u"aur"_s },
            .newVersion = match.captured(3),
        };
    }
    return updates;
}

QList<Update> cachedAurUpdates() {
    QFile file(cachePath());
    if (!file.open(QIODevice::ReadOnly))
        return {};

    QList<Update> updates;
    const auto entries = QJsonDocument::fromJson(file.readAll()).array();
    for (const auto& entry : entries) {
        const auto object = entry.toObject();
        updates << Update{
            .package = {
                .name = object.value(u"name"_s).toString(),
                .version = object.value(u"version"_s).toString(),
                .source = u"aur"_s,
            },
            .newVersion = object.value(u"newVersion"_s).toString(),
        };
    }
    return updates;
}

void cacheAurUpdates(const QList<Update>& updates) {
    QJsonArray entries;
    for (const auto& update : updates) {
        entries << QJsonObject{
            { u"name"_s, update.package.name },
            { u"version"_s, update.package.version },
            { u"newVersion"_s, update.newVersion },
        };
    }

    const auto path = cachePath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        qCWarning(lcAurHelper) << "Unable to open" << path << file.errorString();
        return;
    }
    file.write(QJsonDocument(entries).toJson(QJsonDocument::Compact));
    if (!file.commit())
        qCWarning(lcAurHelper) << "Unable to write" << path << file.errorString();
}

} // namespace caelestia::packages
