cmake_minimum_required(VERSION 3.31)
project(untitled1)

# Use a valid standard (C++17 or 20); C++26 is not yet supported
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Add your main and generated sources
add_executable(untitled1
        main.cpp
        parser.tab.c      # Bison output
        lex.yy.c          # Flex output
)

# Include current directory if parser.tab.h is needed by lex.yy.c or main.cpp
target_include_directories(untitled1 PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
