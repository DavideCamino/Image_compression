cmake_minimum_required(VERSION 3.24)

execute_process(
    COMMAND "${CARGO_EXECUTABLE}" build --locked --package image-compression-bridge
        --target "${RUST_TARGET}" --target-dir "${CARGO_TARGET_DIR}" ${CARGO_PROFILE_FLAG}
        --message-format=json-render-diagnostics
    OUTPUT_VARIABLE cargo_messages
    COMMAND_ERROR_IS_FATAL ANY
)

# Cargo reports the actual build-script output directory, including on an
# incremental build. Do not rely on a glob over Cargo's hashed directories.
string(REPLACE ";" "\\;" cargo_messages "${cargo_messages}")
string(REPLACE "\n" ";" cargo_messages "${cargo_messages}")
foreach(message_line IN LISTS cargo_messages)
    if(message_line STREQUAL "")
        continue()
    endif()
    string(JSON reason GET "${message_line}" reason)
    if(reason STREQUAL "build-script-executed")
        string(JSON package_id GET "${message_line}" package_id)
        if(package_id MATCHES "#image-compression-bridge@")
            string(JSON bridge_out GET "${message_line}" out_dir)
        endif()
    endif()
endforeach()
if(NOT DEFINED bridge_out)
    message(FATAL_ERROR "Cargo did not report the bridge build-script output directory.")
endif()

foreach(header IN ITEMS "${BRIDGE_HEADER}" rust/cxx.h)
    get_filename_component(header_parent "${BRIDGE_INCLUDE_DIR}/${header}" DIRECTORY)
    file(MAKE_DIRECTORY "${header_parent}")
    file(COPY_FILE "${bridge_out}/cxxbridge/include/${header}"
        "${BRIDGE_INCLUDE_DIR}/${header}" ONLY_IF_DIFFERENT)
endforeach()
