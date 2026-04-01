// ---------------------------------------------------------------------------
//  WIND_USB Manual Threading Example
//
//  This example demonstrates how to use the WIND_USB library with manual
//  thread control instead of relying on automatic threading.
//
//  Use cases for manual threading:
//  - Custom thread pool management
//  - Integrating capture into a larger multi-threaded application
//  - CPU affinity / thread pinning
//  - Custom synchronization requirements
//  - Priority/scheduling control over producer/consumer threads
// ---------------------------------------------------------------------------

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <csignal>
#include <iomanip>
#include <iostream>
#include <map>
#include <thread>
#include <vector>

#include "wind_usb.hpp"

using namespace WIND_USB;

namespace Console {
static void enableVT() {
	HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
	DWORD m	 = 0;
	GetConsoleMode(h, &m);
	SetConsoleMode(h, m | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
}
static const char* RESET  = "\033[0m";
static const char* CYAN	  = "\033[36m";
static const char* GREEN  = "\033[32m";
static const char* YELLOW = "\033[33m";
static const char* RED	  = "\033[31m";
static const char* GREY	  = "\033[90m";
static const char* BOLD	  = "\033[1m";
}  // namespace Console

// ---------------------------------------------------------------------------
//  Formatting Helpers
// ---------------------------------------------------------------------------

static std::string format_timestamp(const std::chrono::system_clock::time_point& tp) {
	auto t		 = std::chrono::system_clock::to_time_t(tp);
	auto us		 = std::chrono::duration_cast<std::chrono::microseconds>(
					   tp.time_since_epoch())
					   .count() %
				   1'000'000;
	struct tm lm = {};
	localtime_s(&lm, &t);
	char buf[32];
	snprintf(buf, sizeof(buf), "%02d:%02d:%02d.%06lld",
			 lm.tm_hour, lm.tm_min, lm.tm_sec, (long long)us);
	return buf;
}

static const char* transfer_name(USBTransferType t) {
	switch (t) {
		case USBTransferType::Control:
			return "CTRL";
		case USBTransferType::Bulk:
			return "BULK";
		case USBTransferType::Interrupt:
			return "INT ";
		case USBTransferType::Isochronous:
			return "ISO ";
	}
	return "????";
}

// Helper to set thread names for debugging
void set_thread_name(const std::string& name) {
#if defined(_MSC_VER)
	const DWORD MS_VC_EXCEPTION = 0x406D1388;
#pragma pack(push, 1)
	struct THREADNAME_INFO {
		DWORD dwType;
		LPCSTR szName;
		DWORD dwThreadID;
		DWORD dwFlags;
	};
#pragma pack(pop)

	THREADNAME_INFO info;
	info.dwType		= 0x1000;
	info.szName		= name.c_str();
	info.dwThreadID = GetCurrentThreadId();
	info.dwFlags	= 0;

	__try {
		RaiseException(MS_VC_EXCEPTION, 0, sizeof(info) / sizeof(ULONG_PTR), (ULONG_PTR*)&info);
	} __except (EXCEPTION_EXECUTE_HANDLER) {
	}
#else
	(void)name;	 // Suppress unused parameter warning in non-MSVC compilers
#endif
}

// Packet statistics and callback
struct CaptureStats {
	uint64_t totalPackets	  = 0;
	uint64_t controlPackets	  = 0;
	uint64_t bulkPackets	  = 0;
	uint64_t interruptPackets = 0;
	uint64_t isochPackets	  = 0;
};

static CaptureStats g_stats;
static std::mutex g_statsMtx;

// Global flag for Ctrl+C handling
static std::atomic<bool> g_interrupted{false};

void on_packet(const USBPacket& pkt) {
	// Skip logging if user pressed Ctrl+C (prevents output corruption)
	if (g_interrupted.load()) return;

	{
		std::lock_guard<std::mutex> lk(g_statsMtx);
		g_stats.totalPackets++;

		switch (pkt.transferType) {
			case USBTransferType::Control:
				g_stats.controlPackets++;
				break;
			case USBTransferType::Bulk:
				g_stats.bulkPackets++;
				break;
			case USBTransferType::Interrupt:
				g_stats.interruptPackets++;
				break;
			case USBTransferType::Isochronous:
				g_stats.isochPackets++;
				break;
		}
	}

	// Print detailed packet info
	const char* arrow = (pkt.direction == USBDirection::Up) ? "^ UP  " : "v DOWN";
	const char* col	  = (pkt.direction == USBDirection::Up) ? Console::CYAN : Console::GREEN;

	std::cout << Console::GREY << "[" << format_timestamp(pkt.timestamp) << "] "
			  << Console::RESET << col << arrow << Console::RESET
			  << "  Dev=" << std::setw(3) << pkt.deviceAddress
			  << "  EP=" << std::setw(2) << static_cast<unsigned>(pkt.endpoint)
			  << (pkt.endpointIn ? "(IN)" : "(OUT)")
			  << "  " << Console::BOLD << transfer_name(pkt.transferType) << Console::RESET
			  << "  LEN=" << std::setw(5) << pkt.payload.size() << '\n';
}

void print_statistics() {
	std::lock_guard<std::mutex> lk(g_statsMtx);
	std::cout << "\n"
			  << Console::GREEN << Console::BOLD
			  << "=== Capture Statistics ===\n"
			  << Console::RESET;
	std::cout << "Total packets:     " << g_stats.totalPackets << '\n';
	std::cout << "Control:           " << g_stats.controlPackets << '\n';
	std::cout << "Bulk:              " << g_stats.bulkPackets << '\n';
	std::cout << "Interrupt:         " << g_stats.interruptPackets << '\n';
	std::cout << "Isochronous:       " << g_stats.isochPackets << '\n';
}

// Signal handler for Ctrl+C
void signal_handler(int signal) {
	if (signal == SIGINT) {
		std::cout << Console::YELLOW << "\n[!] Ctrl+C detected. Stopping capture...\n"
				  << Console::RESET;
		g_interrupted.store(true);
	}
}

int main() {
	Console::enableVT();

	// Register signal handler for Ctrl+C
	std::signal(SIGINT, signal_handler);
	g_interrupted.store(false);

	std::cout << Console::CYAN << Console::BOLD << "=== WIND_USB Manual Threading Example ===\n"
			  << Console::RESET;
	std::cout << "Demonstrates manual thread control with detailed logging.\n\n";

	auto& captures = USBCapture::instance();

	// Step 1: Enumerate and display USB devices
	std::cout << Console::GREEN << Console::BOLD << "=== Available USB Devices ===\n"
			  << Console::RESET;
	auto allDevices = captures.list_devices();
	for (size_t i = 0; i < allDevices.size() && i < 20; ++i) {
		const auto& dev = allDevices[i];
		std::cout << "[" << std::setw(2) << i << "] " << std::setw(40) << std::left
				  << dev.friendlyName;
		if (dev.vendorId != 0) {
			std::cout << "(VID: 0x" << std::hex << std::setw(4) << std::setfill('0')
					  << dev.vendorId << " PID: 0x" << std::setw(4) << dev.productId
					  << std::dec << std::setfill(' ') << ")";
		}
		std::cout << '\n';
	}

	// Step 2: Get USBPcap interfaces
	std::cout << "\n"
			  << Console::GREEN << Console::BOLD
			  << "=== Available Capture Interfaces ===\n"
			  << Console::RESET;
	auto ifaces = captures.list_capture_interfaces();
	if (ifaces.empty()) {
		std::cerr << Console::RED << "ERROR: No USBPcap interfaces found.\n"
				  << "Make sure USBPcap is installed (https://desowin.org/usbpcap/)\n"
				  << "and you're running as Administrator.\n"
				  << Console::RESET;
		return 1;
	}
	for (size_t i = 0; i < ifaces.size(); ++i) {
		std::cout << "[" << i << "] " << ifaces[i] << '\n';
	}

	// Step 3: Select capture interface
	std::cout << "\n"
			  << Console::YELLOW << "Enter capture interface index [0]: "
			  << Console::RESET;
	std::string input;
	std::getline(std::cin, input);
	size_t interfaceIdx = 0;
	if (!input.empty()) {
		try {
			interfaceIdx = std::stoi(input);
		} catch (...) {
		}
	}
	if (interfaceIdx >= ifaces.size()) {
		std::cerr << "Invalid interface selection.\n";
		return 1;
	}
	std::string selectedInterface = ifaces[interfaceIdx];

	// Step 4: Device filter selection
	std::cout << "\n"
			  << Console::GREEN << Console::BOLD << "=== Filter Options ===\n"
			  << Console::RESET;
	std::cout << "Filter to specific device or capture all?\n";
	std::cout << "[all] Capture all devices\n";

	std::vector<size_t> filterableIdx;
	for (size_t i = 0; i < allDevices.size() && i < 20; ++i) {
		if (allDevices[i].vendorId != 0) {
			std::cout << "[" << filterableIdx.size() << "]  " << allDevices[i].friendlyName
					  << '\n';
			filterableIdx.push_back(i);
		}
	}

	std::cout << "\n"
			  << Console::YELLOW << "Select device [all]: " << Console::RESET;
	input.clear();
	std::getline(std::cin, input);

	uint8_t targetDevice = 0;
	if (!input.empty() && input != "all") {
		try {
			size_t idx = std::stoi(input);
			if (idx < filterableIdx.size()) {
				targetDevice = allDevices[filterableIdx[idx]].address;
				std::cout << Console::GREEN << "Filter set to device address "
						  << (int)targetDevice << Console::RESET << '\n';
			}
		} catch (...) {
		}
	} else {
		std::cout << Console::GREEN << "Capturing all devices." << Console::RESET << '\n';
	}

	// Step 5: Apply filter and start capture
	std::cout << "\n"
			  << Console::GREEN << Console::BOLD << "=== Starting Capture ===\n"
			  << Console::RESET;
	std::cout << "Interface: " << selectedInterface << '\n';
	std::cout << "Filter: " << (targetDevice ? "Device " + std::to_string(targetDevice) : "All devices")
			  << '\n';

	USBFilter filter;
	if (targetDevice != 0) {
		filter.filterDeviceAddress = targetDevice;
	}
	captures.set_filter(filter);

	if (!captures.start_capture(selectedInterface, on_packet, false)) {	 // false = manual threading
		std::cerr << Console::RED << "Failed to start capture.\n"
				  << Console::RESET;
		return 1;
	}

	// Step 6: Create and manage threads manually
	std::cout << "\nSpawning producer and consumer threads...\n";

	std::thread producerThread([&selectedInterface, &captures]() {
		set_thread_name("USBCapture-Producer");
		std::cout << Console::CYAN << "  [Producer] Thread started\n"
				  << Console::RESET;
		captures.producer_loop(selectedInterface);
		std::cout << Console::CYAN << "  [Producer] Thread finished\n"
				  << Console::RESET;
	});

	std::thread consumerThread([&captures]() {
		set_thread_name("USBCapture-Consumer");
		std::cout << Console::CYAN << "  [Consumer] Thread started\n"
				  << Console::RESET;
		captures.consumer_loop();
		std::cout << Console::CYAN << "  [Consumer] Thread finished\n"
				  << Console::RESET;
	});

	// Step 7: Run capture for 30 seconds
	std::cout << Console::YELLOW
			  << "\nCapture running for 30 seconds (Press Ctrl-C to stop early)...\n"
			  << Console::RESET;
	std::cout << Console::GREY << "────────────────────────────────────────────────────"
			  << Console::RESET << '\n';

	for (int i = 0; i < 30 && captures.is_running() && !g_interrupted.load(); ++i) {
		std::this_thread::sleep_for(std::chrono::seconds(1));
		if (i % 10 == 0 && i > 0) {
			std::cout << Console::YELLOW << "  [" << i << "s elapsed] "
					  << g_stats.totalPackets << " packets captured\n"
					  << Console::RESET;
		}
	}

	// Step 8: Stop capture and wait for threads with timeout
	std::cout << Console::YELLOW << "\nStopping capture...\n"
			  << Console::RESET;
	captures.stop_capture();

	std::cout << "Waiting for threads to finish (max 5 seconds)...\n";
	auto waitStart	   = std::chrono::steady_clock::now();
	const auto timeout = std::chrono::seconds(5);

	// Wait for producer thread with timeout
	if (producerThread.joinable()) {
		while (producerThread.joinable() &&
			   (std::chrono::steady_clock::now() - waitStart) < timeout) {
			std::this_thread::sleep_for(std::chrono::milliseconds(100));
		}
		if (producerThread.joinable()) {
			std::cout << Console::RED << "  WARNING: Producer thread did not exit in time. "
					  << "Detaching...\n"
					  << Console::RESET;
			producerThread.detach();
		} else {
			producerThread.join();
			std::cout << "  Producer joined.\n";
		}
	}

	// Wait for consumer thread with timeout
	if (consumerThread.joinable()) {
		while (consumerThread.joinable() &&
			   (std::chrono::steady_clock::now() - waitStart) < timeout) {
			std::this_thread::sleep_for(std::chrono::milliseconds(100));
		}
		if (consumerThread.joinable()) {
			std::cout << Console::RED << "  WARNING: Consumer thread did not exit in time. "
					  << "Detaching...\n"
					  << Console::RESET;
			consumerThread.detach();
		} else {
			consumerThread.join();
			std::cout << "  Consumer joined.\n";
		}
	}

	// Step 9: Display statistics
	print_statistics();
	std::cout << "\n"
			  << Console::GREEN << "Example completed successfully!\n"
			  << Console::RESET;
	return 0;
}
