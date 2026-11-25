#include "caelestia/packages/packages.hpp"

#ifdef CAELESTIA_WITH_ALPM
#include "arch/archbackend.hpp"
#endif

namespace caelestia::packages {

QList<Backend*> backends(Mode mode, QObject* parent) {
    QList<Backend*> list;

#ifdef CAELESTIA_WITH_ALPM
    if (auto* const arch = ArchBackend::create(mode, parent))
        list << arch;
#endif

    return list;
}

} // namespace caelestia::packages
