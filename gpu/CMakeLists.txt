cmake_minimum_required(VERSION 3.24)
project(crimson_gpu LANGUAGES CXX)
include(FetchContent)
# Pinned: the library has no releases and promises no stability.
FetchContent_Declare(nographics
    GIT_REPOSITORY https://github.com/sebbbi/NoGraphicsAPI
    GIT_TAG 6f5f336c20b2d0635dbd771d9d26fa02ebd3ce51)
FetchContent_MakeAvailable(nographics)
include(${nographics_SOURCE_DIR}/cmake/NoGraphicsAPIShaders.cmake)

set(dist ${CMAKE_BINARY_DIR}/dist)
set(shaders)
# Entry point and stage; each becomes shaders/<entry>.shader.
foreach(shader "cullMain compute" "pyramidMain compute" "vertexMain vertex" "solidMain fragment" "maskedMain fragment")
    separate_arguments(shader)
    list(GET shader 0 entry)
    list(GET shader 1 stage)
    NoGraphicsAPI_compile_slang(${dist}/shaders/${entry}.shader ${CMAKE_SOURCE_DIR}/geometry.slang ${entry} ${stage} DESCRIPTOR_BUFFER_FALLBACK)
    list(APPEND shaders ${dist}/shaders/${entry}.shader)
endforeach()

add_library(crimson_gpu SHARED gpu_nographics.cpp gpu.h geometry.slang ${shaders})
target_compile_features(crimson_gpu PRIVATE cxx_std_20)
target_link_libraries(crimson_gpu PRIVATE NoGraphicsAPI::NoGraphicsAPI)
if(MSVC)
    target_compile_options(crimson_gpu PRIVATE /W4 /permissive-)
endif()
set_target_properties(crimson_gpu PROPERTIES RUNTIME_OUTPUT_DIRECTORY_RELEASE ${dist})
