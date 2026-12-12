# Live2D Cubism dependencies.
#
# Nothing from Live2D is stored in this repo. At configure time we download:
#   * Cubism Native Framework (Live2D Open Software License) from Live2D's GitHub, pinned to 5-r.5
#   * Cubism Core (Live2D Proprietary Software License, redistributable files) from the
#     live2d-py source package on PyPI, pinned by SHA-256. It ships the official, unmodified
#     Core files that match Framework 5-r.5 (Core dated 2026-04-02).
#
# To use your own copies instead, pass -DCUBISM_FRAMEWORK_DIR=... and/or -DCUBISM_CORE_DIR=...
# (CUBISM_CORE_DIR is the "Core" folder from the official Cubism SDK for Native zip).

include(FetchContent)

set(CUBISM_FRAMEWORK_DIR "" CACHE PATH "Path to CubismNativeFramework (leave empty to download)")
set(CUBISM_CORE_DIR "" CACHE PATH "Path to Cubism SDK 'Core' folder (leave empty to download)")

if(NOT CUBISM_FRAMEWORK_DIR)
  FetchContent_Declare(
    cubism_framework_src
    GIT_REPOSITORY https://github.com/Live2D/CubismNativeFramework.git
    GIT_TAG 145155d2c5bdd8d23475cef9cc3ab46d3220190c # 5-r.5
    GIT_SHALLOW FALSE
  )
  FetchContent_GetProperties(cubism_framework_src)
  if(NOT cubism_framework_src_POPULATED)
    FetchContent_Populate(cubism_framework_src)
  endif()
  set(CUBISM_FRAMEWORK_DIR "${cubism_framework_src_SOURCE_DIR}")
endif()

if(NOT CUBISM_CORE_DIR)
  FetchContent_Declare(
    cubism_core_src
    URL https://files.pythonhosted.org/packages/a2/52/4655c6d861d0b6ad5984d6bc59a45bac7221bb0c4d8373d971e6e5ee4a1d/live2d_py-1.1.1.tar.gz
    URL_HASH SHA256=ef3776034a3e0e0b128819e85e6fba875f008f138812f49b164f34505174e7fe
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  )
  FetchContent_GetProperties(cubism_core_src)
  if(NOT cubism_core_src_POPULATED)
    FetchContent_Populate(cubism_core_src)
  endif()
  set(CUBISM_CORE_DIR "${cubism_core_src_SOURCE_DIR}/Live2D/V3/Core")
endif()

message(STATUS "Cubism Framework: ${CUBISM_FRAMEWORK_DIR}")
message(STATUS "Cubism Core:      ${CUBISM_CORE_DIR}")

# ---- Core (prebuilt static library) ----
if(WIN32)
  set(_core_lib "${CUBISM_CORE_DIR}/lib/windows/x86_64/143/Live2DCubismCore_MD.lib")
elseif(APPLE)
  if(CMAKE_OSX_ARCHITECTURES MATCHES "arm64" OR CMAKE_SYSTEM_PROCESSOR MATCHES "arm64")
    set(_core_lib "${CUBISM_CORE_DIR}/lib/macos/arm64/libLive2DCubismCore.a")
  else()
    set(_core_lib "${CUBISM_CORE_DIR}/lib/macos/x86_64/libLive2DCubismCore.a")
  endif()
else()
  set(_core_lib "${CUBISM_CORE_DIR}/lib/linux/x86_64/libLive2DCubismCore.a")
endif()

if(NOT EXISTS "${_core_lib}")
  message(FATAL_ERROR "Cubism Core library not found at ${_core_lib}")
endif()

add_library(cubism_core STATIC IMPORTED)
set_target_properties(
  cubism_core
  PROPERTIES IMPORTED_LOCATION "${_core_lib}" INTERFACE_INCLUDE_DIRECTORIES "${CUBISM_CORE_DIR}/include"
)

# ---- Framework (compiled from source, without any of Live2D's GPU renderers) ----
file(GLOB_RECURSE _fw_sources CONFIGURE_DEPENDS "${CUBISM_FRAMEWORK_DIR}/src/*.cpp")
list(FILTER _fw_sources EXCLUDE REGEX "/Rendering/(OpenGL|D3D9|D3D11|Metal|Vulkan)/")
list(FILTER _fw_sources EXCLUDE REGEX "/Model/CubismUserModel\\.cpp$")

add_library(cubism_framework STATIC ${_fw_sources} "${CMAKE_CURRENT_SOURCE_DIR}/src/cubism-stubs.cpp")
target_include_directories(cubism_framework SYSTEM PUBLIC "${CUBISM_FRAMEWORK_DIR}/src")
target_link_libraries(cubism_framework PUBLIC cubism_core)
set_target_properties(cubism_framework PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(MSVC)
  target_compile_options(cubism_framework PRIVATE /W0 /wd4819)
else()
  target_compile_options(cubism_framework PRIVATE -w)
endif()
