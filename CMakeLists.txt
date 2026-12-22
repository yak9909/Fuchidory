cmake_minimum_required(VERSION 3.24)
project(Fuchidory LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")   # static runtime (/MT)

# ---- Clipper2 (Boost Software License) ----
add_library(clipper2 STATIC
  third_party/clipper2/src/clipper.engine.cpp
  third_party/clipper2/src/clipper.offset.cpp
  third_party/clipper2/src/clipper.rectclip.cpp)
target_include_directories(clipper2 PUBLIC third_party/clipper2/include)

# ---- engine (no AE dependency) ----
add_library(fd_core STATIC
  src/core/fd_geom.cpp
  src/core/fd_color.cpp
  src/core/fd_raster.cpp
  src/core/fd_render.cpp)
target_include_directories(fd_core PUBLIC src/core)
target_link_libraries(fd_core PUBLIC clipper2)
if(MSVC)
  target_compile_options(fd_core PRIVATE /W3 /O2 /fp:precise)
  target_compile_definitions(fd_core PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()

# ---- comparison CLI ----

# ---- After Effects plugin (Fuchidory.aex -> dist/) ----
set(AESDK_ROOT "C:/AfterEffectsSDK/ae25.6_61.64bit.AfterEffectsSDK/Examples" CACHE PATH "AE SDK Examples folder")
set(PIPL_SRC ${CMAKE_SOURCE_DIR}/src/host/FuchidoryPiPL.r)
set(PIPL_RC ${CMAKE_BINARY_DIR}/FuchidoryPiPL.rc)
# PiPL: preprocess the .r, convert with PiPLtool, preprocess again into an .rc (the SDK samples' custom build step)
add_custom_command(OUTPUT ${PIPL_RC}
  COMMAND cl /nologo /I "${AESDK_ROOT}/Headers" /EP "${PIPL_SRC}" > "${CMAKE_BINARY_DIR}/FuchidoryPiPL.rr"
  COMMAND "${AESDK_ROOT}/Resources/PiPLtool.exe" FuchidoryPiPL.rr FuchidoryPiPL.rrc
  COMMAND cl /nologo /D "MSWindows" /EP FuchidoryPiPL.rrc > FuchidoryPiPL.rc
  WORKING_DIRECTORY ${CMAKE_BINARY_DIR}   # PiPLtool cannot open paths with spaces
  DEPENDS ${PIPL_SRC}
  COMMENT "Compiling the PiPL")
# CUDA kernels: compiled with nvcc directly (as the SDK's GPU sample does), linked with the static CUDA runtime.
# CUDA 12.2 keeps Pascal (sm_61) and later; MSVC 14.44's STL check is relaxed with the mismatch macro.
set(CUDA_ROOT "C:/Program Files/NVIDIA GPU Computing Toolkit/CUDA/v12.2" CACHE PATH "CUDA toolkit")
set(FD_CUDA_OBJ ${CMAKE_BINARY_DIR}/fd_cuda.obj)
# (every header nvcc reads: the shared kernels and the core headers; a change to any of them recompiles the kernels)
file(GLOB FD_CUDA_HEADERS ${CMAKE_SOURCE_DIR}/src/kernels/*.h ${CMAKE_SOURCE_DIR}/src/core/*.h)
add_custom_command(OUTPUT ${FD_CUDA_OBJ}
  COMMAND "${CUDA_ROOT}/bin/nvcc.exe" -c -O3 --default-stream per-thread -allow-unsupported-compiler -D_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH -Xcompiler /MT,/EHsc
          -gencode arch=compute_61,code=sm_61 -gencode arch=compute_75,code=sm_75 -gencode arch=compute_86,code=sm_86
          -gencode arch=compute_89,code=sm_89 -gencode arch=compute_90,code=compute_90
          -I "${CMAKE_SOURCE_DIR}/src/core" -o "${FD_CUDA_OBJ}" "${CMAKE_SOURCE_DIR}/src/gpu/fd_cuda.cu"
  DEPENDS ${CMAKE_SOURCE_DIR}/src/gpu/fd_cuda.cu ${CMAKE_SOURCE_DIR}/src/gpu/fd_cuda.h ${FD_CUDA_HEADERS}
  COMMENT "Compiling CUDA kernels")
set_source_files_properties(${FD_CUDA_OBJ} PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
# Development (FD_HOT_RELOAD=ON): the drawing lives in dist/engine/FuchidoryEngine.dll, which the .aex reloads whenever it is
# rebuilt, so engine changes reach a running After Effects. Release (OFF): the engine is linked into the .aex.
option(FD_HOT_RELOAD "engine as a reloadable DLL next to the .aex" ON)
if(FD_HOT_RELOAD)
  add_library(FuchidoryEngine SHARED src/engine/fd_engine.cpp ${FD_CUDA_OBJ})
  target_include_directories(FuchidoryEngine PRIVATE src/engine src/gpu)
  target_compile_definitions(FuchidoryEngine PRIVATE FD_ENGINE_DLL _CRT_SECURE_NO_WARNINGS)
  target_link_libraries(FuchidoryEngine PRIVATE fd_core "${CUDA_ROOT}/lib/x64/cudart_static.lib")
  set_target_properties(FuchidoryEngine PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY_RELEASE ${CMAKE_SOURCE_DIR}/dist/engine ARCHIVE_OUTPUT_DIRECTORY_RELEASE ${CMAKE_BINARY_DIR}/engine_lib)
  if(MSVC)
    target_compile_options(FuchidoryEngine PRIVATE /W3 /O2)
  endif()
  add_library(Fuchidory MODULE src/host/fuchidory.cpp src/host/fd_engine_loader.cpp ${PIPL_RC})
  target_compile_definitions(Fuchidory PRIVATE FD_HOT_RELOAD)
  target_link_libraries(Fuchidory PRIVATE fd_core)   # parameters only (fd_params.h); the drawing is in the DLL
  add_dependencies(Fuchidory FuchidoryEngine)
else()
  add_library(Fuchidory MODULE src/host/fuchidory.cpp src/host/fd_engine_loader.cpp src/engine/fd_engine.cpp ${PIPL_RC} ${FD_CUDA_OBJ})
  target_link_libraries(Fuchidory PRIVATE fd_core "${CUDA_ROOT}/lib/x64/cudart_static.lib")
endif()
target_include_directories(Fuchidory PRIVATE src/host src/engine src/gpu "${AESDK_ROOT}/Headers" "${AESDK_ROOT}/Headers/SP" "${AESDK_ROOT}/Util" "${AESDK_ROOT}/Resources")
target_compile_definitions(Fuchidory PRIVATE MSWindows WIN32 _WINDOWS _CRT_SECURE_NO_WARNINGS)
set_target_properties(Fuchidory PROPERTIES SUFFIX ".aex"
  RUNTIME_OUTPUT_DIRECTORY_RELEASE ${CMAKE_SOURCE_DIR}/dist LIBRARY_OUTPUT_DIRECTORY_RELEASE ${CMAKE_SOURCE_DIR}/dist)
if(MSVC)
  target_compile_options(Fuchidory PRIVATE /W3 /O2)
endif()

# ---- comparison / benchmark CLI (CPU, or CUDA with FD_CLI_CUDA=1) ----
add_executable(fd_cli tools/bench/fd_cli.cpp ${FD_CUDA_OBJ})
target_include_directories(fd_cli PRIVATE src/gpu)
target_link_libraries(fd_cli PRIVATE fd_core "${CUDA_ROOT}/lib/x64/cudart_static.lib")

# ==== Fuchidory2 (docs/superpowers/specs/2026-12-15-fuchidory2-design.md): CPU only, separate from the above ====
file(GLOB FD2_CORE_SRC CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/src2/core/*.cpp)
add_library(fd2_core STATIC ${FD2_CORE_SRC})
target_include_directories(fd2_core PUBLIC src2/core)
target_link_libraries(fd2_core PUBLIC clipper2)
file(GLOB FD2_TEST_SRC CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/tests/fd2/*.cpp)
add_executable(fd2_tests ${FD2_TEST_SRC})
target_link_libraries(fd2_tests PRIVATE fd2_core)
add_executable(fd2_cli tools/fd2/fd2_cli.cpp)
target_link_libraries(fd2_cli PRIVATE fd2_core)
# the After Effects plugin (dist/Fuchidory2.aex, CPU only)
set(PIPL2_SRC ${CMAKE_SOURCE_DIR}/src2/host/Fuchidory2PiPL.r)
set(PIPL2_RC ${CMAKE_BINARY_DIR}/Fuchidory2PiPL.rc)
add_custom_command(OUTPUT ${PIPL2_RC}
  COMMAND cl /nologo /I "${AESDK_ROOT}/Headers" /EP "${PIPL2_SRC}" > "${CMAKE_BINARY_DIR}/Fuchidory2PiPL.rr"
  COMMAND "${AESDK_ROOT}/Resources/PiPLtool.exe" Fuchidory2PiPL.rr Fuchidory2PiPL.rrc
  COMMAND cl /nologo /D "MSWindows" /EP Fuchidory2PiPL.rrc > Fuchidory2PiPL.rc
  WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
  DEPENDS ${PIPL2_SRC}
  COMMENT "Compiling the Fuchidory2 PiPL")
add_library(Fuchidory2 MODULE src2/host/fuchidory2.cpp src2/host/fd2_layer_image.cpp ${PIPL2_RC})
target_link_libraries(Fuchidory2 PRIVATE fd2_core)
target_include_directories(Fuchidory2 PRIVATE "${AESDK_ROOT}/Headers" "${AESDK_ROOT}/Headers/SP" "${AESDK_ROOT}/Util" "${AESDK_ROOT}/Resources")
target_compile_definitions(Fuchidory2 PRIVATE MSWindows WIN32 _WINDOWS _CRT_SECURE_NO_WARNINGS)
set_target_properties(Fuchidory2 PROPERTIES SUFFIX ".aex"
  RUNTIME_OUTPUT_DIRECTORY_RELEASE ${CMAKE_SOURCE_DIR}/dist LIBRARY_OUTPUT_DIRECTORY_RELEASE ${CMAKE_SOURCE_DIR}/dist)
if(MSVC)
  target_compile_options(Fuchidory2 PRIVATE /W3 /O2 /utf-8)
endif()
# test-only effects (tests/ae2probe): not built by default; .\build.ps1 -Target FD2ProbeSmart / FD2ProbeLegacy puts them in dist/
foreach(PROBE_KIND Smart Legacy)
  if(PROBE_KIND STREQUAL "Smart")
    set(PROBE_DEF 1)
  else()
    set(PROBE_DEF 0)
  endif()
  set(PROBE_RC ${CMAKE_BINARY_DIR}/Probe${PROBE_KIND}PiPL.rc)
  add_custom_command(OUTPUT ${PROBE_RC}
    COMMAND cl /nologo /DFDPROBE_SMART=${PROBE_DEF} /I "${AESDK_ROOT}/Headers" /EP "${CMAKE_SOURCE_DIR}/tests/ae2probe/ProbePiPL.r" > "${CMAKE_BINARY_DIR}/Probe${PROBE_KIND}PiPL.rr"
    COMMAND "${AESDK_ROOT}/Resources/PiPLtool.exe" Probe${PROBE_KIND}PiPL.rr Probe${PROBE_KIND}PiPL.rrc
    COMMAND cl /nologo /D "MSWindows" /EP Probe${PROBE_KIND}PiPL.rrc > Probe${PROBE_KIND}PiPL.rc
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
    DEPENDS ${CMAKE_SOURCE_DIR}/tests/ae2probe/ProbePiPL.r
    COMMENT "Compiling the FD2Probe ${PROBE_KIND} PiPL")
  add_library(FD2Probe${PROBE_KIND} MODULE EXCLUDE_FROM_ALL tests/ae2probe/probe.cpp ${PROBE_RC})
  target_include_directories(FD2Probe${PROBE_KIND} PRIVATE "${AESDK_ROOT}/Headers" "${AESDK_ROOT}/Headers/SP" "${AESDK_ROOT}/Util" "${AESDK_ROOT}/Resources")
  target_compile_definitions(FD2Probe${PROBE_KIND} PRIVATE MSWindows WIN32 _WINDOWS _CRT_SECURE_NO_WARNINGS FDPROBE_SMART=${PROBE_DEF})
  set_target_properties(FD2Probe${PROBE_KIND} PROPERTIES SUFFIX ".aex"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE ${CMAKE_SOURCE_DIR}/dist LIBRARY_OUTPUT_DIRECTORY_RELEASE ${CMAKE_SOURCE_DIR}/dist)
  if(MSVC)
    target_compile_options(FD2Probe${PROBE_KIND} PRIVATE /W3 /O2 /utf-8)
  endif()
endforeach()
if(MSVC)
  target_compile_options(fd2_core PRIVATE /W3 /O2 /fp:precise /utf-8)
  target_compile_options(fd2_tests PRIVATE /W3 /O2 /fp:precise /utf-8)
  target_compile_definitions(fd2_core PRIVATE _CRT_SECURE_NO_WARNINGS)
  target_compile_definitions(fd2_tests PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
