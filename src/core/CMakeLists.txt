# Nucleo: nessuna dipendenza da Qt Widgets.
add_library(sqlnav_core STATIC
    buildinfo.cpp
    connection/connectionprofile.cpp
    connection/connectionstore.cpp
    connection/secretstore.cpp
    connection/session.cpp
    connection/sshtunnel.cpp
    driver/connection.cpp
    driver/engine.cpp
    driver/mysql/mysqlconnection.cpp
    driver/postgres/postgresconnection.cpp
    driver/sqlite/sqliteconnection.cpp
)

target_include_directories(sqlnav_core PUBLIC
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_BINARY_DIR}
)

target_link_libraries(sqlnav_core
    PUBLIC
        Qt6::Core
    PRIVATE
        KF6::I18n
        PkgConfig::MariaDB
        PostgreSQL::PostgreSQL
        SQLite::SQLite3
        PkgConfig::LibSSH
        ZLIB::ZLIB
        Qt6Keychain::Qt6Keychain
)
