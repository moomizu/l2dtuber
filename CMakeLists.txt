cmake_minimum_required(VERSION 3.28...3.30)

# Third-party Live2D code and MSVC warnings shouldn't break the build
set(CMAKE_COMPILE_WARNING_AS_ERROR OFF)

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/common/bootstrap.cmake" NO_POLICY_SCOPE)

project(${_name} VERSION ${_version})

include(compilerconfig)
include(defaults)
include(helpers)

add_library(${CMAKE_PROJECT_NAME} MODULE)

find_package(libobs REQUIRED)
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE OBS::libobs)

# Live2D Cubism Core + Framework (downloaded at configure time, never committed)
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/live2d.cmake")
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE cubism_framework)

if(WIN32)
  target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE ws2_32 winhttp)
  target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
else()
  target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE ${CMAKE_DL_LIBS})
endif()

target_sources(
  ${CMAKE_PROJECT_NAME}
  PRIVATE
    src/plugin-main.cpp
    src/live2d-source.cpp
    src/l2d-model.cpp
    src/l2d-renderer.cpp
    src/vts-config.cpp
    src/vts-api.cpp
    src/mini-ws.cpp
    src/lipsync.cpp
    src/cursor.cpp
    src/gamepad.cpp
    src/core-loader.cpp
    src/core-shim.cpp
    src/core-download.cpp
)

set_target_properties_plugin(${CMAKE_PROJECT_NAME} PROPERTIES OUTPUT_NAME ${_name})
