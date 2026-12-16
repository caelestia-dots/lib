#pragma once

#include <qbytearray.h>
#include <qhash.h>
#include <qlist.h>
#include <qstring.h>
#include <qstringlist.h>

#include <stdexcept>

#include "caelestia/packages/packages.hpp"

namespace caelestia::dots {

struct State {
    int version = 1;
    QString appliedRev;
    QHash<QString, QList<packages::Package>> packages;
    QHash<QString, QString> deployedFiles;
    QStringList enabled;

    bool operator==(const State&) const = default;
};

class StateError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

[[nodiscard]] QString statePath();
[[nodiscard]] QString cloneDir();
[[nodiscard]] State parseState(const QByteArray& json);
[[nodiscard]] QByteArray serializeState(const State& state);
[[nodiscard]] State loadState(const QString& path = statePath());
void saveState(const State& state, const QString& path = statePath());

} // namespace caelestia::dots
