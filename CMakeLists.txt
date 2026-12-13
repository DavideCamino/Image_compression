cmake_minimum_required(VERSION 3.24)
# Use the same version for update comparisons and the Windows package name.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Cargo.toml")
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/Cargo.toml" workspace_version_line
    REGEX "^version[ \t]*=[ \t]*\"[0-9]+\\.[0-9]+\\.[0-9]+\"$")
if(NOT workspace_version_line)
    message(FATAL_ERROR "Could not read the workspace version from Cargo.toml.")
endif()
string(REGEX MATCH "[0-9]+\\.[0-9]+\\.[0-9]+" workspace_version "${workspace_version_line}")
project(ImageCompression VERSION "${workspace_version}" LANGUAGES CXX)

if(CMAKE_CONFIGURATION_TYPES)
    message(FATAL_ERROR "Use a single-config generator, e.g. Ninja or Unix Makefiles.")
endif()
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()
set(target_processor "${CMAKE_SYSTEM_PROCESSOR}")
if(WIN32 AND MINGW)
    # CMake may leave the processor empty in an MSYS2 shell; use the compiler ABI.
    set(target_processor "${CMAKE_CXX_COMPILER_ARCHITECTURE_ID}")
endif()
if(CMAKE_CROSSCOMPILING OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8 OR
   NOT target_processor MATCHES "^(x86_64|AMD64|amd64)$")
    message(FATAL_ERROR "Only native x86-64 builds are supported.")
endif()
if(WIN32 AND NOT MINGW)
    message(FATAL_ERROR "On Windows, build from the MSYS2 UCRT64 shell with its MinGW toolchain.")
endif()

find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets Network)
find_program(CARGO_EXECUTABLE cargo REQUIRED)
include(GNUInstallDirs)
include(CTest)

set(cargo_env "CXX=${CMAKE_CXX_COMPILER}")
if(WIN32)
    set(rust_target x86_64-pc-windows-gnu)
    set(rust_library_name libimage_compression_bridge.a)
    set(rust_system_libraries advapi32 bcrypt kernel32 ntdll userenv ws2_32 dbghelp synchronization)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(rust_target x86_64-unknown-linux-gnu)
    set(rust_library_name libimage_compression_bridge.a)
    set(THREADS_PREFER_PTHREAD_FLAG TRUE)
    find_package(Threads REQUIRED)
    set(rust_system_libraries Threads::Threads ${CMAKE_DL_LIBS} m rt util)
else()
    message(FATAL_ERROR "Only Windows and Linux builds are supported.")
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

set(CMAKE_AUTOMOC ON)
add_library(image-compression-ui STATIC
    app/mainwindow.cpp app/batchworker.cpp app/updates.cpp app/localization.cpp)
qt_add_resources(image-compression-ui "translations"
    PREFIX "/i18n" BASE "app/i18n" FILES "app/i18n/it.json")
add_dependencies(image-compression-ui rust-bridge)
target_compile_features(image-compression-ui PUBLIC cxx_std_17)
target_include_directories(image-compression-ui PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/app"
    PRIVATE "${bridge_include_dir}")
target_link_libraries(image-compression-ui PUBLIC Qt6::Widgets
    PRIVATE Qt6::Network "${rust_library}" ${rust_system_libraries})
if(WIN32)
    target_link_libraries(image-compression-ui PRIVATE shell32)
endif()

function(finalize_desktop_executable target)
    target_link_libraries(${target} PRIVATE image-compression-ui)
    qt_finalize_target(${target})
endfunction()

qt_add_executable(image-compression WIN32 MANUAL_FINALIZATION app/main.cpp)
target_compile_definitions(image-compression PRIVATE IMAGE_COMPRESSION_VERSION="${PROJECT_VERSION}")
finalize_desktop_executable(image-compression)
install(TARGETS image-compression RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
install(FILES LICENSE DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/${PROJECT_NAME}")

if(WIN32)
    target_link_libraries(image-compression PRIVATE Qt6::Network)
    # The Cargo task can find the shared Qt DLLs without changing the caller's PATH.
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/qt-runtime-dir.txt"
        CONTENT "$<TARGET_FILE_DIR:Qt6::Core>\n")
endif()

if(BUILD_TESTING)
    find_package(Qt6 6.8 REQUIRED COMPONENTS Test)
    qt_add_executable(image-compression-workflow-test MANUAL_FINALIZATION app/tests/workflow_test.cpp)
    target_link_libraries(image-compression-workflow-test PRIVATE Qt6::Test)
    target_compile_definitions(image-compression-workflow-test PRIVATE
        IMAGE_COMPRESSION_FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/crates/core/tests/fixtures")
    finalize_desktop_executable(image-compression-workflow-test)

    qt_add_executable(image-compression-updates-test MANUAL_FINALIZATION app/tests/updates_test.cpp)
    target_link_libraries(image-compression-updates-test PRIVATE Qt6::Test)
    finalize_desktop_executable(image-compression-updates-test)

    add_test(NAME qt-rust-smoke COMMAND image-compression --smoke-test)
    add_test(NAME qt-workflow COMMAND image-compression-workflow-test)
    add_test(NAME qt-updates COMMAND image-compression-updates-test)
    set_tests_properties(qt-rust-smoke qt-workflow qt-updates PROPERTIES TIMEOUT 30)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        set_tests_properties(qt-rust-smoke qt-workflow qt-updates PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    endif()
endif()
