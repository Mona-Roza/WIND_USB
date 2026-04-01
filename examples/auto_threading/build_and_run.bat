@echo off
setlocal enabledelayedexpansion

REM ---------------------------------------------------------------------------
REM  Build and Run Script for Auto-Threading USB Capture Example
REM 
REM  This script builds the auto-threading example in its own build folder
REM  (auto_threading/build/) using a standalone CMakeLists.txt configuration.
REM 
REM  Steps:
REM  1. Creates build folder in auto_threading/build/
REM  2. Configures CMake with standalone configuration
REM  3. Builds the executable
REM  4. Runs the application
REM 
REM  Requirements:
REM  - CMake 3.20+ installed and in PATH
REM  - Ninja build system installed and in PATH
REM  - Visual Studio C++ compiler or MinGW
REM  - USBPcap driver installed
REM  - Run as Administrator (for USB capture)
REM ---------------------------------------------------------------------------

echo.
echo ========================================
echo  Auto-Threading USB Capture Example
echo  Build and Run Script (Local Build)
echo ========================================
echo.

REM Get the script directory (auto_threading folder)
set SCRIPT_DIR=%~dp0
echo Script directory: %SCRIPT_DIR%

REM Set local build folder
set BUILD_DIR=%SCRIPT_DIR%build
echo Build directory: %BUILD_DIR%
echo.

REM Check if CMake is available
cmake --version >nul 2>&1
if errorlevel 1 (
    echo ERROR: CMake not found in PATH!
    echo Please install CMake 3.20+ from https://cmake.org/
    pause
    exit /b 1
)

REM Check if Ninja is available
ninja --version >nul 2>&1
if errorlevel 1 (
    echo WARNING: Ninja not found in PATH
    echo Attempting to use alternative generator...
)

echo.
echo ---- Step 1: Configuring CMake (Local Build) ----

REM Clean old CMake cache to force fresh compiler detection
if exist "%BUILD_DIR%\CMakeCache.txt" (
    echo Cleaning old CMake cache...
    del /q "%BUILD_DIR%\CMakeCache.txt" >nul 2>&1
)
if exist "%BUILD_DIR%\CMakeFiles" (
    echo Removing old CMake files...
    rmdir /s /q "%BUILD_DIR%\CMakeFiles" >nul 2>&1
)

REM Configure with explicit Ninja generator and force GCC/MinGW compiler
cmake -B "%BUILD_DIR%" -G Ninja -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++ "%SCRIPT_DIR%"
if errorlevel 1 (
    echo ERROR: CMake configuration failed!
    echo Trying without explicit compiler specification...
    cmake -B "%BUILD_DIR%" -G Ninja "%SCRIPT_DIR%"
    if errorlevel 1 (
        echo ERROR: CMake configuration failed!
        pause
        exit /b 1
    )
)
echo CMake configuration successful.

echo.
echo ---- Step 2: Building Project ----
ninja -C "%BUILD_DIR%"
if errorlevel 1 (
    echo ERROR: Build failed!
    pause
    exit /b 1
)
echo Build successful.

echo.
echo ---- Step 3: Running Auto-Threading Example ----
echo.
echo NOTE: This application requires Administrator privileges for USB capture.
echo If you see "Permission denied" errors, please run this script as Administrator.
echo.

REM Run the auto-threading example from local build
if exist "%BUILD_DIR%\usb_auto_threading_example.exe" (
    echo Launching: %BUILD_DIR%\usb_auto_threading_example.exe
    echo.
    call "%BUILD_DIR%\usb_auto_threading_example.exe"
    set EXIT_CODE=!errorlevel!
) else (
    echo ERROR: Executable not found at %BUILD_DIR%\usb_auto_threading_example.exe
    pause
    exit /b 1
)

echo.
echo ========================================
echo  Application exited with code: %EXIT_CODE%
echo ========================================
echo.
pause
exit /b %EXIT_CODE%
