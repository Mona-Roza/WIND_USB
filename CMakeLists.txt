# ---------------------------------------------------------------------------
#  WIND_USB Library - Windows USB Capture using USBPcap
#
#  This CMakeLists.txt builds the WIND_USB library that can be used
#  in any other project that needs USB capture functionality on Windows.
#
#  Examples are standalone projects:
#  - examples/auto_threading/
#  - examples/manual_threading/
#
#  Build examples independently with:
#    cd examples/auto_threading && cmake -B build -G Ninja . && ninja -C build
#    cd examples/manual_threading && cmake -B build -G Ninja . && ninja -C build
#
#  Or use the provided batch scripts:
#    examples/auto_threading/build_and_run.bat
#    examples/manual_threading/build_and_run.bat
# ---------------------------------------------------------------------------

cmake_minimum_required(VERSION 3.20)

# Define the library target
add_library(wind_usb STATIC
    src/wind_usb.cpp
)

# Set C++ standard
target_include_directories(wind_usb PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

# Link required Windows libraries
target_link_libraries(wind_usb PUBLIC
    setupapi
    ws2_32
    cfgmgr32
)

# Compile definitions
target_compile_definitions(wind_usb PRIVATE
    WIN32_LEAN_AND_MEAN
    _CRT_SECURE_NO_WARNINGS
)

# Set compiler features
set_target_properties(wind_usb PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
)

message(STATUS "WIND_USB library configured")
