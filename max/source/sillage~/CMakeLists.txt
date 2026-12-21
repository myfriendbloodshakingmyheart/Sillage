set_property(DIRECTORY PROPERTY max::external YES)
set(AUTHOR_DOMAIN "org.sillage")
project(sillage_tilde)

set(SILLAGE_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../../Source")

target_sources(sillage_tilde PRIVATE
    sillage~.cpp
    ${SILLAGE_SOURCE_DIR}/core/Analyzer.cpp
    ${SILLAGE_SOURCE_DIR}/core/Renderer.cpp
    ${SILLAGE_SOURCE_DIR}/core/Voice.cpp
    ${SILLAGE_SOURCE_DIR}/core/Engine.cpp)

target_include_directories(sillage_tilde PRIVATE ${SILLAGE_SOURCE_DIR})

if(WIN32)
    # Keep windows.h from defining min and max macros
    target_compile_definitions(sillage_tilde PRIVATE NOMINMAX)
endif()
if(MSVC)
    target_compile_options(sillage_tilde PRIVATE /utf-8)
endif()
