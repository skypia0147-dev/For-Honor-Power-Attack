cmake_minimum_required(VERSION 3.20)
set(VCPKG_TARGET_TRIPLET "x64-windows-static" CACHE STRING "" FORCE)
project(ForHonorPowerAttack VERSION 2.1.3)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# CommonLibSSE-NG pulls Catch2 in when testing is on; force it off before the
# library is added or the build fails on the test target's options.
option(CommonLibSSE_POSH_GENERATION "Generate .posh.d.ts type definition file" OFF)
option(CommonLibSSE_TESTING "Build tests" OFF)
set(CommonLibSSE_TESTING OFF CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)

find_package(fmt CONFIG REQUIRED)
find_package(spdlog CONFIG REQUIRED)

# CommonLibSSE-NG: the developer's machine names a shared prebuilt install in cmake/Local.cmake (not published);
# everywhere else cmake/CommonLibSSE.cmake fetches the same pinned commit and builds it from source.
include("${CMAKE_SOURCE_DIR}/cmake/Local.cmake" OPTIONAL)
if(FHPA_COMMONLIB_ENTRY AND EXISTS "${FHPA_COMMONLIB_ENTRY}")
    include("${FHPA_COMMONLIB_ENTRY}")
else()
    include("${CMAKE_SOURCE_DIR}/cmake/CommonLibSSE.cmake")
endif()

find_path(SIMPLEINI_INCLUDE_DIRS "SimpleIni.h")

add_library(${PROJECT_NAME} MODULE
    src/main.cpp
    src/ForHonorPowerAttack.cpp
    src/Menu.cpp
)

target_precompile_headers(${PROJECT_NAME} PRIVATE src/PCH.h)
target_link_libraries(${PROJECT_NAME} PRIVATE CommonLibSSE::CommonLibSSE)
# The plugin version is the project version above, written once.
target_compile_definitions(${PROJECT_NAME} PRIVATE
    FHPA_VERSION_MAJOR=${PROJECT_VERSION_MAJOR}
    FHPA_VERSION_MINOR=${PROJECT_VERSION_MINOR}
    FHPA_VERSION_PATCH=${PROJECT_VERSION_PATCH})
target_include_directories(${PROJECT_NAME} PRIVATE ${SIMPLEINI_INCLUDE_DIRS})

set_target_properties(${PROJECT_NAME} PROPERTIES OUTPUT_NAME "ForHonorPowerAttack" PREFIX "" SUFFIX ".dll")

# ---- deploy ---------------------------------------------------------------
# Opt-in: -D FHPA_DEPLOY_DIR=<mod folder>. The DLL and the readmes are synced;
# the INI is only written when it is not there, so a rebuild never reverts a
# setting edited by hand.
set(FHPA_DEPLOY_DIR "" CACHE PATH "Optional mod folder to deploy to")
if(FHPA_DEPLOY_DIR)
    set(FHPA_PLUGIN_DIR "${FHPA_DEPLOY_DIR}/SKSE/Plugins")
    add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${FHPA_PLUGIN_DIR}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "$<TARGET_FILE:${PROJECT_NAME}>" "${FHPA_PLUGIN_DIR}/$<TARGET_FILE_NAME:${PROJECT_NAME}>"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/README.md" "${CMAKE_CURRENT_SOURCE_DIR}/README.ko.md" "${FHPA_DEPLOY_DIR}"
        COMMAND ${CMAKE_COMMAND}
                -D "SRC=${CMAKE_CURRENT_SOURCE_DIR}/dist/SKSE/Plugins/${PROJECT_NAME}.ini"
                -D "DST=${FHPA_PLUGIN_DIR}/${PROJECT_NAME}.ini"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/deploy_ini.cmake"
        COMMENT "Deploying ForHonorPowerAttack.dll to ${FHPA_DEPLOY_DIR}")
endif()
