cmake_minimum_required(VERSION 3.16)

# Universal (Apple Silicon + Intel) build on macOS unless the caller overrides it.
if(APPLE AND NOT CMAKE_OSX_ARCHITECTURES)
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "" FORCE)
endif()
if(APPLE AND NOT CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "" FORCE)
endif()

project(RoughenEdgesOFX VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_VISIBILITY_PRESET hidden)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)
endif()

set(BUNDLE_NAME RoughenEdges)

add_library(${BUNDLE_NAME} MODULE
    src/RoughenEdgesPlugin.cpp
    src/RoughenCore.cpp
)
target_include_directories(${BUNDLE_NAME} PRIVATE src third_party/openfx/include)

# OFX plug-ins are shared libraries with an .ofx extension and no "lib" prefix.
set_target_properties(${BUNDLE_NAME} PROPERTIES PREFIX "" SUFFIX ".ofx")

if(MSVC)
    target_compile_options(${BUNDLE_NAME} PRIVATE /W3 /O2 /fp:fast)
    # Static runtime: Resolve users do not need the VC++ redistributable for this plug-in.
    set_property(TARGET ${BUNDLE_NAME} PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
else()
    target_compile_options(${BUNDLE_NAME} PRIVATE -Wall -Wextra -O3)
endif()

if(APPLE)
    set(OFX_ARCH_DIR "MacOS")
    set_target_properties(${BUNDLE_NAME} PROPERTIES BUNDLE FALSE)
elseif(WIN32)
    set(OFX_ARCH_DIR "Win64")
else()
    set(OFX_ARCH_DIR "Linux-x86-64")
    target_link_options(${BUNDLE_NAME} PRIVATE -static-libstdc++ -static-libgcc)
endif()

# Lay the binary out as <name>.ofx.bundle/Contents/<arch>/<name>.ofx in the build tree,
# which is exactly what gets copied into the OFX plug-in folder.
set(BUNDLE_DIR "${CMAKE_BINARY_DIR}/${BUNDLE_NAME}.ofx.bundle")
set_target_properties(${BUNDLE_NAME} PROPERTIES
    LIBRARY_OUTPUT_DIRECTORY "${BUNDLE_DIR}/Contents/${OFX_ARCH_DIR}"
    LIBRARY_OUTPUT_DIRECTORY_DEBUG "${BUNDLE_DIR}/Contents/${OFX_ARCH_DIR}"
    LIBRARY_OUTPUT_DIRECTORY_RELEASE "${BUNDLE_DIR}/Contents/${OFX_ARCH_DIR}"
    RUNTIME_OUTPUT_DIRECTORY "${BUNDLE_DIR}/Contents/${OFX_ARCH_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${BUNDLE_DIR}/Contents/${OFX_ARCH_DIR}")

if(APPLE)
    configure_file(${CMAKE_SOURCE_DIR}/resources/Info.plist.in "${BUNDLE_DIR}/Contents/Info.plist" @ONLY)
endif()

# Default install locations used by DaVinci Resolve.
if(APPLE)
    set(OFX_INSTALL_DIR "/Library/OFX/Plugins" CACHE PATH "OFX plug-in folder")
elseif(WIN32)
    set(OFX_INSTALL_DIR "C:/Program Files/Common Files/OFX/Plugins" CACHE PATH "OFX plug-in folder")
else()
    set(OFX_INSTALL_DIR "/usr/OFX/Plugins" CACHE PATH "OFX plug-in folder")
endif()
install(DIRECTORY "${BUNDLE_DIR}" DESTINATION "${OFX_INSTALL_DIR}" USE_SOURCE_PERMISSIONS)

# Optional host-free tests (not needed to use the plug-in).
option(ROUGHEN_BUILD_TESTS "Build the test programs" OFF)
if(ROUGHEN_BUILD_TESTS)
    find_package(Threads REQUIRED)
    add_executable(render_test tests/render_test.cpp src/RoughenCore.cpp)
    target_link_libraries(render_test PRIVATE Threads::Threads)
    add_executable(mini_host tests/mini_host.cpp)
    target_include_directories(mini_host PRIVATE third_party/openfx/include)
    target_link_libraries(mini_host PRIVATE ${CMAKE_DL_LIBS} Threads::Threads)
endif()
