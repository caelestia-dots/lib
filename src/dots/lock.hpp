#pragma once

#include <qlockfile.h>
#include <qstring.h>

#include <memory>

namespace caelestia::dots {

inline const QString k_lockHeldMessage = QStringLiteral("Another dots check or apply is running");

[[nodiscard]] std::unique_ptr<QLockFile> acquireCloneLock(const QString& cloneDir);

} // namespace caelestia::dots
