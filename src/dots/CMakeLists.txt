find_package(tomlplusplus REQUIRED)

add_library(caelestia-dots OBJECT
    config.cpp
    deployer.cpp
    generator.cpp
    legacy.cpp
    manifest.cpp
    paths.cpp
    planner.cpp
    source.cpp
    state.cpp
)
target_link_libraries(caelestia-dots
    PUBLIC
        caelestia-headers
        caelestia-config
        caelestia-packages
        caelestia-utils
        Qt::Core
    PRIVATE
        tomlplusplus::tomlplusplus
)
