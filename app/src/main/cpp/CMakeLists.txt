cmake_minimum_required(VERSION 3.22.1)
project(forestjourney CXX)

add_library(forestjourney SHARED
        jni_bridge.cpp engine.cpp renderer.cpp textures.cpp world.cpp meshes.cpp)
target_compile_features(forestjourney PRIVATE cxx_std_17)
target_compile_options(forestjourney PRIVATE -O3 -ffast-math -Wall)
target_link_libraries(forestjourney android log GLESv3)
target_link_options(forestjourney PRIVATE -Wl,-z,max-page-size=16384)
