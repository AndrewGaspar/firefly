cmake_minimum_required(VERSION 3.24)
project(firefly VERSION 0.8.0 LANGUAGES C CXX)

option(LATEST_DLSS "Include the optional NVIDIA runtimes from scripts/fetch-dlss" OFF)
option(STREAMLINE_214 "Package Jackson with the optional Streamline 2.14 runtime" OFF)
option(LOCAL_DLSSNR "Include the owner's local neural rendering library" OFF)
if((STREAMLINE_214 OR LOCAL_DLSSNR) AND NOT LATEST_DLSS)
  message(FATAL_ERROR "The Streamline and neural variants require LATEST_DLSS.")
endif()
if(LOCAL_DLSSNR)
  set(neural "$ENV{DLSSNR_LIBRARY}")
  set(check_neural "${CMAKE_CURRENT_SOURCE_DIR}/scripts/check-neural")
  execute_process(COMMAND "${check_neural}" "${neural}" COMMAND_ERROR_IS_FATAL ANY)
endif()
set(deps "${CMAKE_CURRENT_SOURCE_DIR}/build/deps")
set(dxc "${deps}/dxc/bin/dxc")
set(minhook "${deps}/minhook")
if(NOT EXISTS "${dxc}" OR NOT EXISTS "${minhook}/include/MinHook.h")
  message(FATAL_ERROR "Run scripts/fetch-deps before configuring.")
endif()

# MinHook 1.3.4 decodes one extra instruction even though it only needs
# to jump back once the copied prologue covers JMP_REL. HDE64 rejects
# VEX at that boundary on these games. Allow the VEX prefix only in
# the original, untouched tail. Keep every copied instruction validated.
file(SHA256 "${minhook}/src/trampoline.c" trampoline_hash)
if(NOT trampoline_hash STREQUAL "f13a169f803ff5a8e45c58ce668b4377a9878c0fc4452369b8a1325065186b2b")
  message(FATAL_ERROR "Unexpected MinHook trampoline.c. Recheck the VEX boundary fix.")
endif()
file(READ "${minhook}/src/trampoline.c" trampoline)
string(REPLACE "if (hs.flags & F_ERROR)"
  "if ((hs.flags & F_ERROR) && (oldPos < sizeof(JMP_REL) || *(LPBYTE)pOldInst != 0xc5))"
  trampoline "${trampoline}")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/trampoline.c" CONTENT "${trampoline}" @ONLY)
add_library(minhook STATIC
  ${minhook}/src/buffer.c
  ${minhook}/src/hook.c
  "${CMAKE_CURRENT_BINARY_DIR}/trampoline.c"
  ${minhook}/src/hde/hde64.c)
target_include_directories(minhook PUBLIC ${minhook}/include PRIVATE ${minhook}/src)

# Generate once, even if both DLLs are being built in parallel.
foreach(stage vs ps)
  set(header "${CMAKE_CURRENT_BINARY_DIR}/stereo_${stage}.h")
  set(source "${CMAKE_CURRENT_SOURCE_DIR}/shaders/stereo.hlsl")
  add_custom_command(OUTPUT ${header}
    COMMAND ${dxc} -T ${stage}_6_0 -E ${stage} -Vn stereo_${stage} -Fh ${header} ${source}
    DEPENDS ${source} shaders/reproject.hlsli ${dxc} VERBATIM)
  list(APPEND shader_headers ${header})
endforeach()
if(LOCAL_DLSSNR)
  set(header "${CMAKE_CURRENT_BINARY_DIR}/neural_cs.h")
  set(source "${CMAKE_CURRENT_SOURCE_DIR}/shaders/neural.hlsl")
  add_custom_command(OUTPUT ${header}
    COMMAND ${dxc} -T cs_6_0 -E cs -Vn neural_cs -Fh ${header} ${source}
    DEPENDS ${source} shaders/neural_blend.hlsli ${dxc} VERBATIM)
  list(APPEND shader_headers ${header})
endif()
add_custom_target(shaders DEPENDS ${shader_headers})

file(GLOB sources CONFIGURE_DEPENDS src/*.cpp)
function(add_mod MOD_ID MOD_NAME STEAM_ID GAME_NAME)
  set(out "${CMAKE_CURRENT_BINARY_DIR}/${MOD_ID}")
  set(proxy "${MOD_ID}_proxy")
  add_library(${proxy} SHARED ${sources} src/dxgi.def)
  add_dependencies(${proxy} shaders)
  set_target_properties(${proxy} PROPERTIES
    PREFIX "" OUTPUT_NAME dxgi RUNTIME_OUTPUT_DIRECTORY "${out}" ARCHIVE_OUTPUT_DIRECTORY "${out}")
  target_compile_features(${proxy} PRIVATE cxx_std_20)
  target_include_directories(${proxy} PRIVATE src third_party ${CMAKE_CURRENT_BINARY_DIR})
  target_compile_definitions(${proxy} PRIVATE
    MOD_ID="${MOD_ID}" MOD_NAME="${MOD_NAME}" MOD_VERSION="${PROJECT_VERSION}"
    WIN32_LEAN_AND_MEAN NOMINMAX UNICODE _UNICODE)
  target_compile_options(${proxy} PRIVATE -Wall -fno-strict-aliasing)
  target_link_options(${proxy} PRIVATE -static -Wl,--no-insert-timestamp)
  target_link_libraries(${proxy} PRIVATE minhook d3d12 dxguid uuid version ws2_32)

  include(packaging/options.cmake)
  configure_file(packaging/quiver-options.toml.in ${out}/quiver-options.toml @ONLY)
  configure_file(packaging/quiver-mod.toml.in ${out}/quiver-mod.toml @ONLY)
  configure_file(packaging/settings.ini.in ${out}/${MOD_ID}.ini @ONLY)
  configure_file(${minhook}/LICENSE.txt ${out}/MinHook-LICENSE.txt COPYONLY)

  set(metadata ${out}/quiver-mod.toml ${out}/quiver-options.toml ${out}/MinHook-LICENSE.txt)
  set(payload $<TARGET_FILE:${proxy}> ${out}/${MOD_ID}.ini)
  if(LATEST_DLSS)
    target_compile_definitions(${proxy} PRIVATE LATEST_DLSS=1)
    set(dlss "${CMAKE_CURRENT_SOURCE_DIR}/third_party/DLSS-310.9.16")
    list(APPEND payload ${dlss}/nvngx_dlss.dll ${dlss}/nvngx_dlssg.dll)
  endif()
  if(STREAMLINE_214)
    target_compile_definitions(${proxy} PRIVATE STREAMLINE_214=1)
    set(sl "${CMAKE_CURRENT_SOURCE_DIR}/third_party/Streamline-2.14.16")
    foreach(plugin common dlss dlss_g interposer pcl reflex)
      list(APPEND payload ${sl}/sl.${plugin}.dll)
    endforeach()
    list(APPEND metadata ${sl}/Streamline-LICENSE.txt ${sl}/Streamline-3rd-party-licenses.md
                         ${sl}/Reflex-LICENSE.txt ${sl}/NVIDIA-RTX-LICENSE.txt)
  endif()
  if(LOCAL_DLSSNR)
    target_compile_definitions(${proxy} PRIVATE LOCAL_DLSSNR=1)
    set(local_copy
      COMMAND "${check_neural}" "${neural}"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "${neural}" "${out}/mod/nvngx_dlssnr.dll"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "${neural}" "${out}/package/files/nvngx_dlssnr.dll")
  endif()

  # Quiver Lab overlays one flat folder. Installed mods overlay only package/files.
  add_custom_target(${MOD_ID} ALL
    COMMAND ${CMAKE_COMMAND} "-DOUT=${out}" "-DNEURAL=${LOCAL_DLSSNR}"
      "-DMETADATA=$<JOIN:${metadata},|>" "-DPAYLOAD=$<JOIN:${payload},|>"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/prepare-package.cmake"
    COMMAND ${CMAKE_COMMAND} -E make_directory ${out}/mod ${out}/package/files
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${metadata} ${payload} ${out}/mod/
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${metadata} ${out}/package/
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${payload} ${out}/package/files/
    ${local_copy}
    DEPENDS ${proxy} VERBATIM COMMENT "Packaging ${MOD_NAME} for Quiver and the lab")
endfunction()

if(NOT STREAMLINE_214)
  add_mod(firefly Firefly 1888930 "The Last of Us Part I")
endif()
add_mod(jackson Jackson 2531310 "The Last of Us Part II Remastered")
