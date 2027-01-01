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

    set(IGI_GAME_PATH "/Users/haseeb-mir/Downloads/IGI" CACHE PATH
        "Directory walked by the exhaustive game-file test")
    add_executable(igi1vm_game_tests tests/test_game_files.c)
    target_link_libraries(igi1vm_game_tests PRIVATE igi1vm_core)
    target_compile_definitions(igi1vm_game_tests PRIVATE
        IGI_GAME_PATH="${IGI_GAME_PATH}")
    add_test(NAME igi1vm_game_files COMMAND igi1vm_game_tests)

    add_executable(igi1vm_negative_tests tests/test_negative.c)
    target_link_libraries(igi1vm_negative_tests PRIVATE igi1vm_core)
    add_test(NAME igi1vm_negative COMMAND igi1vm_negative_tests)
endif()

option(IGI1VM_BUILD_GUI "Build the optional C++ Dear ImGui GUI" OFF)
if(IGI1VM_BUILD_GUI)
    enable_language(CXX)
    include(FetchContent)
    set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(glfw
        GIT_REPOSITORY https://github.com/glfw/glfw.git
        GIT_TAG 3.4
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(glfw)

    FetchContent_Declare(imgui
        GIT_REPOSITORY https://github.com/ocornut/imgui.git
        GIT_TAG v1.91.5
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(imgui)

    find_package(OpenGL REQUIRED)

    add_library(igi1vm_imgui STATIC
        "${imgui_SOURCE_DIR}/imgui.cpp"
        "${imgui_SOURCE_DIR}/imgui_draw.cpp"
        "${imgui_SOURCE_DIR}/imgui_tables.cpp"
        "${imgui_SOURCE_DIR}/imgui_widgets.cpp"
        "${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp"
        "${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp")
    target_include_directories(igi1vm_imgui PUBLIC
        "${imgui_SOURCE_DIR}" "${imgui_SOURCE_DIR}/backends")
    target_link_libraries(igi1vm_imgui PUBLIC glfw OpenGL::GL)
    target_compile_definitions(igi1vm_imgui PUBLIC GL_SILENCE_DEPRECATION)

    add_library(igi1vm_gui_model STATIC gui/model.cpp)
    target_link_libraries(igi1vm_gui_model PUBLIC igi1vm_core)
    set_target_properties(igi1vm_gui_model PROPERTIES
        CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)

    add_executable(igi1vm-gui gui/app.cpp)
    target_link_libraries(igi1vm-gui PRIVATE igi1vm_gui_model igi1vm_imgui)
    set_target_properties(igi1vm-gui PROPERTIES
        CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)

    if(BUILD_TESTING)
        add_executable(igi1vm_gui_tests gui/gui_tests.cpp)
        target_link_libraries(igi1vm_gui_tests PRIVATE igi1vm_gui_model)
        set_target_properties(igi1vm_gui_tests PROPERTIES
            CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
        add_test(NAME igi1vm_gui_e2e COMMAND igi1vm_gui_tests)
    endif()
endif()
