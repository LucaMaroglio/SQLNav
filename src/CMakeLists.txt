# Differenze fra i sistemi: src/platform/linux, mac o windows. Per Windows c'è
# solo l'installatore degli aggiornamenti.
if(APPLE)
    set(SQLNAV_PLATFORM mac)
elseif(WIN32)
    set(SQLNAV_PLATFORM windows)
else()
    set(SQLNAV_PLATFORM linux)
endif()

add_subdirectory(core)
add_subdirectory(ui)
add_subdirectory(app)
# Strumenti di sviluppo (galleria delle icone, schermate): solo con i test.
if(BUILD_TESTING)
    add_subdirectory(tools)
endif()
