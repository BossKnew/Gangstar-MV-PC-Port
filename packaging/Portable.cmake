# The portable launcher embeds only the game-free parts of a second MSVC
# link. Use a separate Cargo target directory so a normal build never reuses it.
if(NOT CMAKE_BUILD_TYPE STREQUAL "Release")
  message(FATAL_ERROR "Portable builds require Release")
endif()
if(NOT EXISTS "${FFX_KIT}/upscalers/include/ffx_upscale.h" OR NOT EXISTS "${XESS_ROOT}/inc/xess/xess.h")
  message(FATAL_ERROR "The Windows release ZIP includes both FidelityFX and XeSS. Set -SdkRoot or omit -Portable for a local build.")
endif()
find_program(PWSH pwsh REQUIRED)
find_program(RUSTC rustc REQUIRED)
set(layout "${PROJECT_BINARY_DIR}/layout")
file(MAKE_DIRECTORY "${layout}")
set(tool "${layout}/prepare-layout.exe")
set(blank "${layout}/layout.obj")
add_custom_command(OUTPUT "${tool}"
  COMMAND "${RUSTC}" --edition=2021 -O "${PROJECT_SOURCE_DIR}/rust/layout.rs" -o "${tool}"
  DEPENDS rust/layout.rs rust/coff.rs VERBATIM)
add_custom_command(OUTPUT "${blank}"
  COMMAND "${tool}" object
  DEPENDS "${tool}" "${TRANSLATED_SIZE}" WORKING_DIRECTORY "${layout}" VERBATIM)
set_source_files_properties("${blank}" PROPERTIES GENERATED TRUE EXTERNAL_OBJECT TRUE)
gmv_host(GMV.Layout gmv_blank "${blank}")
set_target_properties(GMV.Layout PROPERTIES OUTPUT_NAME layout RUNTIME_OUTPUT_DIRECTORY "${layout}")

set(pieces "${layout}/prefix.dat" "${layout}/middle.dat" "${layout}/suffix.dat" "${layout}/host.sha256")
add_custom_command(OUTPUT ${pieces}
  COMMAND "${tool}" split
  COMMAND "${PWSH}" -NoProfile -File "${CMAKE_CURRENT_LIST_DIR}/Verify-Layout.ps1"
          -Reference "$<TARGET_FILE:GMV.AOT64>" -LayoutDir "${layout}"
  DEPENDS "${tool}" "${TRANSLATED_SIZE}" GMV.Layout GMV.AOT64 packaging/Verify-Layout.ps1
  WORKING_DIRECTORY "${layout}" VERBATIM)

set(portable_lib "${PROJECT_BINARY_DIR}/portable-cargo/release/gmv_appcheck.lib")
add_custom_command(OUTPUT "${portable_lib}"
  COMMAND "${CMAKE_COMMAND}" -E env "GMV_LAYOUT=${layout}" "${CARGO}" build
          --manifest-path "${PROJECT_SOURCE_DIR}/rust/Cargo.toml"
          --target-dir "${PROJECT_BINARY_DIR}/portable-cargo" --locked --offline
          --release --lib --features portable
  DEPENDS ${pieces} "${TRANSLATED_SIZE}" gmv_rust rust/Cargo.toml rust/Cargo.lock rust/appcheck.rs
          rust/image.rs rust/profile.rs rust/translate.rs rust/portable.rs VERBATIM)
add_custom_target(gmv_portable_lib DEPENDS "${portable_lib}")
gmv_launcher(GangstarMVPortable "${portable_lib}")
add_dependencies(GangstarMVPortable gmv_portable_lib)
set_target_properties(GangstarMVPortable PROPERTIES
  OUTPUT_NAME GangstarMV RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/portable")
