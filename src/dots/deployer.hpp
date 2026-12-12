#pragma once

#include <qhash.h>
#include <qstring.h>
#include <qstringlist.h>

#include <stdexcept>

namespace caelestia::dots {

class DeployError : public std::runtime_error {
    using std::runtime_error::runtime_error;
};

class Deployer {
public:
    explicit Deployer(QString root, QStringList protectedDirs = defaultProtected());

    [[nodiscard]] static QStringList defaultProtected();

    void place(const QString& src, const QString& dest);
    void placeFile(const QString& src, const QString& dest, bool record = true);
    [[nodiscard]] QString writeNew(const QString& src, const QString& dest);
    static void remove(const QString& path);
    void pruneEmptyDirs(const QString& start, const QString& stop) const;

    [[nodiscard]] const QHash<QString, QString>& deployedFiles() const;

private:
    void placeTree(const QString& src, const QString& dest);

    QString m_root;
    QStringList m_protectedDirs;
    QHash<QString, QString> m_deployedFiles;
};

} // namespace caelestia::dots
