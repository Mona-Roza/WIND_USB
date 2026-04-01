// ---------------------------------------------------------------------------
//  Console USB Capture Application Example
//
//  This example demonstrates how to use the WIND_USB library to:
//  - Enumerate USB devices
//  - Display device information
//  - Set up packet filters
//  - Capture and process USB traffic in real-time
//
//  Requires: USBPcap driver → https://desowin.org/usbpcap/
//  Run as:   Administrator
// ---------------------------------------------------------------------------

#include <algorithm>
#include <iomanip>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "wind_usb.hpp"

using namespace WIND_USB;

// ---------------------------------------------------------------------------
//  Console Color Codes (VT100 ANSI colors)
// ---------------------------------------------------------------------------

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

static const char* stage_name(USBControlStage s) {
	switch (s) {
		case USBControlStage::Setup:
			return "SETUP";
		case USBControlStage::Data:
			return "DATA ";
		case USBControlStage::Status:
			return "STAT ";
		case USBControlStage::Complete:
			return "COMPL";
	}
	return "?????";
}

static std::string format_setup(const USB_SETUP_PACKET& s) {
	const char* dir		 = (s.bmRequestType & 0x80) ? "D->H" : "H->D";
	uint8_t type		 = (s.bmRequestType >> 5) & 0x03;
	const char* types[]	 = {"Std", "Cls", "Vnd", "???"};
	const char* recips[] = {"Dev", "Iface", "EP", "Other", "???"};
	uint8_t r			 = s.bmRequestType & 0x1F;
	const char* req		 = "?";
	if (type == 0) switch (s.bRequest) {
			case 0x00:
				req = "GET_STATUS";
				break;
			case 0x01:
				req = "CLEAR_FEATURE";
				break;
			case 0x03:
				req = "SET_FEATURE";
				break;
			case 0x05:
				req = "SET_ADDRESS";
				break;
			case 0x06:
				req = "GET_DESCRIPTOR";
				break;
			case 0x07:
				req = "SET_DESCRIPTOR";
				break;
			case 0x08:
				req = "GET_CONFIGURATION";
				break;
			case 0x09:
				req = "SET_CONFIGURATION";
				break;
			case 0x0A:
				req = "GET_INTERFACE";
				break;
			case 0x0B:
				req = "SET_INTERFACE";
				break;
		}
	std::ostringstream oss;
	oss << std::hex << std::uppercase;
	oss << dir << " " << types[type] << "/" << (r < 4 ? recips[r] : recips[4])
		<< " " << req
		<< " wVal=0x" << std::setw(4) << std::setfill('0') << s.wValue
		<< " wIdx=0x" << std::setw(4) << std::setfill('0') << s.wIndex
		<< " wLen=" << std::dec << s.wLength;
	return oss.str();
}

static std::string hex_dump(const std::vector<uint8_t>& data, size_t maxBytes = 16) {
	if (data.empty()) return "(empty)";
	std::ostringstream oss;
	oss << std::hex << std::uppercase << std::setfill('0');
	size_t n = std::min(data.size(), maxBytes);
	for (size_t i = 0; i < n; ++i) {
		if (i) oss << ' ';
		oss << std::setw(2) << static_cast<unsigned>(data[i]);
	}
	if (data.size() > maxBytes)
		oss << " . +" << std::dec << (data.size() - maxBytes) << "B";
	return oss.str();
}

// ---------------------------------------------------------------------------
//  Device Display Function
// ---------------------------------------------------------------------------

static void print_devices(const USBCapture& usb) {
	auto devices = usb.list_devices();
	auto ifaces	 = usb.list_capture_interfaces();

	std::cout << "\n+------------------------------------------------------+\n"
			  << "|              Connected USB Devices                   |\n"
			  << "+------------------------------------------------------+\n";

	if (devices.empty()) {
		std::cout << "  (none found)\n";
	} else {
		// Group devices by address to identify composite devices
		std::map<uint16_t, std::vector<size_t>> addressGroups;

		for (size_t i = 0; i < devices.size(); ++i) {
			const auto& d = devices[i];

			// Skip hubs and root hubs
			if (d.address == 0) continue;

			// Skip non-communicating devices (bridges, multiplexers, etc.)
			std::string desc	   = d.description;
			std::string desc_lower = desc;
			std::transform(desc_lower.begin(), desc_lower.end(), desc_lower.begin(), ::tolower);

			if (devices[i].address != 0) {
				addressGroups[devices[i].address].push_back(i);
			}
		}

		// Build list of filterable devices
		std::vector<size_t> filterableDevices;
		for (size_t i = 0; i < devices.size(); ++i) {
			const auto& d = devices[i];

			// Skip hubs and root hubs
			if (d.address == 0) continue;

			// Skip non-communicating devices
			std::string desc	   = d.description;
			std::string desc_lower = desc;
			std::transform(desc_lower.begin(), desc_lower.end(), desc_lower.begin(), ::tolower);

			if (desc_lower.find("hub") != std::string::npos ||
				desc_lower.find("bridge") != std::string::npos ||
				desc_lower.find("multiplexer") != std::string::npos ||
				desc_lower.find("repeater") != std::string::npos) {
				continue;  // Skip this device
			}

			// Skip generic "USB Composite Device" entries (MI=0xFF) when there are specific interfaces (MI!=0xFF) on the same address
			if (d.miNumber == 0xFF && desc_lower.find("composite") != std::string::npos) {
				// Check if there are specific interface entries for this address
				bool hasSpecificInterfaces = false;
				for (size_t j : addressGroups[d.address]) {
					if (devices[j].miNumber != 0xFF && devices[j].address == d.address) {
						hasSpecificInterfaces = true;
						break;
					}
				}
				if (hasSpecificInterfaces) {
					continue;  // Skip this generic composite device
				}
			}

			filterableDevices.push_back(i);
		}

		// Sort filterable devices by device address
		std::sort(filterableDevices.begin(), filterableDevices.end(),
				  [&devices](size_t a, size_t b) {
					  return devices[a].address < devices[b].address;
				  });

		// Display devices in sorted order
		int displayIndex = 0;
		for (size_t deviceIdx : filterableDevices) {
			const auto& d	  = devices[deviceIdx];
			std::string label = d.friendlyName.empty() ? d.description : d.friendlyName;
			std::cout << "\n  [" << displayIndex << "] " << label << '\n'
					  << "       VID/PID   : " << d.vidPidString() << '\n'
					  << "       HW-ID     : " << d.hardwareId << '\n'
					  << "       Mfg       : " << d.manufacturer << '\n';
			std::cout << "       Dev Addr  : " << (int)d.address << '\n';

			// Check if this device shares address with others (composite device)
			if (addressGroups[d.address].size() > 1) {
				std::cout << "       [Composite] ";
				if (d.miNumber != 0xFF) {
					std::cout << "Interface " << (int)d.miNumber << " (use filter: "
							  << d.vidPidMiString() << ")\n";
					std::cout << "       Endpoints : " << d.endpointListString() << '\n';
				} else {
					std::cout << "Multiple interfaces on same USB address.\n"
							  << "       Use filter: Dev=" << (int)d.address << " or endpoint filter.\n";
				}
			}

			displayIndex++;
		}
	}

	std::cout << "\n-- USBPcap Capture Interfaces --------------------------\n";
	if (ifaces.empty())
		std::cout << "  (none — is USBPcap installed? Run as Administrator?)\n";
	else
		for (const auto& iface : ifaces)
			std::cout << "  * " << iface << '\n';
	std::cout << '\n';
}

// ---------------------------------------------------------------------------
//  Packet Callback and Signal Handling
// ---------------------------------------------------------------------------

static std::atomic<uint64_t> g_packetCount{0};
static std::atomic<bool> g_quit{false};

static void on_packet(const USBPacket& pkt) {
	++g_packetCount;
	const char* arrow = (pkt.direction == USBDirection::Up) ? "^ UP  " : "v DOWN";
	const char* col	  = (pkt.direction == USBDirection::Up) ? Console::CYAN : Console::GREEN;

	std::cout
		<< Console::GREY << "[" << format_timestamp(pkt.timestamp) << "] "
		<< Console::RESET << col << arrow << Console::RESET
		<< "  Dev=" << std::setw(3) << pkt.deviceAddress
		<< "  EP=" << std::setw(2) << static_cast<unsigned>(pkt.endpoint)
		<< (pkt.endpointIn ? "(IN)" : "(OUT)")
		<< "  " << Console::BOLD << transfer_name(pkt.transferType) << Console::RESET;

	if (pkt.isACK) std::cout << Console::GREEN << " [ACK]" << Console::RESET;
	if (pkt.isSTALL) std::cout << Console::RED << " [STALL]" << Console::RESET;
	if (pkt.isNAK) std::cout << Console::YELLOW << " [NAK]" << Console::RESET;
	if (!pkt.isSuccess && !pkt.isSTALL && !pkt.isNAK)
		std::cout << Console::RED << " [ERR 0x"
				  << std::hex << std::uppercase << pkt.usbd_status
				  << std::dec << "]" << Console::RESET;

	if (pkt.transferType == USBTransferType::Control) {
		std::cout << "  Stage=" << stage_name(pkt.controlStage);
		if (pkt.isSetup)
			std::cout << "  " << Console::YELLOW << format_setup(pkt.setup) << Console::RESET;
	}
	if (!pkt.payload.empty())
		std::cout << "\n         " << Console::GREY << hex_dump(pkt.payload) << Console::RESET;
	std::cout << '\n';
}

BOOL WINAPI ctrl_handler(DWORD type) {
	if (type == CTRL_C_EVENT || type == CTRL_CLOSE_EVENT) {
		g_quit.store(true);
		USBCapture::instance().stop_capture();
		return TRUE;
	}
	return FALSE;
}

// ---------------------------------------------------------------------------
//  Main Application
// ---------------------------------------------------------------------------

int main() {
	Console::enableVT();
	SetConsoleOutputCP(CP_UTF8);
	SetConsoleCtrlHandler(ctrl_handler, TRUE);

	auto& usb = USBCapture::instance();
	print_devices(usb);	 // Display connected devices and capture interfaces

	auto ifaces = usb.list_capture_interfaces();
	if (ifaces.empty()) {
		std::cerr << "No USBPcap interfaces found.\n"
				  << "  * Install USBPcap: https://desowin.org/usbpcap/\n"
				  << "  * Run as Administrator.\n";
		return 1;
	}

	// Select capture interface (USBPcap1, or fallback to first available)
	std::string targetIface = "\\\\.\\USBPcap1";
	bool found				= false;
	for (const auto& iface : ifaces) {
		if (iface == targetIface) {
			found = true;
			break;
		}
	}
	if (!found) {
		std::cerr << "Could not find " << targetIface << " in interface list.\n";
		std::cout << "Available interfaces:\n";
		for (const auto& iface : ifaces)
			std::cout << "  " << iface << "\n";
		targetIface = ifaces.front();
		std::cout << "Falling back to " << targetIface << "\n";
	}

	std::string input;

	// Build filtered device list (exclude hubs, bridges, repeaters, generic composite devices)
	auto allDevices = usb.list_devices();
	std::vector<size_t> filterableDevices;	// indices of filterable devices

	// First pass: group devices by address
	std::map<uint16_t, std::vector<size_t>> addressGroups;
	for (size_t i = 0; i < allDevices.size(); ++i) {
		if (allDevices[i].address != 0) {
			addressGroups[allDevices[i].address].push_back(i);
		}
	}

	// Second pass: build filterable devices list
	for (size_t i = 0; i < allDevices.size(); ++i) {
		const auto& d = allDevices[i];

		// Skip hubs and root hubs
		if (d.address == 0) continue;

		// Skip non-communicating devices
		std::string desc	   = d.description;
		std::string desc_lower = desc;
		std::transform(desc_lower.begin(), desc_lower.end(), desc_lower.begin(), ::tolower);

		if (desc_lower.find("hub") != std::string::npos ||
			desc_lower.find("bridge") != std::string::npos ||
			desc_lower.find("multiplexer") != std::string::npos ||
			desc_lower.find("repeater") != std::string::npos) {
			continue;  // Skip this device
		}

		// Skip generic "USB Composite Device" entries when there are specific interfaces
		if (d.miNumber == 0xFF && desc_lower.find("composite") != std::string::npos) {
			// Check if there are specific interface entries for this address
			bool hasSpecificInterfaces = false;
			for (size_t j : addressGroups[d.address]) {
				if (allDevices[j].miNumber != 0xFF && allDevices[j].address == d.address) {
					hasSpecificInterfaces = true;
					break;
				}
			}
			if (hasSpecificInterfaces) {
				continue;  // Skip this generic composite device
			}
		}

		filterableDevices.push_back(i);
	}

	// Sort filterable devices by device address
	std::sort(filterableDevices.begin(), filterableDevices.end(),
			  [&allDevices](size_t a, size_t b) {
				  return allDevices[a].address < allDevices[b].address;
			  });

	std::cout << "\n=== Device Selection ===\n"
			  << "Enter device index [0-" << (filterableDevices.empty() ? 0 : filterableDevices.size() - 1)
			  << "] or 'all' for all devices: ";
	std::getline(std::cin, input);

	uint16_t targetDev = 0;
	uint8_t targetMi   = 0xFF;

	if (!input.empty() && input != "all") {
		try {
			int displayIndex = std::stoi(input);
			if (displayIndex >= 0 && displayIndex < static_cast<int>(filterableDevices.size())) {
				size_t actualIndex		= filterableDevices[displayIndex];
				const auto& selectedDev = allDevices[actualIndex];
				targetDev				= selectedDev.address;
				targetMi				= selectedDev.miNumber;
			} else {
				std::cout << "Invalid device index!\n";
			}
		} catch (...) {
			std::cout << "Invalid input!\n";
		}
	}

	uint8_t targetEp = 0xFF;  // 0xFF = no filter (capture all endpoints)

	USBFilter filter;
	std::cout << "\n=== Applying Filter ===\n";
	if (targetDev != 0) {
		filter.filterDeviceAddress = targetDev;
		std::cout << "Device Address: " << (int)targetDev;
		if (targetMi != 0xFF) {
			std::cout << " (MI=" << (int)targetMi << ")";
		}
		std::cout << '\n';
	} else {
		std::cout << "Device: ALL\n";
	}

	if (targetEp != 0xFF) {
		filter.filterEndpoint = targetEp;
		std::cout << "Endpoint: " << (int)targetEp << '\n';
	}

	usb.set_filter(filter);

	if (!usb.start_capture(targetIface, on_packet)) {
		std::cerr << "Failed to start capture.\n";
		return 1;
	}

	std::cout << "\nCapturing. Press ENTER or Ctrl-C to stop.\n\n";
	std::getline(std::cin, input);

	usb.stop_capture();
	std::cout << "\nTotal packets dispatched: " << g_packetCount.load() << '\n';
	return 0;
}
