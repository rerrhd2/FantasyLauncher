cmake_minimum_required(VERSION 3.25)
project(FantasyUISmoke LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
find_package(Qt6 6.8 REQUIRED COMPONENTS Widgets Test)
add_executable(FantasyUISmoke
    FantasyUISmoke.cpp
    ../../launcher/ui/widgets/FantasyHome.cpp
    ../../launcher/ui/widgets/FantasyHome.h
    ../../launcher/resources/fantasy/fantasy.qrc
)
target_include_directories(FantasyUISmoke PRIVATE ../../launcher)
target_link_libraries(FantasyUISmoke PRIVATE Qt6::Widgets Qt6::Test)
if(MSVC)
    target_compile_options(FantasyUISmoke PRIVATE /utf-8)
endif()
