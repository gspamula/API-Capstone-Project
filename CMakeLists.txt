cmake_minimum_required(VERSION 3.15)
project(shinkansen_tracker)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(CURL REQUIRED)
find_package(nlohmann_json 3.11 REQUIRED)

add_executable(shinkansen_tracker main.cpp)

target_link_libraries(shinkansen_tracker PRIVATE
        CURL::libcurl
        nlohmann_json::nlohmann_json
)