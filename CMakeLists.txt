cmake_minimum_required(VERSION 3.19)
project(mkRssReader VERSION 1.0.0 LANGUAGES CXX)

# Enforce the C++20 standard
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# --- 1. BUILD TYPE ---
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

include(GNUInstallDirs)

include(CheckIPOSupported)
check_ipo_supported(RESULT result)
if(result)
    set(CMAKE_INTERPROCEDURAL_OPTIMIZATION TRUE)
endif()

# Optimization level: build type (Release: -O3) or, for package builds, makepkg.conf (build type None)
add_compile_options(-Wall -Wextra)

# --- 2. QT & STANDARD SETUP ---
find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Widgets Network Sql WebEngineWidgets LinguistTools)
qt_standard_project_setup()
set(CMAKE_AUTORCC ON)

# Everything without a user interface, shared with the test program
set(CORE_SOURCES
    src/Database.h src/Database.cpp
    src/FeedParser.h src/FeedParser.cpp
    src/FeedUpdater.h src/FeedUpdater.cpp
    src/HtmlSanitizer.h src/HtmlSanitizer.cpp
    src/Opml.h src/Opml.cpp
    src/PageBuilder.h src/PageBuilder.cpp
)

qt_add_executable(mkRssReader
    src/main.cpp

    src/ArticleView.h src/ArticleView.cpp
    src/Config.h src/Config.cpp
    src/FeedTree.h src/FeedTree.cpp
    src/MainWindow.h src/MainWindow.cpp
    ${CORE_SOURCES}

    res/resources.qrc
)

qt_add_translations(mkRssReader
    TS_FILES
        i18n/mkRssReader_de.ts
        i18n/mkRssReader_en.ts
    RESOURCE_PREFIX
        "/i18n"
)

target_compile_definitions(mkRssReader PRIVATE
    MKRSSREADER_VERSION="${PROJECT_VERSION}"
    $<$<NOT:$<CONFIG:Debug>>:NDEBUG>
)

target_link_libraries(mkRssReader PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Network
    Qt6::Sql
    Qt6::WebEngineWidgets
)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_options(mkRssReader PRIVATE -Wl,--as-needed)
endif()

set_target_properties(mkRssReader PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
)

# --- 3. TESTS (cmake -DBUILD_TESTING=ON, then ctest) ---
option(BUILD_TESTING "Build the test program" OFF)
if(BUILD_TESTING)
    enable_testing()
    find_package(Qt6 6.8 REQUIRED COMPONENTS Test)
    qt_add_executable(core_test test/core_test.cpp ${CORE_SOURCES} res/resources.qrc)
    target_include_directories(core_test PRIVATE src)
    target_link_libraries(core_test PRIVATE Qt6::Core Qt6::Gui Qt6::Network Qt6::Sql Qt6::Test)
    add_test(NAME core_test COMMAND core_test)
    set_tests_properties(core_test PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()

install(TARGETS mkRssReader
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
install(FILES res/mkRssReader.desktop
    DESTINATION ${CMAKE_INSTALL_DATADIR}/applications
)
foreach(size 16 24 32 48 64)
    install(FILES res/icons/mkRssReader-${size}.png
        DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/${size}x${size}/apps
        RENAME mkRssReader.png
    )
endforeach()
