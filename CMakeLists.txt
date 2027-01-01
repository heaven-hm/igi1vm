cmake_minimum_required(VERSION 3.20)
project(igi1vm C)

file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" IGI1VM_VERSION LIMIT_COUNT 1)
string(STRIP "${IGI1VM_VERSION}" IGI1VM_VERSION)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

file(GLOB RECOVERED_SOURCES CONFIGURE_DEPENDS
     "${CMAKE_CURRENT_SOURCE_DIR}/recovered/*/*.c")
file(GLOB TOOL_SOURCES CONFIGURE_DEPENDS
     "${CMAKE_CURRENT_SOURCE_DIR}/src/*.c"
     "${CMAKE_CURRENT_SOURCE_DIR}/shim/*.c"
     "${CMAKE_CURRENT_SOURCE_DIR}/generated/*.c")
list(REMOVE_ITEM TOOL_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/src/main.c")

add_library(igi1vm_recovered STATIC ${RECOVERED_SOURCES})
add_library(igi1vm_core STATIC ${TOOL_SOURCES})
target_link_libraries(igi1vm_core PUBLIC igi1vm_recovered)
foreach(IGI1VM_TARGET igi1vm_recovered igi1vm_core)
target_include_directories(${IGI1VM_TARGET} PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/recovered"
    "${CMAKE_CURRENT_SOURCE_DIR}/recovered/asm"
    "${CMAKE_CURRENT_SOURCE_DIR}/recovered/chunk"
    "${CMAKE_CURRENT_SOURCE_DIR}/recovered/core"
    "${CMAKE_CURRENT_SOURCE_DIR}/recovered/device"
    "${CMAKE_CURRENT_SOURCE_DIR}/recovered/error"
    "${CMAKE_CURRENT_SOURCE_DIR}/recovered/list"
    "${CMAKE_CURRENT_SOURCE_DIR}/recovered/mem"
    "${CMAKE_CURRENT_SOURCE_DIR}/recovered/misc"
    "${CMAKE_CURRENT_SOURCE_DIR}/recovered/qtask"
    "${CMAKE_CURRENT_SOURCE_DIR}/recovered/script"
    "${CMAKE_CURRENT_SOURCE_DIR}/recovered/unknown"
)
endforeach()
target_compile_definitions(igi1vm_core PUBLIC
    IGI1VM_VERSION_DEFINED_STRING="${IGI1VM_VERSION}")
foreach(IGI1VM_TARGET igi1vm_recovered igi1vm_core)
    target_compile_options(${IGI1VM_TARGET} PRIVATE
        -fwrapv -fno-strict-aliasing -fsigned-char -w
        -Wno-int-conversion -Wno-incompatible-pointer-types
        -Wno-incompatible-function-pointer-types -Wno-return-type)
endforeach()
target_compile_options(igi1vm_recovered PRIVATE -O0 -Xclang -disable-lifetime-markers)
if(CMAKE_C_COMPILER_ID MATCHES "Clang")
    target_compile_options(igi1vm_recovered PRIVATE -Wno-deprecated-non-prototype)
    target_compile_options(igi1vm_core PRIVATE -Wno-deprecated-non-prototype)
endif()

add_executable(igi1vm src/main.c)
target_link_libraries(igi1vm PRIVATE igi1vm_core)
if(UNIX AND NOT APPLE)
    target_link_libraries(igi1vm PRIVATE m)
endif()
if(APPLE)
    target_link_libraries(igi1vm PRIVATE "-framework CoreFoundation")
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(igi1vm_tests tests/test_igi1vm.c)
    target_link_libraries(igi1vm_tests PRIVATE igi1vm_core)
    add_test(NAME igi1vm_unit COMMAND igi1vm_tests)
endif()
