cmake_minimum_required(VERSION 3.28...3.30)

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/common/bootstrap.cmake" NO_POLICY_SCOPE)

project(${_name} VERSION ${_version})

option(ENABLE_FRONTEND_API "Use obs-frontend-api for UI functionality" ON)
option(ENABLE_QT "Use Qt functionality" ON)

include(compilerconfig)
include(defaults)
include(helpers)

add_library(${CMAKE_PROJECT_NAME} MODULE)

find_package(libobs REQUIRED)
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE OBS::libobs)

if(ENABLE_FRONTEND_API)
  find_package(obs-frontend-api REQUIRED)
  target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE OBS::obs-frontend-api)
endif()

if(ENABLE_QT)
  find_package(Qt6 COMPONENTS Widgets Core)
  target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE Qt6::Core Qt6::Widgets)
  target_compile_options(
    ${CMAKE_PROJECT_NAME}
    PRIVATE $<$<C_COMPILER_ID:Clang,AppleClang>:-Wno-quoted-include-in-framework-header -Wno-comma>
  )
  set_target_properties(
    ${CMAKE_PROJECT_NAME}
    PROPERTIES AUTOMOC ON AUTOUIC ON AUTORCC ON
  )
endif()

set_target_properties(${CMAKE_PROJECT_NAME} PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)

target_sources(
  ${CMAKE_PROJECT_NAME}
  PRIVATE src/plugin-main.cpp
          src/bridge-dock.cpp
          src/bridge-dock.hpp
          src/discord-window.cpp
          src/discord-window.hpp
          src/browser-panel.hpp
          src/media-server.cpp
          src/media-server.hpp
          src/control.cpp
          src/control.hpp
          src/media-capture.cpp
          src/media-capture.hpp
          src/salidas-persona.cpp
          src/salidas-persona.hpp
          src/omt-persona.cpp
          src/omt-persona.hpp
          src/omt/libomt.h
          src/sala.cpp
          src/sala.hpp
          src/rotulo.cpp
          src/rotulo.hpp
          src/terceros/obs-websocket-api.h
          src/grabador-personas.cpp
          src/grabador-personas.hpp
          src/audio-escritores.cpp
          src/audio-escritores.hpp
)

if(WIN32)
  target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE ws2_32)
endif()

# Codificador MP3 "shine" (LGPL-2, src/shine/COPYING), como libreria aparte y sin
# tratar sus advertencias como errores (no es codigo nuestro)
file(GLOB SHINE_FUENTES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/shine/*.c")
add_library(shine STATIC ${SHINE_FUENTES})
set_target_properties(shine PROPERTIES COMPILE_WARNING_AS_ERROR OFF POSITION_INDEPENDENT_CODE ON FOLDER "plugins")
if(MSVC)
  target_compile_options(shine PRIVATE /W0)
else()
  target_compile_options(shine PRIVATE -w)
endif()
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE shine)

set_target_properties_plugin(${CMAKE_PROJECT_NAME} PROPERTIES OUTPUT_NAME ${_name})
