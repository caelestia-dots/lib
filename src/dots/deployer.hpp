#pragma once

#include <qstring.h>
#include <qstringlist.h>

#include <stdexcept>

namespace caelestia::dots {

class DeployError : public std::runtime_error {
    using std::runtime_error::runtime_error;
};

class Deployer {
public:
    explicit Deployer(QStringList protectedDirs = defaultProtected());

    [[nodiscard]] static QStringList defaultProtected();

    static void placeFile(const QString& src, const QString& dest);
    [[nodiscard]] static QString writeNew(const QString& src, const QString& dest);
    static void remove(const QString& path);
    void pruneEmptyDirs(const QString& start, const QString& stop) const;

private:
    QStringList m_protectedDirs;
};

} // namespace caelestia::dots
