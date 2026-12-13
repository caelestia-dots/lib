find_package(tomlplusplus REQUIRED)

add_library(caelestia-dots OBJECT
    ${PROJECT_SOURCE_DIR}/include/caelestia/dots/applier.hpp
    ${PROJECT_SOURCE_DIR}/include/caelestia/dots/check.hpp
    applier.cpp
    aurhelper.cpp
    backup.cpp
    check.cpp
    config.cpp
    deployer.cpp
    generator.cpp
    hooks.cpp
    legacy.cpp
    lock.cpp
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
target_include_directories(caelestia-dots PRIVATE "${PROJECT_SOURCE_DIR}/src/packages")
