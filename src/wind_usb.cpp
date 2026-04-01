// ---------------------------------------------------------------------------
//  wind_usb.cpp - Implementation of Windows USB Capture Library
// ---------------------------------------------------------------------------

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <sstream>

#include "wind_usb.hpp"

namespace WIND_USB {

// ---------------------------------------------------------------------------
//  Helper functions for address filtering
// ---------------------------------------------------------------------------

inline bool get_address_range_and_index(uint8_t address, uint8_t& range, uint8_t& index) {
	if (address > 127) return false;
	range = address / 32;
	index = address % 32;
	return true;
}

inline bool set_device_filtered(USBPCapAddressFilter& filter, uint8_t address) {
	uint8_t range, index;
	if (!get_address_range_and_index(address, range, index)) return false;
	filter.addresses[range] |= (1u << index);
	return true;
}

// ---------------------------------------------------------------------------
//  USB Endpoint Detection
// ---------------------------------------------------------------------------

void query_endpoints_from_descriptor(DEVINST devInst, uint8_t miNumber, std::vector<uint8_t>& endpoints) {
	endpoints.clear();

	DEVINST parent = 0;
	if (CM_Get_Parent(&parent, devInst, 0) != CR_SUCCESS) return;

	char parentId[512] = {};
	if (CM_Get_Device_IDA(parent, parentId, sizeof(parentId), 0) != CR_SUCCESS) return;

	GUID hubGuid	 = GUID_DEVINTERFACE_USB_HUB;
	HDEVINFO hubInfo = SetupDiGetClassDevsA(&hubGuid, nullptr, nullptr,
											DIGCF_DEVICEINTERFACE | DIGCF_PRESENT);
	if (hubInfo == INVALID_HANDLE_VALUE) return;

	SP_DEVICE_INTERFACE_DATA ifData = {};
	ifData.cbSize					= sizeof(ifData);

	for (DWORD i = 0; SetupDiEnumDeviceInterfaces(hubInfo, nullptr, &hubGuid, i, &ifData); ++i) {
		SP_DEVINFO_DATA hubDid = {};
		hubDid.cbSize		   = sizeof(hubDid);

		DWORD needed = 0;
		SetupDiGetDeviceInterfaceDetailA(hubInfo, &ifData, nullptr, 0, &needed, &hubDid);

		char hubInstId[512] = {};
		if (!SetupDiGetDeviceInstanceIdA(hubInfo, &hubDid, hubInstId, sizeof(hubInstId), nullptr))
			continue;
		if (_stricmp(hubInstId, parentId) != 0) continue;

		auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_A*>(malloc(needed));
		if (!detail) break;
		detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_A);

		if (!SetupDiGetDeviceInterfaceDetailA(hubInfo, &ifData, detail, needed, nullptr, nullptr)) {
			free(detail);
			continue;
		}

		HANDLE hHub = CreateFileA(detail->DevicePath,
								  GENERIC_WRITE,
								  FILE_SHARE_WRITE | FILE_SHARE_READ,
								  nullptr, OPEN_EXISTING, 0, nullptr);
		free(detail);

		if (hHub == INVALID_HANDLE_VALUE) continue;

		DWORD portNum  = 0;
		DWORD propType = 0;
		ULONG bufLen   = sizeof(portNum);
		if (CM_Get_DevNode_Registry_PropertyA(devInst, CM_DRP_ADDRESS,
											  &propType, &portNum,
											  &bufLen, 0) == CR_SUCCESS &&
			portNum != 0) {
			uint8_t descBuf[4096] = {};
			struct {
				ULONG ConnectionIndex;
				USB_DESCRIPTOR_REQUEST desc_req;
			} input							   = {};
			input.ConnectionIndex			   = portNum;
			input.desc_req.SetupPacket.wValue  = (USB_CONFIGURATION_DESCRIPTOR_TYPE << 8) | 0;
			input.desc_req.SetupPacket.wIndex  = 0;
			input.desc_req.SetupPacket.wLength = sizeof(descBuf);

			DWORD ret = 0;
			if (DeviceIoControl(hHub,
								IOCTL_USB_GET_DESCRIPTOR_FROM_NODE_CONNECTION,
								&input, sizeof(input),
								descBuf, sizeof(descBuf),
								&ret, nullptr)) {
				size_t offset		   = 0;
				bool inTargetInterface = false;

				while (offset + 2 <= ret) {
					uint8_t len	 = descBuf[offset];
					uint8_t type = descBuf[offset + 1];

					if (len == 0 || len > 255) break;
					if (offset + len > ret) break;

					if (type == USB_INTERFACE_DESCRIPTOR_TYPE && offset + 4 <= ret) {
						uint8_t ifNum = descBuf[offset + 2];

						if (ifNum == miNumber) {
							inTargetInterface = true;
						} else if (inTargetInterface) {
							break;
						}
					} else if (type == USB_ENDPOINT_DESCRIPTOR_TYPE && inTargetInterface && offset + 3 <= ret) {
						uint8_t epAddr = descBuf[offset + 2];
						uint8_t epNum  = epAddr & 0x0F;

						if (std::find(endpoints.begin(), endpoints.end(), epNum) ==
							endpoints.end()) {
							endpoints.push_back(epNum);
						}
					}

					offset += len;
				}
			}
		}

		CloseHandle(hHub);
		break;
	}

	SetupDiDestroyDeviceInfoList(hubInfo);
}

uint8_t parse_mi_number(const std::string& hwId) {
	auto pos = hwId.find("MI_");
	if (pos == std::string::npos) return 0xFF;
	pos += 3;
	try {
		if (pos + 2 <= hwId.length()) {
			return static_cast<uint8_t>(std::stoul(hwId.substr(pos, 2), nullptr, 16));
		}
	} catch (...) {
	}
	return 0xFF;
}

// ---------------------------------------------------------------------------
//  USBDevice member implementations
// ---------------------------------------------------------------------------

std::string USBDevice::vidPidString() const {
	char buf[20];
	snprintf(buf, sizeof(buf), "VID_%04X&PID_%04X", vendorId, productId);
	return buf;
}

std::string USBDevice::vidPidMiString() const {
	char buf[30];
	snprintf(buf, sizeof(buf), "VID_%04X&PID_%04X&MI_%02X", vendorId, productId, miNumber);
	return buf;
}

std::string USBDevice::endpointListString() const {
	if (endpoints.empty()) return "EP: (detecting...)";
	std::vector<uint8_t> sortedEps = endpoints;
	std::sort(sortedEps.begin(), sortedEps.end());
	std::string result = "EP: ";
	for (size_t i = 0; i < sortedEps.size(); ++i) {
		if (i > 0) result += ", ";
		result += std::to_string((int)sortedEps[i]);
	}
	return result;
}

// ---------------------------------------------------------------------------
//  USBCapture Implementation - Singleton
// ---------------------------------------------------------------------------

USBCapture& USBCapture::instance() {
	static USBCapture inst;
	return inst;
}

USBCapture::~USBCapture() {
	stop_capture();
}

// ---------------------------------------------------------------------------
//  Helper: Get registry property as string
// ---------------------------------------------------------------------------

std::string USBCapture::spdrp_str(HDEVINFO hdi, SP_DEVINFO_DATA& did, DWORD prop) {
	char buf[512] = {};
	if (SetupDiGetDeviceRegistryPropertyA(hdi, &did, prop,
										  nullptr, reinterpret_cast<PBYTE>(buf),
										  sizeof(buf), nullptr))
		return {buf};
	return {};
}

// ---------------------------------------------------------------------------
//  Helper: Parse VID and PID from hardware ID
// ---------------------------------------------------------------------------

bool USBCapture::parse_vid_pid(const std::string& hwId, uint16_t& vid, uint16_t& pid) {
	auto find = [&](const std::string& key, uint16_t& out) -> bool {
		auto pos = hwId.find(key);
		if (pos == std::string::npos) return false;
		pos += key.size();
		try {
			out = static_cast<uint16_t>(std::stoul(hwId.substr(pos, 4), nullptr, 16));
		} catch (...) {
			return false;
		}
		return true;
	};
	return find("VID_", vid) && find("PID_", pid);
}

// ---------------------------------------------------------------------------
//  Get real USB address (bDeviceAddress)
//
//  SPDRP_ADDRESS = port number on the parent hub (not the USB address!)
//  bDeviceAddress = the 1-127 address assigned by the host controller
//                  — this is what USBPcap shows as Dev=
//
//  We open the parent hub and call IOCTL_USB_GET_NODE_CONNECTION_INFORMATION_EX
//  with the port number to read the real bDeviceAddress.
// ---------------------------------------------------------------------------

uint16_t USBCapture::real_usb_address(DEVINST devInst, DWORD portNumber) {
	// 1. Get parent device instance (the hub this device plugs into)
	DEVINST parent = 0;
	if (CM_Get_Parent(&parent, devInst, 0) != CR_SUCCESS)
		return 0;

	// 2. Get the parent's instance ID string
	char parentId[512] = {};
	if (CM_Get_Device_IDA(parent, parentId, sizeof(parentId), 0) != CR_SUCCESS)
		return 0;

	// 3. Enumerate all USB hub interfaces and match by instance ID
	GUID hubGuid	 = GUID_DEVINTERFACE_USB_HUB;
	HDEVINFO hubInfo = SetupDiGetClassDevsA(&hubGuid, nullptr, nullptr,
											DIGCF_DEVICEINTERFACE | DIGCF_PRESENT);
	if (hubInfo == INVALID_HANDLE_VALUE)
		return 0;

	uint16_t result					= 0;
	SP_DEVICE_INTERFACE_DATA ifData = {};
	ifData.cbSize					= sizeof(ifData);

	for (DWORD i = 0; SetupDiEnumDeviceInterfaces(hubInfo, nullptr, &hubGuid, i, &ifData); ++i) {
		SP_DEVINFO_DATA hubDid = {};
		hubDid.cbSize		   = sizeof(hubDid);

		// First call: get needed buffer size AND fill hubDid
		DWORD needed = 0;
		SetupDiGetDeviceInterfaceDetailA(hubInfo, &ifData, nullptr, 0, &needed, &hubDid);

		// Check if this hub's instance ID matches our parent
		char hubInstId[512] = {};
		if (!SetupDiGetDeviceInstanceIdA(hubInfo, &hubDid, hubInstId, sizeof(hubInstId), nullptr))
			continue;
		if (_stricmp(hubInstId, parentId) != 0)
			continue;

		// 4. Found the parent hub — retrieve its device path
		auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_A*>(malloc(needed));
		if (!detail) break;
		detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_A);

		if (SetupDiGetDeviceInterfaceDetailA(hubInfo, &ifData, detail, needed, nullptr, nullptr)) {
			// 5. Open hub and query connection info for this port number
			HANDLE hHub = CreateFileA(detail->DevicePath,
									  GENERIC_WRITE,
									  FILE_SHARE_WRITE | FILE_SHARE_READ,
									  nullptr, OPEN_EXISTING, 0, nullptr);
			if (hHub != INVALID_HANDLE_VALUE) {
				USB_NODE_CONNECTION_INFORMATION_EX connInfo = {};
				connInfo.ConnectionIndex					= portNumber;  // port on the hub
				DWORD returned								= 0;
				if (DeviceIoControl(hHub,
									IOCTL_USB_GET_NODE_CONNECTION_INFORMATION_EX,
									&connInfo, sizeof(connInfo),
									&connInfo, sizeof(connInfo),
									&returned, nullptr)) {
					// DeviceAddress is the real bDeviceAddress — matches USBPcap Dev=
					result = connInfo.DeviceAddress;
				}
				CloseHandle(hHub);
			}
		}
		free(detail);
		break;
	}

	SetupDiDestroyDeviceInfoList(hubInfo);
	return result;
}

// ---------------------------------------------------------------------------
//  Device enumeration
// ---------------------------------------------------------------------------

std::vector<USBDevice> USBCapture::list_devices() const {
	std::vector<USBDevice> devices;
	HDEVINFO hdi = SetupDiGetClassDevsA(nullptr, "USB", nullptr,
										DIGCF_ALLCLASSES | DIGCF_PRESENT);
	if (hdi == INVALID_HANDLE_VALUE) return devices;

	SP_DEVINFO_DATA did = {};
	did.cbSize			= sizeof(did);

	for (DWORD idx = 0; SetupDiEnumDeviceInfo(hdi, idx, &did); ++idx) {
		USBDevice dev;

		char id[512] = {};
		if (SetupDiGetDeviceInstanceIdA(hdi, &did, id, sizeof(id), nullptr))
			dev.instanceId = id;

		dev.friendlyName = spdrp_str(hdi, did, SPDRP_FRIENDLYNAME);
		dev.description	 = spdrp_str(hdi, did, SPDRP_DEVICEDESC);
		dev.manufacturer = spdrp_str(hdi, did, SPDRP_MFG);
		dev.hardwareId	 = spdrp_str(hdi, did, SPDRP_HARDWAREID);
		parse_vid_pid(dev.hardwareId, dev.vendorId, dev.productId);
		dev.miNumber = parse_mi_number(dev.hardwareId);

		// SPDRP_ADDRESS = port number on parent hub (not the USB device address).
		// Pass it to realUsbAddress() which queries the hub for the real Dev= value.
		DWORD portNum	  = 0;
		DWORD propType	  = 0;
		uint16_t realAddr = 0;

		if (SetupDiGetDeviceRegistryPropertyA(hdi, &did, SPDRP_ADDRESS,
											  &propType, reinterpret_cast<PBYTE>(&portNum), sizeof(portNum), nullptr) &&
			portNum != 0) {
			realAddr = real_usb_address(did.DevInst, portNum);
		}

		// If we couldn't get the address through SPDRP_ADDRESS, try walking up the device tree
		if (realAddr == 0) {
			DEVINST parent = 0;
			if (CM_Get_Parent(&parent, did.DevInst, 0) == CR_SUCCESS) {
				DWORD parentPort		 = 0;
				DWORD parentPropertyType = 0;
				ULONG parentBufferLen	 = sizeof(parentPort);
				if (CM_Get_DevNode_Registry_PropertyA(parent, CM_DRP_ADDRESS,
													  &parentPropertyType, &parentPort,
													  &parentBufferLen, 0) == CR_SUCCESS &&
					parentPort != 0) {
					realAddr = real_usb_address(parent, parentPort);
				}
				// If still no address, try using parent port as fallback
				if (realAddr == 0 && parentPort != 0) {
					realAddr = static_cast<uint16_t>(parentPort & 0xFF);
				}
			}
		}

		// Final fallback to port number if all else fails
		if (realAddr == 0 && portNum != 0) {
			realAddr = static_cast<uint16_t>(portNum & 0xFF);
		}

		dev.address = realAddr;

		// For composite devices, query endpoints via descriptor parsing
		if (dev.miNumber != 0xFF) {
			query_endpoints_from_descriptor(did.DevInst, dev.miNumber, dev.endpoints);
		}

		devices.push_back(std::move(dev));
	}
	SetupDiDestroyDeviceInfoList(hdi);
	return devices;
}

// ---------------------------------------------------------------------------
//  List available USBPcap capture interfaces
// ---------------------------------------------------------------------------

std::vector<std::string> USBCapture::list_capture_interfaces() const {
	std::vector<std::string> result;
	for (int i = 1; i <= 9; ++i) {
		std::string name = "\\\\.\\USBPcap" + std::to_string(i);
		HANDLE h		 = CreateFileA(name.c_str(), GENERIC_READ | GENERIC_WRITE,
									   0, nullptr, OPEN_EXISTING,
									   FILE_FLAG_OVERLAPPED, nullptr);
		if (h != INVALID_HANDLE_VALUE) {
			CloseHandle(h);
			result.push_back(name);
		}
	}
	return result;
}

// ---------------------------------------------------------------------------
//  Start capture
// ---------------------------------------------------------------------------

bool USBCapture::start_capture(const std::string& iface, PacketCallback cb, bool autoThread) {
	if (m_running.load()) {
		std::cerr << "[USBCapture] Already running.\n";
		return false;
	}
	if (!cb) {
		std::cerr << "[USBCapture] Null callback.\n";
		return false;
	}

	m_handle = CreateFileA(iface.c_str(),
						   GENERIC_READ | GENERIC_WRITE,
						   0, nullptr, OPEN_EXISTING, 0, nullptr);
	if (m_handle == INVALID_HANDLE_VALUE) {
		std::cerr << "[USBCapture] CreateFile failed: error=" << GetLastError()
				  << " (Run as Administrator?)\n";
		return false;
	}

	DWORD returned = 0;

	UINT32 snaplen = 65535;
	BOOL snapOk	   = DeviceIoControl(m_handle, IOCTL_USBPCAP_SET_SNAPLEN_SIZE,
									 &snaplen, sizeof(snaplen),
									 nullptr, 0, &returned, nullptr);
	DWORD errSnap  = GetLastError();
	if (!snapOk && errSnap != 0 && errSnap != ERROR_IO_PENDING) {
		std::cerr << "[USBCapture] Set Snaplen failed: error=" << errSnap << '\n';
		CloseHandle(m_handle);
		m_handle = INVALID_HANDLE_VALUE;
		return false;
	}

	UINT32 bufSize = 1048576;
	DeviceIoControl(m_handle, IOCTL_USBPCAP_SETUP_BUFFER,
					&bufSize, sizeof(bufSize),
					nullptr, 0, &returned, nullptr);

	USBPCapAddressFilter drvFilter = {};
	if (m_filter.filterDeviceAddress == 0) {
		drvFilter.filterAll = TRUE;
	} else {
		drvFilter.filterAll = FALSE;
		if (!set_device_filtered(drvFilter, static_cast<uint8_t>(m_filter.filterDeviceAddress))) {
			std::cerr << "[USBCapture] Invalid device address: " << m_filter.filterDeviceAddress << '\n';
			CloseHandle(m_handle);
			m_handle = INVALID_HANDLE_VALUE;
			return false;
		}
	}
	BOOL filtOk	  = DeviceIoControl(m_handle, IOCTL_USBPCAP_START_FILTERING,
									&drvFilter, sizeof(drvFilter),
									nullptr, 0, &returned, nullptr);
	DWORD errFilt = GetLastError();
	if (!filtOk && errFilt != 0 && errFilt != ERROR_IO_PENDING &&
		errFilt != ERROR_MORE_DATA && errFilt != 1) {
		std::cerr << "[USBCapture] Start Filtering failed: error=" << errFilt << '\n';
		CloseHandle(m_handle);
		m_handle = INVALID_HANDLE_VALUE;
		return false;
	}

	m_callback = std::move(cb);
	m_running.store(true);

	if (autoThread) {
		// Automatic threading: spawn producer and consumer threads
		m_producer = std::thread(&USBCapture::producer_loop, this, iface);
		m_consumer = std::thread(&USBCapture::consumer_loop, this);
		std::cout << "[USBCapture] Capture started on " << iface << " (auto-threaded)\n";
	} else {
		// Manual threading: caller is responsible for starting threads
		std::cout << "[USBCapture] Capture prepared on " << iface
				  << " (manual threading - call producer_loop() and consumer_loop())\n";
	}
	return true;
}

void USBCapture::stop_capture() {
	if (!m_running.load()) return;
	m_running.store(false);
	if (m_handle != INVALID_HANDLE_VALUE) {
		CancelIoEx(m_handle, nullptr);
		CloseHandle(m_handle);
		m_handle = INVALID_HANDLE_VALUE;
	}
	m_cv.notify_all();
	if (m_producer.joinable()) m_producer.join();
	if (m_consumer.joinable()) m_consumer.join();
	std::cout << "[USBCapture] Capture stopped.\n";
}

// ---------------------------------------------------------------------------
//  Producer thread - reads from device
// ---------------------------------------------------------------------------

void USBCapture::producer_loop(const std::string& /*iface*/) {
	auto readExact = [&](void* buf, DWORD needed) -> bool {
		DWORD total = 0;
		BYTE* ptr	= reinterpret_cast<BYTE*>(buf);
		while (total < needed) {
			if (!m_running.load()) return false;
			DWORD got = 0;
			if (!ReadFile(m_handle, ptr + total, needed - total, &got, nullptr)) {
				if (m_running.load())
					std::cerr << "[producer] ReadFile failed, error=" << GetLastError() << "\n";
				return false;
			}
			if (got == 0) {
				if (m_running.load())
					std::cerr << "[producer] ReadFile returned 0 bytes.\n";
				return false;
			}
			total += got;
		}
		return true;
	};

	// Read and validate the 24-byte pcap global header
	pcap_global_hdr ghdr = {};
	if (!readExact(&ghdr, sizeof(ghdr))) {
		if (m_running.load())
			std::cerr << "[producer] Failed to read global header.\n";
		m_running.store(false);
		m_cv.notify_all();
		return;
	}
	if (ghdr.magic_number != 0xa1b2c3d4 && ghdr.magic_number != 0xd4c3b2a1) {
		std::cerr << "[producer] Unexpected pcap magic: 0x"
				  << std::hex << ghdr.magic_number << std::dec << '\n';
		m_running.store(false);
		m_cv.notify_all();
		return;
	}
	bool swapped = (ghdr.magic_number == 0xd4c3b2a1);
	auto sw32	 = [&](uint32_t v) { return swapped ? _byteswap_ulong(v) : v; };

	while (m_running.load()) {
		pcap_rec_hdr rhdr = {};
		if (!readExact(&rhdr, sizeof(rhdr))) break;

		uint32_t incl_len = sw32(rhdr.incl_len);
		if (incl_len == 0 || incl_len > 131072) continue;

		RawPacket rp;
		rp.ts_sec  = sw32(rhdr.ts_sec);
		rp.ts_usec = sw32(rhdr.ts_usec);
		rp.data.resize(incl_len);
		if (!readExact(rp.data.data(), incl_len)) break;

		{
			std::lock_guard<std::mutex> lk(m_queueMtx);
			if (m_queue.size() >= 4096) m_queue.pop();
			m_queue.push(std::move(rp));
		}
		m_cv.notify_one();
	}

	m_running.store(false);
	m_cv.notify_all();
}

// ---------------------------------------------------------------------------
//  Consumer thread - processes packets
// ---------------------------------------------------------------------------

void USBCapture::consumer_loop() {
	while (true) {
		std::unique_lock<std::mutex> lk(m_queueMtx);
		m_cv.wait(lk, [this] { return !m_queue.empty() || !m_running.load(); });
		while (!m_queue.empty()) {
			RawPacket rp = std::move(m_queue.front());
			m_queue.pop();
			lk.unlock();
			USBPacket pkt = parse_packet(rp);
			if (passes_filter(pkt) && m_callback) m_callback(pkt);
			lk.lock();
		}
		if (!m_running.load() && m_queue.empty()) break;
	}
}

// ---------------------------------------------------------------------------
//  Parse packet from raw data
// ---------------------------------------------------------------------------

USBPacket USBCapture::parse_packet(const RawPacket& rp) {
	USBPacket pkt;
	const uint8_t* data = rp.data.data();
	size_t len			= rp.data.size();
	if (len < sizeof(USBPCAP_BUFFER_PACKET_HEADER)) return pkt;

	const auto* h = reinterpret_cast<const USBPCAP_BUFFER_PACKET_HEADER*>(data);
	pkt.rawHeader = *h;

	pkt.timestamp	  = std::chrono::system_clock::from_time_t(rp.ts_sec) +
						std::chrono::microseconds(rp.ts_usec);
	pkt.direction	  = (h->info & 0x01) ? USBDirection::Up : USBDirection::Down;
	pkt.transferType  = static_cast<USBTransferType>(h->transfer);
	pkt.endpoint	  = h->endpoint & 0x7F;
	pkt.endpointIn	  = (h->endpoint & 0x80) != 0;
	pkt.deviceAddress = h->device & 0xFF;
	pkt.isHandshake	  = pkt.isACK || pkt.isSTALL || pkt.isNAK;

	uint16_t hdrLen = (h->headerLen >= sizeof(USBPCAP_BUFFER_PACKET_HEADER))
						  ? h->headerLen
						  : static_cast<uint16_t>(sizeof(USBPCAP_BUFFER_PACKET_HEADER));
	if (hdrLen < len)
		pkt.payload.assign(data + hdrLen, data + len);

	if (h->transfer == 2 && len >= sizeof(USBPCAP_BUFFER_CONTROL_HEADER)) {
		const auto* ch	 = reinterpret_cast<const USBPCAP_BUFFER_CONTROL_HEADER*>(data);
		pkt.controlStage = static_cast<USBControlStage>(ch->stage);
		pkt.isSetup		 = (ch->stage == 0);
		if (pkt.isSetup && pkt.payload.size() >= sizeof(USB_SETUP_PACKET))
			std::memcpy(&pkt.setup, pkt.payload.data(), sizeof(USB_SETUP_PACKET));
	}
	return pkt;
}

// ---------------------------------------------------------------------------
//  Filter packets
// ---------------------------------------------------------------------------

bool USBCapture::passes_filter(const USBPacket& pkt) const {
	std::lock_guard<std::mutex> lk(m_filterMtx);
	if (pkt.direction == USBDirection::Up && !m_filter.showUpstream) return false;
	if (pkt.direction == USBDirection::Down && !m_filter.showDownstream) return false;
	switch (pkt.transferType) {
		case USBTransferType::Control:
			if (!m_filter.showControl) return false;
			break;
		case USBTransferType::Bulk:
			if (!m_filter.showBulk) return false;
			break;
		case USBTransferType::Interrupt:
			if (!m_filter.showInterrupt) return false;
			break;
		case USBTransferType::Isochronous:
			if (!m_filter.showIsochronous) return false;
			break;
	}
	if (pkt.isACK && !m_filter.showACK) return false;
	if (pkt.isSTALL && !m_filter.showSTALL) return false;
	if (pkt.isNAK && !m_filter.showNAK) return false;
	if (pkt.isHandshake && !m_filter.showHandshake) return false;
	if (m_filter.filterDeviceAddress != 0 &&
		pkt.deviceAddress != m_filter.filterDeviceAddress) return false;
	if (m_filter.filterEndpoint != 0xFF &&
		pkt.endpoint != m_filter.filterEndpoint) return false;
	return true;
}

void USBCapture::set_filter(const USBFilter& f) {
	std::lock_guard<std::mutex> lk(m_filterMtx);
	m_filter = f;
}

USBFilter USBCapture::get_filter() const {
	std::lock_guard<std::mutex> lk(m_filterMtx);
	return m_filter;
}

#define FILTER_SET(field, value)                     \
	{                                                \
		std::lock_guard<std::mutex> lk(m_filterMtx); \
		m_filter.field = value;                      \
	}

void USBCapture::show_upstream(bool v) { FILTER_SET(showUpstream, v) }
void USBCapture::show_downstream(bool v) { FILTER_SET(showDownstream, v) }
void USBCapture::show_ack(bool v) { FILTER_SET(showACK, v) }
void USBCapture::show_stall(bool v) { FILTER_SET(showSTALL, v) }
void USBCapture::show_handshake(bool v) {
	std::lock_guard<std::mutex> lk(m_filterMtx);
	m_filter.showHandshake = m_filter.showACK =
		m_filter.showSTALL = m_filter.showNAK = v;
}
void USBCapture::filter_by_device(uint16_t a) { FILTER_SET(filterDeviceAddress, a) }
void USBCapture::filter_by_endpoint(uint8_t ep) { FILTER_SET(filterEndpoint, ep) }

#undef FILTER_SET

}  // namespace WIND_USB
