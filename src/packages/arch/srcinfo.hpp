#pragma once

#include <qstring.h>
#include <qstringlist.h>

namespace caelestia::packages {

struct SrcInfo {
    QStringList names;
    QString version; // [epoch:]pkgver-pkgrel, empty when pkgver or pkgrel is missing
    QStringList depends;
};

[[nodiscard]] SrcInfo parseSrcInfo(const QString& text);
// Runs makepkg --printsrcinfo in dir; throws std::runtime_error on failure or timeout
constexpr int k_srcInfoTimeoutMs = 60000;
[[nodiscard]] SrcInfo readSrcInfo(const QString& dir, int timeoutMs = k_srcInfoTimeoutMs);

} // namespace caelestia::packages
