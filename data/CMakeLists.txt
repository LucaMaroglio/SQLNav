install(FILES it.lucamaroglio.sqlnav.desktop DESTINATION ${KDE_INSTALL_APPDIR})
# Icona dell'applicazione.
install(FILES ${CMAKE_SOURCE_DIR}/icons/icon.svg
        DESTINATION ${KDE_INSTALL_ICONDIR}/hicolor/scalable/apps
        RENAME it.lucamaroglio.sqlnav.svg)
# Metadati AppStream (Discover, Flatpak).
install(FILES it.lucamaroglio.sqlnav.metainfo.xml DESTINATION ${KDE_INSTALL_METAINFODIR})
