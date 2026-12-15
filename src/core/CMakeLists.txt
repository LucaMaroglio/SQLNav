# Nucleo: nessuna dipendenza da Qt Widgets.
add_library(sqlnav_core STATIC
    buildinfo.cpp
    admin/databaseadmin.cpp
    admin/servermonitor.cpp
    admin/useradmin.cpp
    catalog/catalog.cpp
    catalog/mysqlcatalog.cpp
    catalog/postgrescatalog.cpp
    catalog/sqlitecatalog.cpp
    data/tablequery.cpp
    design/objectsource.cpp
    design/tabledesign.cpp
    design/tabledesigngen.cpp
    design/tabledesignload.cpp
    design/structuresync.cpp
    design/erdiagram.cpp
    sql/queryhistory.cpp
    sql/snippets.cpp
    sql/sqlscript.cpp
    sql/querybuilder.cpp
    transfer/sqldump.cpp
    transfer/sqlfile.cpp
    transfer/sqlimport.cpp
    transfer/tablecopy.cpp
    transfer/dataexport.cpp
    transfer/dataimport.cpp
    transfer/datafiles.cpp
    connection/connectionfile.cpp
    connection/connectionprofile.cpp
    connection/connectionstore.cpp
    connection/navicatfile.cpp
    connection/secretstore.cpp
    connection/session.cpp
    connection/sshtunnel.cpp
    update/release.cpp
    update/updater.cpp
    update/updater.h
    update/updateinstaller.h
    driver/connection.cpp
    driver/engine.cpp
    driver/sqldialect.cpp
    driver/mysql/mysqlconnection.cpp
    driver/postgres/postgresconnection.cpp
    driver/sqlite/sqliteconnection.cpp
    ../platform/corepaths.h
    ../platform/${SQLNAV_PLATFORM}/corepaths.cpp
    ../platform/${SQLNAV_PLATFORM}/updateinstaller.cpp
)

target_include_directories(sqlnav_core PUBLIC
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_BINARY_DIR}
)

target_link_libraries(sqlnav_core
    PUBLIC
        Qt6::Core
    PRIVATE
        Qt6::Concurrent
        Qt6::Network
        KF6::I18n
        KF6::Archive
        PkgConfig::MariaDB
        PostgreSQL::PostgreSQL
        SQLite::SQLite3
        PkgConfig::LibSSH
        ZLIB::ZLIB
        OpenSSL::Crypto
        Qt6Keychain::Qt6Keychain
)

# i18n() nelle librerie usa il dominio "sqlnav" anche senza setApplicationDomain (es. nei test).
target_compile_definitions(sqlnav_core PRIVATE TRANSLATION_DOMAIN="sqlnav")
