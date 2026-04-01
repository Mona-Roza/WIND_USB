// ---------------------------------------------------------------------------
//  wind_usb.hpp
//
//  Windows USB capture library using USBPcap.
//  No Npcap / WinPcap needed — only Windows system libraries.
//
//  Requires:
//  - USBPcap driver → https://desowin.org/usbpcap/
//  - Windows: setupapi.lib, ws2_32.lib, cfgmgr32.lib
//  - Run as Administrator
// ---------------------------------------------------------------------------

#ifndef WIND_USB_HPP
#define WIND_USB_HPP

// clang-format off
#include <windows.h>
// clang-format on

#include <cfgmgr32.h>
#include <setupapi.h>
#include <usb.h>
#include <usbioctl.h>
#include <usbiodef.h>
#include <winioctl.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <queue>
#include <string>
#include <thread>
#include <vector>

namespace WIND_USB {

// ---------------------------------------------------------------------------
//  §1  USBPcap IOCTL Defines
// ---------------------------------------------------------------------------

#define IOCTL_USBPCAP_SETUP_BUFFER \
	CTL_CODE(FILE_DEVICE_UNKNOWN, 0x800, METHOD_BUFFERED, FILE_READ_ACCESS)

#define IOCTL_USBPCAP_START_FILTERING \
	CTL_CODE(FILE_DEVICE_UNKNOWN, 0x801, METHOD_BUFFERED, FILE_READ_ACCESS | FILE_WRITE_ACCESS)

#define IOCTL_USBPCAP_SET_SNAPLEN_SIZE \
	CTL_CODE(FILE_DEVICE_UNKNOWN, 0x804, METHOD_BUFFERED, FILE_READ_ACCESS)

// ---------------------------------------------------------------------------
//  §2  Data Structure Definitions
// ---------------------------------------------------------------------------

#pragma pack(push, 1)

struct USBPCapAddressFilter {
	uint32_t addresses[4];
	BOOLEAN filterAll;
};

struct pcap_global_hdr {
	uint32_t magic_number;
	uint16_t version_major;
	uint16_t version_minor;
	int32_t thiszone;
	uint32_t sigfigs;
	uint32_t snaplen;
	uint32_t network;
};

struct pcap_rec_hdr {
	uint32_t ts_sec;
	uint32_t ts_usec;
	uint32_t incl_len;
	uint32_t orig_len;
};

struct USBPCAP_BUFFER_PACKET_HEADER {
	uint16_t headerLen;
	uint64_t irpId;
	uint32_t status;
	uint16_t function;
	uint8_t info;
	uint16_t bus;
	uint16_t device;
	uint8_t endpoint;
	uint8_t transfer;
	uint32_t dataLength;
};

struct USBPCAP_BUFFER_CONTROL_HEADER {
	USBPCAP_BUFFER_PACKET_HEADER base;
	uint8_t stage;
};

struct USB_SETUP_PACKET {
	uint8_t bmRequestType;
	uint8_t bRequest;
	uint16_t wValue;
	uint16_t wIndex;
	uint16_t wLength;
};

#pragma pack(pop)

// ---------------------------------------------------------------------------
//  §3  USB Status Codes
// ---------------------------------------------------------------------------

namespace USBD {
constexpr uint32_t SUCCESS	 = 0x00000000;
constexpr uint32_t STALL_PID = 0xC0000004;
constexpr uint32_t CANCELLED = 0x00010000;
constexpr uint32_t TIMEOUT	 = 0xC0006000;
}  // namespace USBD

// ---------------------------------------------------------------------------
//  §4  Enumerations
// ---------------------------------------------------------------------------

enum class USBTransferType : uint8_t {
	Isochronous = 0,
	Interrupt	= 1,
	Control		= 2,
	Bulk		= 3
};

enum class USBDirection { Down,
						  Up };

enum class USBControlStage : uint8_t {
	Setup	 = 0,
	Data	 = 1,
	Status	 = 2,
	Complete = 3
};

// ---------------------------------------------------------------------------
//  §5  USB Packet Structure
// ---------------------------------------------------------------------------

struct USBPacket {
	std::chrono::system_clock::time_point timestamp;
	USBDirection direction		 = USBDirection::Down;
	USBTransferType transferType = USBTransferType::Bulk;
	uint16_t deviceAddress		 = 0;
	uint8_t endpoint			 = 0;
	bool endpointIn				 = false;
	USBControlStage controlStage = USBControlStage::Setup;
	bool isSetup				 = false;
	USB_SETUP_PACKET setup		 = {};
	uint32_t usbd_status		 = 0;
	bool isSuccess				 = false;
	bool isACK					 = false;
	bool isNAK					 = false;
	bool isSTALL				 = false;
	bool isHandshake			 = false;
	std::vector<uint8_t> payload;
	USBPCAP_BUFFER_PACKET_HEADER rawHeader = {};
};

// ---------------------------------------------------------------------------
//  §6  USB Device Structure
// ---------------------------------------------------------------------------

struct USBDevice {
	std::string instanceId;
	std::string friendlyName;
	std::string description;
	std::string manufacturer;
	std::string hardwareId;
	uint16_t vendorId  = 0;
	uint16_t productId = 0;
	uint16_t address   = 0;			 // real USB bDeviceAddress — matches USBPcap Dev=
	uint8_t miNumber   = 0xFF;		 // Multiple Interface number (from HW-ID MI_XX), 0xFF = not applicable
	std::vector<uint8_t> endpoints;	 // Endpoints used by this interface

	std::string vidPidString() const;
	std::string vidPidMiString() const;
	std::string endpointListString() const;
};

// ---------------------------------------------------------------------------
//  §7  Filter Structure
// ---------------------------------------------------------------------------

struct USBFilter {
	bool showUpstream			 = true;
	bool showDownstream			 = true;
	bool showACK				 = true;
	bool showSTALL				 = true;
	bool showNAK				 = true;
	bool showHandshake			 = true;
	bool showControl			 = true;
	bool showBulk				 = true;
	bool showInterrupt			 = true;
	bool showIsochronous		 = true;
	uint16_t filterDeviceAddress = 0;	  // 0   = no filter
	uint8_t filterEndpoint		 = 0xFF;  // 0xFF = no filter
};

// ---------------------------------------------------------------------------
//  §8  Callback Type Definition
// ---------------------------------------------------------------------------

using PacketCallback = std::function<void(const USBPacket&)>;

// ---------------------------------------------------------------------------
//  §9  USBCapture Main Class (Singleton)
// ---------------------------------------------------------------------------

class USBCapture {
   public:
	static USBCapture& instance();
	USBCapture(const USBCapture&)			 = delete;
	USBCapture& operator=(const USBCapture&) = delete;

	// Device enumeration
	std::vector<USBDevice> list_devices() const;
	std::vector<std::string> list_capture_interfaces() const;

	// Capture control
	// autoThread=true: automatically spawn producer/consumer threads
	// autoThread=false: prepare capture but don't start threads (call producer_loop/consumer_loop manually)
	bool start_capture(const std::string& iface, PacketCallback cb, bool autoThread = true);
	void stop_capture();
	bool is_running() const { return m_running.load(); }

	// Manual threading support - call these from your own threads
	// Only used when autoThread=false in start_capture()
	void producer_loop(const std::string& iface);
	void consumer_loop();

	// Filtering
	void set_filter(const USBFilter& f);
	USBFilter get_filter() const;
	void show_upstream(bool v);
	void show_downstream(bool v);
	void show_ack(bool v);
	void show_stall(bool v);
	void show_handshake(bool v);
	void filter_by_device(uint16_t address);
	void filter_by_endpoint(uint8_t endpoint);

   private:
	USBCapture() = default;
	~USBCapture();

	struct RawPacket {
		uint32_t ts_sec	 = 0;
		uint32_t ts_usec = 0;
		std::vector<uint8_t> data;
	};

	static USBPacket parse_packet(const RawPacket& rp);
	bool passes_filter(const USBPacket& pkt) const;

	static bool parse_vid_pid(const std::string& hwId, uint16_t& vid, uint16_t& pid);
	static std::string spdrp_str(HDEVINFO hdi, SP_DEVINFO_DATA& did, DWORD prop);
	static uint16_t real_usb_address(DEVINST devInst, DWORD portNumber);

	HANDLE m_handle = INVALID_HANDLE_VALUE;
	std::atomic<bool> m_running{false};
	std::thread m_producer;
	std::thread m_consumer;

	std::queue<RawPacket> m_queue;
	mutable std::mutex m_queueMtx;
	std::condition_variable m_cv;

	PacketCallback m_callback;
	mutable std::mutex m_filterMtx;
	USBFilter m_filter;
};

}  // namespace WIND_USB

#endif	// WIND_USB_HPP
