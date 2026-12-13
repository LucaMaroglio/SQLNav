# Differenze fra i sistemi: src/platform/linux o src/platform/mac.
if(APPLE)
    set(SQLNAV_PLATFORM mac)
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
