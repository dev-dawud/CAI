cmake_minimum_required(VERSION 3.20)

project(CAI VERSION 0.5.0 LANGUAGES CXX)

# Enforce standard C++20 without compiler-specific extensions
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CAI_HEADERS
    include/token.h
    include/lexer.h
    include/diag.h
    include/ast.h
    include/parser.h
    include/module_loader.h
    include/sema.h
    include/codegen.h
    include/cpp_keywords.h
    include/proc_runner.h
    include/toolchain.h
    include/driver.h
    include/grammar_export.h
)

set(CAI_CORE_SOURCES
    src/lexer.cpp
    src/diag.cpp
    src/parser.cpp
    src/module_loader.cpp
    src/sema.cpp
    src/codegen.cpp
    src/proc_runner.cpp
    src/toolchain.cpp
    src/driver.cpp
    src/grammar_export.cpp
)

# 1. Main compiler executable (cai)
add_executable(cai
    src/main.cpp
    ${CAI_CORE_SOURCES}
    ${CAI_HEADERS}
)

target_include_directories(cai PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)

set_property(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} PROPERTY VS_STARTUP_PROJECT cai)
set_property(TARGET cai PROPERTY VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")

if(MSVC)
    target_compile_options(cai PRIVATE /W4 /permissive-)
else()
    target_compile_options(cai PRIVATE -Wall -Wextra -Wpedantic)
endif()

# 2. Unit test executable (cai_tests)
enable_testing()

add_executable(cai_tests
    tests/test_main.cpp
    ${CAI_CORE_SOURCES}
    ${CAI_HEADERS}
)

target_include_directories(cai_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)

if(MSVC)
    target_compile_options(cai_tests PRIVATE /W4 /permissive-)
else()
    target_compile_options(cai_tests PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_test(NAME CaiCompilerTests COMMAND cai_tests)
