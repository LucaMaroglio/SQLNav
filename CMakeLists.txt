cmake_minimum_required(VERSION 3.25)

project(SQLNav VERSION 0.2.3 LANGUAGES C CXX)

set(QT_MIN_VERSION "6.6.0")
set(KF_MIN_VERSION "6.10.0")

find_package(ECM ${KF_MIN_VERSION} REQUIRED NO_MODULE)
set(CMAKE_MODULE_PATH ${ECM_MODULE_PATH} ${CMAKE_SOURCE_DIR}/cmake)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# I sanitizer si attivano con -DECM_ENABLE_SANITIZERS="address;undefined"
# (già impostato nel preset "debug" di CMakePresets.json).
include(KDEInstallDirs)
include(KDECMakeSettings)
include(KDECompilerSettings NO_POLICY_SCOPE)
include(ECMSetupVersion)
include(ECMEnableSanitizers)
include(ECMAddTests)
include(FeatureSummary)

ecm_setup_version(${PROJECT_VERSION}
    VARIABLE_PREFIX SQLNAV
    VERSION_HEADER "${CMAKE_CURRENT_BINARY_DIR}/sqlnav-version.h"
)

# --- Qt e KDE Frameworks ---------------------------------------------------
find_package(Qt6 ${QT_MIN_VERSION} REQUIRED COMPONENTS Core Gui Widgets Network Svg Concurrent Test)
find_package(KF6 ${KF_MIN_VERSION} REQUIRED COMPONENTS
    Archive
    CoreAddons
    Config
    ColorScheme
    I18n
    IconThemes
    XmlGui
    WidgetsAddons
    TextEditor
    SyntaxHighlighting
)

# --- Librerie C dei motori e accessorie ------------------------------------
find_package(PkgConfig REQUIRED)
pkg_check_modules(MariaDB REQUIRED IMPORTED_TARGET libmariadb)
pkg_check_modules(LibSSH REQUIRED IMPORTED_TARGET libssh)
find_package(PostgreSQL REQUIRED)
find_package(SQLite3 REQUIRED)
find_package(ZLIB REQUIRED)
find_package(OpenSSL REQUIRED COMPONENTS Crypto)
find_package(Qt6Keychain REQUIRED)

set_package_properties(MariaDB PROPERTIES DESCRIPTION "MariaDB Connector/C (MySQL e MariaDB)" TYPE REQUIRED)
set_package_properties(PostgreSQL PROPERTIES DESCRIPTION "libpq" TYPE REQUIRED)
set_package_properties(SQLite3 PROPERTIES DESCRIPTION "SQLite 3" TYPE REQUIRED)
set_package_properties(LibSSH PROPERTIES DESCRIPTION "libssh (tunnel SSH)" TYPE REQUIRED)
set_package_properties(OpenSSL PROPERTIES DESCRIPTION "OpenSSL (password nei file di connessioni)" TYPE REQUIRED)
set_package_properties(Qt6Keychain PROPERTIES DESCRIPTION "QtKeychain (password nel portachiavi)" TYPE REQUIRED)

# Controllo degli aggiornamenti. Si cambia solo per provarlo con un server locale.
set(SQLNAV_UPDATE_URL "https://api.github.com/repos/LucaMaroglio/SQLNav/releases/latest" CACHE STRING "Ultimo rilascio di SQLNav (API di GitHub)")

add_definitions(
    -DQT_NO_CAST_FROM_ASCII
    -DQT_NO_CAST_TO_ASCII
    -DQT_NO_URL_CAST_FROM_STRING
    -DQT_NO_KEYWORDS
)

add_subdirectory(third_party/libvterm)
add_subdirectory(src)
add_subdirectory(data)

# Traduzioni: po/<lingua>/sqlnav.po -> <build>/locale e share/locale.
# Aggiornamento dei cataloghi: scripts/update-translations.sh
ki18n_install(po)

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()

feature_summary(WHAT ALL INCLUDE_QUIET_PACKAGES FATAL_ON_MISSING_REQUIRED_PACKAGES)
