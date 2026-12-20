cmake_minimum_required(VERSION 3.22)
project(UniTodo VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()
if(MSVC)
    add_compile_options(/utf-8)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

option(UNITODO_CLI "Build the CLI" ON)
option(UNITODO_TUI "Include the terminal UI in the CLI" ON)
option(UNITODO_DESKTOP "Build the Qt Widgets desktop client" ON)
option(UNITODO_SERVER "Build the sync server" ON)
option(UNITODO_SERVER_TLS "Enable OpenSSL in the sync server" ON)
option(UNITODO_BUNDLED_SQLITE "Build SQLite from its upstream amalgamation" OFF)

include(FetchContent)
include(CTest)
include(GNUInstallDirs)
find_package(Threads REQUIRED)

FetchContent_Declare(nlohmann_json
    URL https://codeload.github.com/nlohmann/json/tar.gz/refs/tags/v3.12.0
    URL_HASH SHA256=4b92eb0c06d10683f7447ce9406cb97cd4b453be18d7279320f7b2f025c10187)
set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(nlohmann_json)

if(UNITODO_BUNDLED_SQLITE)
    FetchContent_Declare(sqlite_amalgamation
        URL https://www.sqlite.org/2025/sqlite-amalgamation-3500400.zip
        URL_HASH SHA256=1d3049dd0f830a025a53105fc79fd2ab9431aea99e137809d064d8ee8356b032
        SOURCE_SUBDIR include-only)
    FetchContent_MakeAvailable(sqlite_amalgamation)
    add_library(unitodo_sqlite STATIC "${sqlite_amalgamation_SOURCE_DIR}/sqlite3.c")
    target_include_directories(unitodo_sqlite PUBLIC "${sqlite_amalgamation_SOURCE_DIR}")
    target_compile_definitions(unitodo_sqlite PRIVATE SQLITE_THREADSAFE=1 SQLITE_OMIT_LOAD_EXTENSION)
    target_link_libraries(unitodo_sqlite PRIVATE Threads::Threads)
    add_library(SQLite::SQLite3 ALIAS unitodo_sqlite)
else()
    find_package(SQLite3 3.24 REQUIRED)
endif()

add_library(unitodo_core STATIC core/model.cpp core/sqlite.cpp core/store.cpp core/protocol.cpp)
target_include_directories(unitodo_core PUBLIC core)
target_link_libraries(unitodo_core PUBLIC SQLite::SQLite3 nlohmann_json::nlohmann_json Threads::Threads)

if(UNITODO_CLI OR UNITODO_SERVER)
    FetchContent_Declare(cli11
        URL https://codeload.github.com/CLIUtils/CLI11/tar.gz/refs/tags/v2.5.0
        URL_HASH SHA256=17e02b4cddc2fa348e5dbdbb582c59a3486fa2b2433e70a0c3bacb871334fd55)
    FetchContent_MakeAvailable(cli11)
endif()

if(UNITODO_CLI OR UNITODO_DESKTOP)
    find_package(CURL 7.77 REQUIRED)
    add_library(unitodo_client STATIC core/network.cpp core/vim.cpp)
    target_link_libraries(unitodo_client PUBLIC unitodo_core CURL::libcurl)
endif()

if(UNITODO_CLI)
    add_executable(todo cli/main.cpp cli/clipboard.cpp)
    target_link_libraries(todo PRIVATE unitodo_client CLI11::CLI11)
    if(WIN32)
        target_link_libraries(todo PRIVATE user32 shell32)
    endif()
    if(UNITODO_TUI)
        set(FTXUI_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
        set(FTXUI_BUILD_TESTS OFF CACHE BOOL "" FORCE)
        set(FTXUI_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
        FetchContent_Declare(ftxui
            URL https://codeload.github.com/ArthurSonzogni/FTXUI/tar.gz/refs/tags/v6.1.9
            URL_HASH SHA256=45819c1e54914783d4a1ca5633885035d74146778a1f74e1213cdb7b76340e71)
        FetchContent_MakeAvailable(ftxui)
        target_sources(todo PRIVATE cli/tui.cpp)
        target_compile_definitions(todo PRIVATE UNITODO_TUI)
        target_link_libraries(todo PRIVATE ftxui::component)
    endif()
    install(TARGETS todo RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
endif()

if(UNITODO_SERVER)
    FetchContent_Declare(httplib
        URL https://codeload.github.com/yhirose/cpp-httplib/tar.gz/refs/tags/v0.26.0
        URL_HASH SHA256=a66f908f50ccb119769adce44fe1eac75f81b6ffab7c4ac0211bb663ffeb2688
        SOURCE_SUBDIR include-only)
    FetchContent_MakeAvailable(httplib)
    add_executable(todod server/main.cpp server/options.cpp)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        target_compile_options(todod PRIVATE "$<$<CONFIG:Release>:-O1>")
    endif()
    target_include_directories(todod SYSTEM PRIVATE "${httplib_SOURCE_DIR}")
    target_link_libraries(todod PRIVATE unitodo_core CLI11::CLI11)
    if(WIN32)
        target_link_libraries(todod PRIVATE ws2_32)
    endif()
    if(UNITODO_SERVER_TLS)
        find_package(OpenSSL 3.0 REQUIRED)
        target_compile_definitions(todod PRIVATE CPPHTTPLIB_OPENSSL_SUPPORT)
        target_link_libraries(todod PRIVATE OpenSSL::SSL OpenSSL::Crypto)
    endif()
    install(TARGETS todod RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
endif()

if(UNITODO_DESKTOP)
    find_package(Qt6 6.4 REQUIRED COMPONENTS Widgets Network)
    qt_add_executable(unitodo WIN32 desktop/main.cpp desktop/window.cpp desktop/preferences.cpp)
    target_link_libraries(unitodo PRIVATE unitodo_client Qt6::Widgets Qt6::Network)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        find_package(Qt6 6.4 REQUIRED COMPONENTS DBus)
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(UNITODO_XCB REQUIRED IMPORTED_TARGET xcb)
        target_link_libraries(unitodo PRIVATE Qt6::DBus PkgConfig::UNITODO_XCB)
        target_compile_definitions(unitodo PRIVATE UNITODO_XCB)
        qt_add_resources(unitodo unitodo_linux_shortcuts PREFIX "/unitodo" BASE scripts
            FILES scripts/linux-shortcuts.py)
    endif()
    install(TARGETS unitodo RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
    if(WIN32)
        target_sources(unitodo PRIVATE desktop/unitodo.rc)
        target_link_libraries(unitodo PRIVATE user32 shell32 ole32 uuid)
        if(Qt6_VERSION VERSION_GREATER_EQUAL 6.7)
            set(windows_deploy_options DEPLOY_TOOL_OPTIONS
                --no-opengl-sw --no-system-d3d-compiler --no-translations)
        endif()
        if(Qt6_VERSION VERSION_GREATER_EQUAL 6.8)
            # The desktop uses raster painting and libcurl handles HTTPS.
            list(APPEND windows_deploy_options --no-system-dxc-compiler
                --skip-plugin-types tls,networkinformation,styles)
        endif()
        qt_generate_deploy_app_script(TARGET unitodo OUTPUT_SCRIPT deploy_script
            NO_UNSUPPORTED_PLATFORM_ERROR ${windows_deploy_options})
        install(SCRIPT "${deploy_script}")
    endif()
endif()

if(BUILD_TESTING)
    add_executable(unitodo_tests tests/core.cpp)
    target_link_libraries(unitodo_tests PRIVATE unitodo_core)
    add_test(NAME core COMMAND unitodo_tests)
    if(TARGET unitodo_client)
        add_executable(unitodo_vim_tests tests/vim.cpp)
        target_link_libraries(unitodo_vim_tests PRIVATE unitodo_client)
        add_test(NAME vim COMMAND unitodo_vim_tests)
    endif()
    if(UNITODO_CLI AND UNITODO_SERVER AND UNIX)
        add_test(NAME sync_http COMMAND "${CMAKE_CURRENT_SOURCE_DIR}/tests/sync-http.sh"
                 $<TARGET_FILE:todo> $<TARGET_FILE:todod>)
    endif()
endif()
