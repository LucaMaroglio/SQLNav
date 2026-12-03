install(FILES it.lucamaroglio.sqlnav.desktop DESTINATION ${KDE_INSTALL_APPDIR})
# Icona dell'applicazione (temporanea).
install(FILES ${CMAKE_SOURCE_DIR}/icons/sqlnav/sqlnav.svg
        DESTINATION ${KDE_INSTALL_ICONDIR}/hicolor/scalable/apps
        RENAME it.lucamaroglio.sqlnav.svg)
