add_subdirectory(core)
add_subdirectory(ui)
add_subdirectory(app)
# Strumenti di sviluppo (galleria delle icone, schermate): solo con i test.
if(BUILD_TESTING)
    add_subdirectory(tools)
endif()
