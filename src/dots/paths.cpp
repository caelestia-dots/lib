#include "caelestia/dots/paths.hpp"

#include <qdir.h>
#include <qfileinfo.h>
#include <qprocess.h>
#include <qregularexpression.h>
#include <qstring.h>
#include <qstringlist.h>

#include <algorithm>
#include <array>
#include <utility>

namespace caelestia::dots {

namespace {

using Qt::StringLiterals::operator""_s;

struct XdgDefault {
    QStringView name;
    QStringView subdir;
};

constexpr auto k_xdgDefaults = std::to_array<XdgDefault>({
    { .name = u"XDG_CONFIG_HOME", .subdir = u".config" },
    { .name = u"XDG_DATA_HOME", .subdir = u".local/share" },
    { .name = u"XDG_STATE_HOME", .subdir = u".local/state" },
    { .name = u"XDG_CACHE_HOME", .subdir = u".cache" },
});

bool hasGlobMagic(const QString& text) {
    return text.contains(u'*') || text.contains(u'?') || text.contains(u'[');
}

bool pathExists(const QString& path) {
    const QFileInfo info(path);
    return info.exists() || info.isSymLink();
}

QString joinPath(const QString& base, const QString& name) {
    if (base.isEmpty())
        return name;
    return base.endsWith(u'/') ? base + name : base + u'/' + name;
}

QStringList globSegment(const QStringList& bases, const QString& segment) {
    QStringList out;
    for (const auto& base : bases) {
        if (!hasGlobMagic(segment)) {
            out << joinPath(base, segment);
            continue;
        }

        auto filters = QDir::AllEntries | QDir::System | QDir::CaseSensitive | QDir::NoDotAndDotDot;
        if (segment.startsWith(u'.'))
            filters |= QDir::Hidden;

        const auto names = QDir(base.isEmpty() ? u"."_s : base).entryList({ segment }, filters);
        for (const auto& name : names)
            out << joinPath(base, name);
    }
    return out;
}

} // namespace

QString expandPath(const QString& text, const QProcessEnvironment& env) {
    const auto home = env.value(u"HOME"_s);
    static const QRegularExpression k_pattern(u"\\$(?:(\\w+)|\\{(\\w+)\\})"_s);

    QString out;
    qsizetype last = 0;
    for (auto it = k_pattern.globalMatch(text); it.hasNext();) {
        const auto match = it.next();
        const auto name = match.captured(1).isEmpty() ? match.captured(2) : match.captured(1);

        QString value;
        if (env.contains(name)) {
            value = env.value(name);
        } else if (const auto* const def = std::ranges::find(k_xdgDefaults, name, &XdgDefault::name);
            def != k_xdgDefaults.end()) {
            value = joinPath(home, def->subdir.toString());
        } else {
            continue;
        }

        out += QStringView(text).mid(last, match.capturedStart() - last);
        out += value;
        last = match.capturedEnd();
    }
    out += QStringView(text).mid(last);

    if (out == u"~" || out.startsWith(u"~/"))
        out.replace(0, 1, home);
    return out;
}

QStringList expandDests(const QString& dest, const QProcessEnvironment& env) {
    const auto expanded = expandPath(dest, env);
    if (!hasGlobMagic(expanded))
        return { expanded };

    const auto segments = expanded.split(u'/', Qt::SkipEmptyParts);
    qsizetype globIdx = 0;
    for (qsizetype i = 0; i < segments.size(); ++i) {
        if (hasGlobMagic(segments[i]))
            globIdx = i;
    }

    QStringList matches{ expanded.startsWith(u'/') ? u"/"_s : QString() };
    for (qsizetype i = 0; i <= globIdx; ++i)
        matches = globSegment(matches, segments[i]);

    matches.removeIf([](const QString& m) {
        return !pathExists(m);
    });
    matches.sort();

    const auto tail = segments.mid(globIdx + 1);
    if (tail.isEmpty())
        return matches;

    QStringList out;
    for (const auto& match : std::as_const(matches)) {
        if (QFileInfo(match).isDir())
            out << joinPath(match, tail.join(u'/'));
    }
    return out;
}

} // namespace caelestia::dots
