cmake_minimum_required(VERSION 3.21)
project(guikit_plot VERSION 1.0.0 LANGUAGES CXX)

if (PROJECT_IS_TOP_LEVEL)
    set(CMAKE_CXX_STANDARD 20)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
endif()

option(GUIKIT_PLOT_BUILD_TESTS "Build GuiKit Plot unit tests" ${PROJECT_IS_TOP_LEVEL})
option(GUIKIT_PLOT_INSTALL "Enable CMake install targets for guikit_plot" ${PROJECT_IS_TOP_LEVEL})
option(GUIKIT_PLOT_WITH_HIGHWAY "Enable Google Highway multi-target SIMD in guikit_plot" ON)

if (GUIKIT_PLOT_BUILD_TESTS)
    enable_testing()
endif()

if (NOT TARGET guikit::core)
    if (EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/guikit/CMakeLists.txt")
        add_subdirectory(third_party/guikit EXCLUDE_FROM_ALL)
    else()
        find_package(guikit REQUIRED)
    endif()
endif()

set(GUIKIT_PLOT_SOURCES
    src/guikit/plot/colormaps.cpp
    src/guikit/plot/tick_engine.cpp
    src/guikit/plot/decimator.cpp
    src/guikit/plot/hit_tester.cpp
    src/guikit/plot/scene_finalizer.cpp
    src/guikit/plot/plot_stats.cpp
    src/guikit/plot/figure_document.cpp
    src/guikit/plot/axes_layout.cpp
    src/guikit/plot/marker_painter.cpp
    src/guikit/plot/cartesian_2d_renderer.cpp
    src/guikit/plot/statistical_renderer.cpp
    src/guikit/plot/matrix_contour_renderer.cpp
    src/guikit/plot/polar_renderer.cpp
    src/guikit/plot/surface_3d_renderer.cpp
    src/guikit/plot/figure_painter.cpp
    src/guikit/plot/figure_exporter.cpp
    src/guikit/plot/figure_toolbar.cpp
    src/guikit/plot/figure_canvas.cpp
    src/guikit/plot/plot_scope.cpp
    src/guikit/plot/in_memory_figure_host.cpp
    src/guikit/plot/ui_figure_presenter.cpp
    src/guikit/plot/figures_gallery.cpp
    src/guikit/plot/figures_explorer.cpp
)
set(_PLOT_USE_HWY OFF)
if (GUIKIT_PLOT_WITH_HIGHWAY AND TARGET hwy)
    set(_PLOT_USE_HWY ON)
elseif (GUIKIT_PLOT_WITH_HIGHWAY AND NOT KEEL_FREESTANDING AND NOT CMAKE_SYSTEM_NAME STREQUAL "Generic")
    find_package(hwy QUIET CONFIG)
    set(_hwy_imported_usable ON)
    if (MSVC AND TARGET hwy::hwy)
        get_target_property(_hwy_cfgs hwy::hwy IMPORTED_CONFIGURATIONS)
        if ((CMAKE_CONFIGURATION_TYPES OR CMAKE_BUILD_TYPE STREQUAL "Debug") AND NOT "DEBUG" IN_LIST _hwy_cfgs)
            set(_hwy_imported_usable OFF)
        endif()
    endif()
    if (TARGET hwy::hwy AND _hwy_imported_usable AND NOT TARGET hwy)
        add_library(hwy ALIAS hwy::hwy)
    endif()
    if (TARGET hwy)
        set(_PLOT_USE_HWY ON)
    endif()
endif()
if (_PLOT_USE_HWY)
    list(APPEND GUIKIT_PLOT_SOURCES src/guikit/plot/plot_highway.cpp)
endif()

add_library(guikit_plot STATIC ${GUIKIT_PLOT_SOURCES})
add_library(guikit::plot ALIAS guikit_plot)
set_target_properties(guikit_plot PROPERTIES EXPORT_NAME plot)

target_compile_features(guikit_plot PUBLIC cxx_std_20)
target_include_directories(guikit_plot
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_link_libraries(guikit_plot PUBLIC guikit::core)
if (_PLOT_USE_HWY)
    target_link_libraries(guikit_plot PRIVATE hwy)
    target_compile_definitions(guikit_plot PRIVATE GUIKIT_PLOT_WITH_HIGHWAY=1)
    if (MSVC AND NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        set_source_files_properties(src/guikit/plot/plot_highway.cpp PROPERTIES COMPILE_OPTIONS "/wd4127;/bigobj")
    endif()
endif()
if (TARGET keel::imagefile)
    target_link_libraries(guikit_plot PRIVATE $<BUILD_INTERFACE:keel::imagefile>)
    target_compile_definitions(guikit_plot PRIVATE GUIKIT_PLOT_HAS_IMAGEFILE=1)
endif()
if (TARGET guikit::text)
    target_link_libraries(guikit_plot PRIVATE $<BUILD_INTERFACE:guikit::text>)
    target_compile_definitions(guikit_plot PRIVATE GUIKIT_PLOT_HAS_TEXT=1)
endif()

if (COMMAND guikit_enforce_guidelines)
    guikit_enforce_guidelines(guikit_plot
        HEADERS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/include"
        ALLOWED_ANGLE_PREFIXES "hwy/"
        STANDALONE_HEADERS ${GUIKIT_PLOT_BUILD_TESTS}
        TEST_NAME guikit_plot_header_purity_scan
    )
endif()

if (GUIKIT_PLOT_INSTALL)
    include(GNUInstallDirs)
    include(CMakePackageConfigHelpers)

    install(TARGETS guikit_plot
        EXPORT guikitPlotTargets
        ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
        LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
        RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
    )
    install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/include/guikit"
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
    )
    install(EXPORT guikitPlotTargets
        FILE guikitPlotTargets.cmake
        NAMESPACE guikit::
        DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/guikit_plot"
    )
    configure_package_config_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/guikit_plotConfig.cmake.in"
        "${CMAKE_CURRENT_BINARY_DIR}/guikit_plotConfig.cmake"
        INSTALL_DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/guikit_plot"
    )
    write_basic_package_version_file(
        "${CMAKE_CURRENT_BINARY_DIR}/guikit_plotConfigVersion.cmake"
        VERSION ${PROJECT_VERSION}
        COMPATIBILITY SameMajorVersion
    )
    install(FILES
        "${CMAKE_CURRENT_BINARY_DIR}/guikit_plotConfig.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/guikit_plotConfigVersion.cmake"
        DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/guikit_plot"
    )
endif()

if (GUIKIT_PLOT_BUILD_TESTS AND TARGET guikit::guikit)
    add_executable(test_plot
        tests/test_plot.cpp
    )
    target_include_directories(test_plot PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    target_link_libraries(test_plot PRIVATE guikit::plot guikit::guikit)
    if (_PLOT_USE_HWY)
        target_compile_definitions(test_plot PRIVATE GUIKIT_PLOT_WITH_HIGHWAY=1)
    endif()
    if (COMMAND guikit_enforce_guidelines)
        guikit_enforce_guidelines(test_plot)
    endif()
    add_test(NAME plot COMMAND test_plot)
endif()
