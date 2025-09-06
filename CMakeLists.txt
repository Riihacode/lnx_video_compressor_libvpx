cmake_minimum_required(VERSION 3.22)
project(vp9_transcoder)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_BUILD_TYPE Release)

# Use pkg-config to locate FFmpeg libs
find_package(PkgConfig REQUIRED)
pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET
  libavformat libavcodec libavutil libswscale)

add_executable(vp9_transcoder vp9_transcoder.cpp)

target_link_libraries(vp9_transcoder
  PkgConfig::FFMPEG
)

if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
  target_compile_options(vp9_transcoder PRIVATE -O3 -fexceptions -frtti)
endif()
