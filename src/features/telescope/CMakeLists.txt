add_library(astro_telescope
    catalog/src/SkyCatalog.cpp
    lx200/src/OnStep.cpp
    centering/src/Centering.cpp
    centering/src/MountAstrometry.cpp)
target_include_directories(astro_telescope PUBLIC catalog/include lx200/include centering/include)
target_link_libraries(astro_telescope PRIVATE astro_erfa)
if(WIN32)
    target_sources(astro_telescope PRIVATE serial/src/WinSerial.cpp)
    target_include_directories(astro_telescope PUBLIC serial/include)
    target_link_libraries(astro_telescope PRIVATE setupapi advapi32)
endif()
if(BUILD_TESTING)
    add_executable(astro_telescope_tests tests/TelescopeTests.cpp)
    target_link_libraries(astro_telescope_tests PRIVATE astro_telescope GTest::gtest_main)
    target_compile_definitions(astro_telescope_tests PRIVATE ASTRO_CATALOG_FILE="${PROJECT_SOURCE_DIR}/assets/telescope/telescope-catalog.tsv")
    gtest_discover_tests(astro_telescope_tests)
endif()
