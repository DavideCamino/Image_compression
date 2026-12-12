cmake_minimum_required(VERSION 3.24)
project(ImageCompression VERSION 0.1.0 LANGUAGES CXX)

option(IMAGE_COMPRESSION_STANDALONE "Require a single statically linked Windows executable" OFF)
if(CMAKE_CONFIGURATION_TYPES)
    message(FATAL_ERROR "Use a single-config generator, e.g. Ninja or Unix Makefiles.")
endif()
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()
if(CMAKE_CROSSCOMPILING OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8 OR
   NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
    message(FATAL_ERROR "Phase 1 supports native x86-64 builds only.")
endif()
if(IMAGE_COMPRESSION_STANDALONE AND (NOT WIN32 OR NOT CMAKE_BUILD_TYPE STREQUAL "Release"))
    message(FATAL_ERROR "Use a Release build on Windows for standalone packaging.")
endif()

find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets)
find_program(CARGO_EXECUTABLE cargo REQUIRED)
include(GNUInstallDirs)
include(CTest)

set(cargo_env "CXX=${CMAKE_CXX_COMPILER}")
if(WIN32 AND MSVC)
    # Cargo's debug profile does not select the debug MSVC runtime used by Debug Qt.
    if(CMAKE_BUILD_TYPE STREQUAL "Debug")
        message(FATAL_ERROR "Use Release or RelWithDebInfo with MSVC.")
    endif()
    set(rust_target x86_64-pc-windows-msvc)
    set(rust_library_name image_compression_bridge.lib)
    set(rust_system_libraries advapi32 bcrypt dbghelp kernel32 ntdll synchronization userenv ws2_32)
    if(IMAGE_COMPRESSION_STANDALONE)
        get_target_property(qt_core_type Qt6::Core TYPE)
        if(NOT qt_core_type STREQUAL "STATIC_LIBRARY" OR NOT TARGET Qt6::QWindowsIntegrationPlugin)
            message(FATAL_ERROR "Standalone packaging requires static Qt with the Windows platform plugin.")
        endif()
        list(APPEND cargo_env "CARGO_ENCODED_RUSTFLAGS=-Ctarget-feature=+crt-static")
        set(CMAKE_MSVC_RUNTIME_LIBRARY MultiThreaded)
    endif()
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(rust_target x86_64-unknown-linux-gnu)
    set(rust_library_name libimage_compression_bridge.a)
    set(THREADS_PREFER_PTHREAD_FLAG TRUE)
    find_package(Threads REQUIRED)
    set(rust_system_libraries Threads::Threads ${CMAKE_DL_LIBS} m rt util)
else()
    message(FATAL_ERROR "Use MSVC on Windows or a native GNU/Linux toolchain.")
endif()

set(cargo_profile release)
set(cargo_profile_flag --release)
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(cargo_profile debug)
    unset(cargo_profile_flag)
endif()
set(cargo_target_dir "${CMAKE_CURRENT_BINARY_DIR}/cargo")
set(rust_library "${cargo_target_dir}/${rust_target}/${cargo_profile}/${rust_library_name}")
set(bridge_include_dir "${CMAKE_CURRENT_BINARY_DIR}/bridge-include")
set(bridge_header "image-compression-bridge/src/lib.rs.h")

# Let Cargo handle Rust dependencies and incremental rebuilds, and export the
# headers from the bridge build script's actual OUT_DIR (not its debug symlinks).
add_custom_target(rust-bridge
    COMMAND "${CMAKE_COMMAND}" -E env ${cargo_env} "${CMAKE_COMMAND}"
        "-DCARGO_EXECUTABLE=${CARGO_EXECUTABLE}"
        "-DCARGO_TARGET_DIR=${cargo_target_dir}"
        "-DRUST_TARGET=${rust_target}"
        "-DCARGO_PROFILE_FLAG=${cargo_profile_flag}"
        "-DBRIDGE_INCLUDE_DIR=${bridge_include_dir}"
        "-DBRIDGE_HEADER=${bridge_header}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/BuildRustBridge.cmake"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    BYPRODUCTS "${rust_library}" "${bridge_include_dir}/${bridge_header}" "${bridge_include_dir}/rust/cxx.h"
    VERBATIM
)

qt_add_executable(image-compression WIN32 MANUAL_FINALIZATION app/main.cpp)
add_dependencies(image-compression rust-bridge)
target_compile_features(image-compression PRIVATE cxx_std_17)
target_include_directories(image-compression PRIVATE "${bridge_include_dir}")
target_link_libraries(image-compression PRIVATE Qt6::Widgets "${rust_library}" ${rust_system_libraries})
if(IMAGE_COMPRESSION_STANDALONE)
    qt_import_plugins(image-compression INCLUDE_BY_TYPE platforms Qt6::QWindowsIntegrationPlugin)
endif()
qt_finalize_target(image-compression)
install(TARGETS image-compression RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")

if(BUILD_TESTING)
    add_test(NAME qt-rust-smoke COMMAND image-compression --smoke-test)
    set_tests_properties(qt-rust-smoke PROPERTIES TIMEOUT 15)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        set_tests_properties(qt-rust-smoke PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    endif()
endif()
