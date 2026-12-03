install(FILES it.lucamaroglio.sqlnav.desktop DESTINATION ${KDE_INSTALL_APPDIR})
# Icona dell'applicazione.
install(FILES ${CMAKE_SOURCE_DIR}/icons/icon.svg
        DESTINATION ${KDE_INSTALL_ICONDIR}/hicolor/scalable/apps
        RENAME it.lucamaroglio.sqlnav.svg)
