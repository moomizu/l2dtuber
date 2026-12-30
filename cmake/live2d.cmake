# Live2D Cubism dependencies.
#
# Nothing from Live2D is stored in this repo, and the plugin itself doesn't contain Live2D's
# Cubism Core: users download that from Live2D inside OBS (src/core-download.cpp) and the plugin
# loads it at runtime (src/core-loader.cpp + the generated src/core-shim.cpp).
#
# At build time we only need:
#   * Cubism Native Framework (Live2D Open Software License) from Live2D's GitHub, pinned to 5-r.5
#   * the Cubism Core *header* from Live2D's official SDK zip (pinned by SHA-256)
#
# To use your own copies, pass -DCUBISM_FRAMEWORK_DIR=... and/or -DCUBISM_CORE_DIR=... (the SDK's "Core" folder).

include(FetchContent)

set(CUBISM_FRAMEWORK_DIR "" CACHE PATH "Path to CubismNativeFramework (leave empty to download)")
set(CUBISM_CORE_DIR "" CACHE PATH "Path to Cubism SDK 'Core' folder (leave empty to download)")

if(NOT CUBISM_FRAMEWORK_DIR)
  FetchContent_Declare(
    cubism_framework_src
    GIT_REPOSITORY https://github.com/Live2D/CubismNativeFramework.git
    GIT_TAG 145155d2c5bdd8d23475cef9cc3ab46d3220190c # 5-r.5
    GIT_SHALLOW FALSE
    SOURCE_SUBDIR do-not-add-subdirectory # just download, don't build their CMake project
  )
  FetchContent_MakeAvailable(cubism_framework_src)
  set(CUBISM_FRAMEWORK_DIR "${cubism_framework_src_SOURCE_DIR}")
endif()

if(NOT CUBISM_CORE_DIR)
  FetchContent_Declare(
    cubism_sdk_src
    URL https://cubism.live2d.com/sdk-native/bin/CubismSdkForNative-5-r.5.zip
    URL_HASH SHA256=7ff3a4bbc19c0a8728965aa522ab77eb11b252916453e68a8a78d3b71188bb12
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SOURCE_SUBDIR do-not-add-subdirectory
  )
  FetchContent_MakeAvailable(cubism_sdk_src)
  set(CUBISM_CORE_DIR "${cubism_sdk_src_SOURCE_DIR}/Core")
endif()

message(STATUS "Cubism Framework: ${CUBISM_FRAMEWORK_DIR}")
message(STATUS "Cubism Core:      ${CUBISM_CORE_DIR}")

# ---- Core: header only (the library itself is loaded at runtime) ----
if(NOT EXISTS "${CUBISM_CORE_DIR}/include/Live2DCubismCore.h")
  message(FATAL_ERROR "Live2DCubismCore.h not found in ${CUBISM_CORE_DIR}/include")
endif()

# ---- Framework (compiled from source, without any of Live2D's GPU renderers) ----
file(GLOB_RECURSE _fw_sources CONFIGURE_DEPENDS "${CUBISM_FRAMEWORK_DIR}/src/*.cpp")
list(FILTER _fw_sources EXCLUDE REGEX "/Rendering/(OpenGL|D3D9|D3D11|Metal|Vulkan)/")
list(FILTER _fw_sources EXCLUDE REGEX "/Model/CubismUserModel\\.cpp$")

add_library(cubism_framework STATIC ${_fw_sources} "${CMAKE_CURRENT_SOURCE_DIR}/src/cubism-stubs.cpp")
target_include_directories(cubism_framework SYSTEM PUBLIC "${CUBISM_FRAMEWORK_DIR}/src" "${CUBISM_CORE_DIR}/include")
if(WIN32)
  # match the calling convention of Live2D's Windows DLL
  target_compile_definitions(cubism_framework PUBLIC CSM_CORE_WIN32_DLL=1)
endif()
set_target_properties(cubism_framework PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(MSVC)
  target_compile_options(cubism_framework PRIVATE /W0 /wd4819)
else()
  target_compile_options(cubism_framework PRIVATE -w)
endif()
