# ---------------------------------------------------------------------------
#  Automatic Threading Example (Auto-Threaded USB Capture)
#
#  This is a standalone project. Build with:
#    cmake -B build -G Ninja .
#    ninja -C build
#
#  Or simply run:
#    ./build_and_run.bat
# ---------------------------------------------------------------------------

cmake_minimum_required(VERSION 3.20)
project(usb_auto_threading_example)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Locate WIND_USB library (two directories up)
set(WIND_USB_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../..")
if(NOT EXISTS "${WIND_USB_DIR}/wind_usb.hpp")
    message(FATAL_ERROR "WIND_USB library not found at ${WIND_USB_DIR}")
endif()

# Build WIND_USB library
add_subdirectory(${WIND_USB_DIR} wind_usb)

# Build this example
add_executable(usb_auto_threading_example main.cpp)

target_include_directories(usb_auto_threading_example PRIVATE ${WIND_USB_DIR})
target_link_libraries(usb_auto_threading_example PRIVATE wind_usb)

# Compiler settings
if(MSVC)
    target_compile_options(usb_auto_threading_example PRIVATE /W4)
else()
    target_compile_options(usb_auto_threading_example PRIVATE -Wall -Wextra)
endif()
