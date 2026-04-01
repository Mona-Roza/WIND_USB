# WIND_USB Examples

This directory contains standalone example projects demonstrating how to use the WIND_USB library.

Each example is an **independent project** with its own `CMakeLists.txt` that builds everything needed, including the WIND_USB library itself.

## Available Examples

### 1. Auto-Threading Example (`auto_threading/`)

A complete interactive console application that demonstrates:

- **Device Enumeration**: Lists all connected USB devices with details
- **Device Filtering**: Select specific devices or all devices to monitor
- **Packet Capture**: Real-time capture and display of USB traffic
- **Packet Parsing**: Decodes USB packet headers, control transfers, and payloads
- **Status Handling**: Shows ACK/NAK/STALL responses and error codes
- **Automatic Threading**: Uses library's built-in thread management (default)

**Quick Start:**

Simply double-click `build_and_run.bat` in the auto_threading folder:
```
WIND_USB/examples/auto_threading/build_and_run.bat
```

Or run manually:
```bash
# From the example directory
cd WIND_USB/examples/auto_threading
cmake -B build -G Ninja .
ninja -C build
./build/usb_auto_threading_example.exe
```

**Run as Administrator** — USBPcap access requires elevated privileges.

### 2. Manual Threading Example (`manual_threading/`)

Demonstrates how to use the WIND_USB library with **custom thread management**:

- **Manual Thread Control**: Creates and manages producer/consumer threads directly
- **Custom Thread Names**: Uses diagnostic naming for easier debugging
- **Thread Affinity**: Shows how to pin threads to specific CPU cores (extensible)
- **Integration Pattern**: Example of integrating WIND_USB into larger multi-threaded applications
- **Statistics Tracking**: Demonstrates thread-safe packet counting and statistics

**Key difference from automatic threading:**
- Set `autoThread = false` in `start_capture()`
- Call `producer_loop()` and `consumer_loop()` from your own threads
- Gives you full control over thread scheduling and lifecycle

**Quick Start:**

Simply double-click `build_and_run.bat` in the manual_threading folder:
```
WIND_USB/examples/manual_threading/build_and_run.bat
```

Or run manually:
```bash
# From the example directory
cd WIND_USB/examples/manual_threading
cmake -B build -G Ninja .
ninja -C build
./build/usb_manual_threading_example.exe
```

**Use manual threading when:**
- You need custom thread pool management
- You want CPU affinity / thread pinning control
- You're integrating capture into a larger multi-threaded application
- You require custom synchronization with other components
- You need priority/scheduling control over capture threads

**Run as Administrator** — USBPcap access requires elevated privileges.

## Building Examples

**The easiest way:** Simply double-click the `build_and_run.bat` file in each example folder. This will:
1. Create a local `build/` folder
2. Configure CMake
3. Build the WIND_USB library and example
4. Run the example (requires Administrator for USB capture)

**Manually:**
```bash
cd WIND_USB/examples/auto_threading
cmake -B build -G Ninja .
ninja -C build
./build/usb_auto_threading_example.exe
```

Or from manual_threading:
```bash
cd WIND_USB/examples/manual_threading
cmake -B build -G Ninja .
ninja -C build
./build/usb_manual_threading_example.exe
```

## Example Code Patterns

Each example in this directory showcases:

1. **Singleton Access**: Using `USBCapture::instance()`
2. **Device Enumeration**: Calling `list_devices()` and filtering results
3. **Capture Setup**: Starting capture with `start_capture()`
4. **Packet Processing**: Implementing a `PacketCallback` function
5. **Filtering**: Using `USBFilter` struct to filter traffic
6. **Signal Handling**: Graceful shutdown with Ctrl-C handling

These patterns can be adapted for your own applications.

## Integration into Your Project

To integrate WIND_USB into your own project:

1. Add WIND_USB as a subdirectory to your CMakeLists.txt:
   ```cmake
   add_subdirectory(path/to/WIND_USB)
   ```

2. Link your executable against `wind_usb`:
   ```cmake
   target_link_libraries(your_app PRIVATE wind_usb)
   ```

3. Include the WIND_USB header in your source:
   ```cpp
   #include "WIND_USB/wind_usb.hpp"
   using namespace WIND_USB;
   ```

4. Use the library:
   ```cpp
   auto& usb = USBCapture::instance();
   auto devices = usb.list_devices();
   usb.start_capture(interface, callback);
   ```

See the auto_threading example for a complete working implementation.
