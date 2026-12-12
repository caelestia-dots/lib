#pragma once

#include <qbytearray.h>
#include <qhash.h>
#include <qstring.h>
#include <qstringlist.h>

#include <stdexcept>

#include "caelestia/dots/config.hpp"
#include "caelestia/dots/state.hpp"

namespace caelestia::dots {

class SourceError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class Source {
public:
    Q_DISABLE_COPY_MOVE(Source)

    explicit Source(SourceSpec spec, QString dir = cloneDir());

    [[nodiscard]] const QString& dir() const;
    [[nodiscard]] bool exists() const;
    void ensure();
    [[nodiscard]] QString tip() const;
    [[nodiscard]] QString head() const;
    [[nodiscard]] bool hasRev(const QString& rev) const;
    void checkout(const QString& rev);
    [[nodiscard]] QStringList changedFiles(const QString& a, const QString& b) const;
    [[nodiscard]] QStringList filesAt(const QString& rev, const QString& path) const;
    [[nodiscard]] QByteArray blobAt(const QString& rev, const QString& path);
    [[nodiscard]] QString textAt(const QString& rev, const QString& path) const;
    [[nodiscard]] QStringList subjectsBetween(const QString& a, const QString& b) const;
    [[nodiscard]] QString workingPath(const QString& rel) const;

private:
    [[nodiscard]] QByteArray git(const QStringList& args) const;
    [[nodiscard]] static QByteArray run(const QStringList& args);
    [[nodiscard]] static QStringList lines(const QByteArray& out);

    SourceSpec m_spec;
    QString m_dir;
    QHash<QString, QByteArray> m_blobs;
};

} // namespace caelestia::dots
