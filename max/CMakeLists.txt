# sillage~ : Max external built on the Sillage DSP core (../Source/core).
#
#   cmake -S max -B build-max -DMAX_SDK_PACKAGE_OUT_OF_TREE=ON
#   cmake --build build-max --config Release
#
# The ready-to-use Max package is then in build-max/package.

cmake_minimum_required(VERSION 3.25)

set(CMAKE_OSX_ARCHITECTURES "x86_64;arm64" CACHE STRING "macOS architectures")
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")

include(FetchContent)
FetchContent_Declare(
    max-sdk-base
    GIT_REPOSITORY https://github.com/Cycling74/max-sdk-base.git
    GIT_TAG        c03a2922a2a8ff149165a1e2ea134e9321d6e202)
FetchContent_MakeAvailable(max-sdk-base)

project(SillageMax)

add_subdirectory(source/sillage~)
