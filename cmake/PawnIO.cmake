# Reuse the official signed modules. Never build an unsigned replacement.
set(cache_dir "${PROJECT_SOURCE_DIR}/out/pawn-research")
file(MAKE_DIRECTORY "${cache_dir}")
function(pawn_archive name url sha)
  set(path "${cache_dir}/${name}.zip")
  if(NOT EXISTS "${path}")
    file(DOWNLOAD "${url}" "${path}" EXPECTED_HASH "SHA256=${sha}" TLS_VERIFY ON)
  endif()
  file(SHA256 "${path}" actual)
  if(NOT actual STREQUAL sha)
    message(FATAL_ERROR "Unexpected ${name} archive")
  endif()
endfunction()
pawn_archive(modules "https://github.com/namazso/PawnIO.Modules/releases/download/0.2.12/release_0_2_12.zip"
  09698897ce19b92f1043a2e322cfcf0b1fe823e0b576971b178a65244fb0af9d)
pawn_archive(PawnIO.Modules "https://codeload.github.com/namazso/PawnIO.Modules/zip/refs/tags/0.2.12"
  7ef5858098c1ff117319037401662182c3cc16d17cac900ede5370ed62fb64c6)
file(ARCHIVE_EXTRACT INPUT "${cache_dir}/modules.zip" DESTINATION "${CMAKE_BINARY_DIR}/pio"
  PATTERNS "IntelMSR.bin" "AMDFamily17.bin" "COPYING")
file(ARCHIVE_EXTRACT INPUT "${cache_dir}/PawnIO.Modules.zip" DESTINATION "${CMAKE_BINARY_DIR}/pio"
  PATTERNS "PawnIO.Modules-0.2.12/IntelMSR.p" "PawnIO.Modules-0.2.12/AMDFamily17.p"
           "PawnIO.Modules-0.2.12/include/*" "PawnIO.Modules-0.2.12/.github/workflows/ci.yml")
add_executable(FeatherSensors WIN32 src/sensors.cpp)
target_compile_features(FeatherSensors PRIVATE cxx_std_20)
target_compile_options(FeatherSensors PRIVATE /W4)
target_link_options(FeatherSensors PRIVATE /DEPENDENTLOADFLAG:0x800)
target_link_libraries(FeatherSensors PRIVATE bcrypt advapi32)
foreach(file IntelMSR.bin AMDFamily17.bin)
  configure_file("${CMAKE_BINARY_DIR}/pio/${file}" "${CMAKE_BINARY_DIR}/${file}" COPYONLY)
endforeach()
configure_file("${CMAKE_BINARY_DIR}/pio/COPYING" "${CMAKE_BINARY_DIR}/PawnIO-Modules-LICENSE.txt" COPYONLY)
