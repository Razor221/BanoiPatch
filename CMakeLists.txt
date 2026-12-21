cmake_minimum_required(VERSION 3.20)

if(POLICY CMP0091)
    cmake_policy(SET CMP0091 NEW)
endif()

project(BorderlessDE LANGUAGES C CXX)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "BorderlessDE requires a 64-bit (x64) toolchain (CMAKE_SIZEOF_VOID_P=${CMAKE_SIZEOF_VOID_P}).")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_library(MinHook STATIC
    libs/MinHook/src/buffer.c
    libs/MinHook/src/hook.c
    libs/MinHook/src/trampoline.c
    libs/MinHook/src/hde64.c
)

target_include_directories(MinHook
    PUBLIC  libs/MinHook/include
    PRIVATE libs/MinHook/src
)

if(MSVC)
    target_compile_options(MinHook PRIVATE /Z7 /MP)
endif()

add_library(xinput1_3 SHARED
    src/dllmain.cpp
    src/Proxy.cpp
    src/Config.cpp
    src/Logger.cpp
    src/WindowHooks.cpp
    src/DxgiHooks.cpp
    xinput1_3.def
)

target_include_directories(xinput1_3 PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_compile_definitions(xinput1_3 PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    UNICODE
    _UNICODE
    _WIN32_WINNT=0x0A00
)

if(MSVC)
    target_compile_options(xinput1_3 PRIVATE
        /W4
        /permissive-
        /EHsc
        /Z7
        /MP
        $<$<CONFIG:Release>:/O2 /Ob2 /Oi>
    )
    target_link_options(xinput1_3 PRIVATE
        /DEBUG
        /OPT:REF
        /OPT:ICF
    )
endif()

target_link_libraries(xinput1_3 PRIVATE
    MinHook
    user32
)

set_target_properties(xinput1_3 PROPERTIES
    OUTPUT_NAME "xinput1_3"
    SUFFIX ".dll"
    PREFIX ""
)

include(CTest)
enable_testing()

if(BUILD_TESTING)
    add_executable(test_borderless
        tests/test_borderless.cpp
        src/Config.cpp
    )

    target_include_directories(test_borderless PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
    )

    target_compile_definitions(test_borderless PRIVATE
        WIN32_LEAN_AND_MEAN
        NOMINMAX
        UNICODE
        _UNICODE
        _WIN32_WINNT=0x0A00
    )

    if(MSVC)
        target_compile_options(test_borderless PRIVATE
            /W4
            /permissive-
            /EHsc
            /Z7
            /MP
        )
    endif()

    add_test(NAME BorderlessTests COMMAND test_borderless $<TARGET_FILE:xinput1_3>)
endif()
