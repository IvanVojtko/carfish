# The map drawn from OSM Scout Server's vector tiles. Stands alone, with the
# Qt of a PC (6) or of the phone (5.6):
#   cmake -S app/tests/vectortiles -B /tmp/vt && cmake --build /tmp/vt && /tmp/vt/test_vectortiles
cmake_minimum_required(VERSION 3.5)
project(test_vectortiles CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_AUTOMOC ON)
find_package(Qt6 QUIET COMPONENTS Quick Network Test)
if(Qt6_FOUND)
    set(QT Qt6)
else()
    find_package(Qt5 REQUIRED COMPONENTS Quick Network Test)
    set(QT Qt5)
endif()
set(SRC ${CMAKE_CURRENT_SOURCE_DIR}/../../src)
add_executable(test_vectortiles
    test_vectortiles.cpp
    ${SRC}/map/vectortile.cpp
    ${SRC}/map/vectorpainter.cpp
    ${SRC}/map/osmscouttiles.cpp)
target_include_directories(test_vectortiles PRIVATE ${SRC})
target_link_libraries(test_vectortiles ${QT}::Quick ${QT}::Network ${QT}::Test)
