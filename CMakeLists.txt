cmake_minimum_required(VERSION 3.24)
project(qrencode_cpp LANGUAGES C CXX)

include(FetchContent)
set(WITH_TOOLS OFF CACHE BOOL "" FORCE)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5) # libqrencode asks for CMake 3.1, which CMake 4 rejects
FetchContent_Declare(libqrencode
    GIT_REPOSITORY https://github.com/fukuchi/libqrencode.git
    GIT_TAG        v4.1.1 # .github/upstream-check.sh reads and bumps this line
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(libqrencode)

# C++17 stand-ins for std::expected and std::span (header-only; the header picks std:: when it can).
# SOURCE_SUBDIR points nowhere on purpose: we only need their headers, not their CMake projects.
FetchContent_Declare(tl_expected
    GIT_REPOSITORY https://github.com/TartanLlama/expected.git
    GIT_TAG        v1.3.1
    GIT_SHALLOW    TRUE
    SOURCE_SUBDIR  none)
FetchContent_Declare(span_lite
    GIT_REPOSITORY https://github.com/martinmoene/span-lite.git
    GIT_TAG        v0.11.0
    GIT_SHALLOW    TRUE
    SOURCE_SUBDIR  none)
FetchContent_MakeAvailable(tl_expected span_lite)

include(GNUInstallDirs)
add_library(qrencode_cpp INTERFACE)
add_library(qrencode_cpp::qrencode_cpp ALIAS qrencode_cpp) # same name as after find_package
target_include_directories(qrencode_cpp INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<BUILD_INTERFACE:${libqrencode_SOURCE_DIR}> # upstream target sets no include dirs
    $<BUILD_INTERFACE:${tl_expected_SOURCE_DIR}/include>
    $<BUILD_INTERFACE:${span_lite_SOURCE_DIR}/include>
    # Our subdirectory first: a tl/expected.hpp or nonstd/span.hpp from another package in the same
    # prefix must not win over the copies installed with this one.
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/qrencode_cpp>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_link_libraries(qrencode_cpp INTERFACE qrencode)
target_compile_features(qrencode_cpp INTERFACE cxx_std_17)

# cmake --install, then find_package(qrencode_cpp CONFIG) + qrencode_cpp::qrencode_cpp.
# libqrencode's own rules install qrencode.h; the library goes into our export set too.
install(FILES include/qrencode.hpp DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
# In a subdirectory, so they never overwrite another package's copy of the same headers.
install(FILES ${tl_expected_SOURCE_DIR}/include/tl/expected.hpp DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/qrencode_cpp/tl)
install(FILES ${span_lite_SOURCE_DIR}/include/nonstd/span.hpp DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/qrencode_cpp/nonstd)
install(TARGETS qrencode_cpp qrencode EXPORT qrencode_cpp-targets)
install(EXPORT qrencode_cpp-targets NAMESPACE qrencode_cpp:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/qrencode_cpp)
install(FILES cmake/qrencode_cpp-config.cmake DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/qrencode_cpp)

enable_testing()
add_executable(qrencode_test test/qrencode_test.cpp)
target_link_libraries(qrencode_test PRIVATE qrencode_cpp)
add_test(NAME qrencode_test COMMAND qrencode_test)
