cmake_minimum_required(VERSION 3.21)

project(SerialLab VERSION 0.1.0 LANGUAGES C)

option(SERIALLAB_BUILD_GUI "Build the GTK 4 desktop application" ON)
option(SERIALLAB_BUILD_TESTS "Build unit tests" ON)

add_library(seriallab_core STATIC
    src/core/ring_buffer.c
)
target_include_directories(seriallab_core PUBLIC src)
target_compile_features(seriallab_core PUBLIC c_std_11)

if(MSVC)
    target_compile_options(seriallab_core PRIVATE /W4)
else()
    target_compile_options(seriallab_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(SERIALLAB_BUILD_GUI)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(GTK4 QUIET IMPORTED_TARGET gtk4)
        pkg_check_modules(LIBSERIALPORT QUIET IMPORTED_TARGET libserialport)
    endif()

    if(GTK4_FOUND AND LIBSERIALPORT_FOUND)
        add_library(seriallab_serial STATIC
            src/serial/serial_session.c
            src/serial/virtual_port_pair.c
        )
        target_compile_features(seriallab_serial PRIVATE c_std_11)
        target_link_libraries(seriallab_serial PUBLIC
            seriallab_core
            PkgConfig::GTK4
            PkgConfig::LIBSERIALPORT
        )

        add_executable(seriallab src/main.c)
        if(WIN32)
            enable_language(RC)
            target_sources(seriallab PRIVATE packaging/windows/seriallab.rc)
        endif()
        target_compile_features(seriallab PRIVATE c_std_11)
        target_link_libraries(seriallab PRIVATE seriallab_serial)
        if(WIN32 AND MINGW)
            target_link_options(seriallab PRIVATE -mwindows)
        endif()
        if(MSVC)
            target_compile_options(seriallab_serial PRIVATE /W4)
            target_compile_options(seriallab PRIVATE /W4)
        else()
            target_compile_options(seriallab_serial PRIVATE -Wall -Wextra -Wpedantic)
            target_compile_options(seriallab PRIVATE -Wall -Wextra -Wpedantic)
        endif()

        if(SERIALLAB_BUILD_TESTS)
            add_executable(port_discovery_test tests/port_discovery_test.c)
            target_link_libraries(port_discovery_test PRIVATE seriallab_serial)
            add_test(NAME port_discovery_test COMMAND port_discovery_test)
            add_executable(dropdown_model_test tests/dropdown_model_test.c)
            target_link_libraries(dropdown_model_test PRIVATE PkgConfig::GTK4)
            add_test(NAME dropdown_model_test COMMAND dropdown_model_test)
            if(NOT WIN32)
                add_executable(virtual_port_pair_test tests/virtual_port_pair_test.c)
                target_link_libraries(virtual_port_pair_test PRIVATE seriallab_serial)
                add_test(NAME virtual_port_pair_test COMMAND virtual_port_pair_test)
            endif()
        endif()

        install(TARGETS seriallab RUNTIME DESTINATION bin BUNDLE DESTINATION .)
    else()
        message(WARNING
            "GTK 4 and/or libserialport were not found; the GUI target is skipped. "
            "Install both packages or configure with -DSERIALLAB_BUILD_GUI=OFF."
        )
    endif()
endif()

if(SERIALLAB_BUILD_TESTS)
    enable_testing()
    add_executable(ring_buffer_test tests/ring_buffer_test.c)
    target_link_libraries(ring_buffer_test PRIVATE seriallab_core)
    add_test(NAME ring_buffer_test COMMAND ring_buffer_test)
endif()
