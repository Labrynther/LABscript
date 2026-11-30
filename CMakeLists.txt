cmake_minimum_required(VERSION 3.20...4.4)
project(LABscript)

set(SOURCE_FILES
    src/main.c
    src/share.h
    src/keywordHash.h
    src/lexer.c
    src/parser.c
    src/preprocess.c
    src/sema.c)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug)
endif()

file(SHA256 ${CMAKE_CURRENT_SOURCE_DIR}/src/share.h HASH)

add_compile_definitions(ABI_HASH="${HASH}")

add_executable(${PROJECT_NAME} ${SOURCE_FILES})
