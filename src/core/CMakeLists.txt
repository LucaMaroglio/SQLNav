# Nucleo: nessuna dipendenza da Qt Widgets.
add_library(sqlnav_core STATIC
    buildinfo.cpp
    buildinfo.h
)

target_include_directories(sqlnav_core PUBLIC
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_BINARY_DIR}
)

target_link_libraries(sqlnav_core
    PUBLIC
        Qt6::Core
    PRIVATE
        PkgConfig::MariaDB
        PostgreSQL::PostgreSQL
        SQLite::SQLite3
        PkgConfig::LibSSH
        ZLIB::ZLIB
        Qt6Keychain::Qt6Keychain
)
