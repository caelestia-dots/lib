add_library(caelestia-config OBJECT
    config.cpp
    apps.cpp
    paths.cpp
    scheme.cpp
    theme.cpp
)
target_link_libraries(caelestia-config
    PUBLIC
        caelestia-headers
        caelestia-utils
        Qt::Core
)
