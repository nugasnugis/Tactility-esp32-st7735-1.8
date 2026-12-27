cmake_minimum_required(VERSION 3.20)

include("${CMAKE_CURRENT_LIST_DIR}/../../Buildscripts/module.cmake")

file(GLOB_RECURSE SOURCE_FILES "source/*.c*")

tactility_add_module(nnos-camera-module
    SRCS ${SOURCE_FILES}
    INCLUDE_DIRS include/
    REQUIRES TactilityKernel platform-esp32 driver
)

# Only the custom NNOS device pulls this component in. Export a feature define so
# shared Tactility sources register/build the Camera app only for that device.
if (DEFINED ENV{ESP_IDF_VERSION})
    target_compile_definitions(${COMPONENT_LIB} INTERFACE NNOS_CAMERA_SUPPORTED=1)
endif()
