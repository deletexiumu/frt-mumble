// Copyright The Mumble Developers. All rights reserved.
// Use of this source code is governed by a BSD-style license
// that can be found in the LICENSE file at the root of the
// Mumble source tree or at <https://www.mumble.info/LICENSE>.

// For detailed info about RAWKEYBOARD handling:
// https://blog.molecular-matters.com/2011/09/05/properly-handling-keyboard-input

#include "GlobalShortcut_win.h"

#include "Global.h"

#include "win.h"

#include <algorithm>
#include <iomanip>
#include <limits>
#include <mutex>
#include <sstream>

#include <QUuid>

extern "C" {
// clang-format off
// Do NOT change the order of the includes below or compile errors will occur!
#include <hidsdi.h>
#include <hidpi.h>
// clang-format on
}

#include <utf8/checked.h>

// From os_win.cpp
extern HWND mumble_mw_hwnd;

struct InputHid {
	uint32_t button = 0;
	std::string deviceName;
	std::string devicePrefix;

	friend QDataStream &operator<<(QDataStream &stream, const InputHid &output) {
		stream << static_cast< quint32 >(output.button);
		stream << QString::fromStdString(output.deviceName);
		stream << QString::fromStdString(output.devicePrefix);

		return stream;
	}

	friend QDataStream &operator>>(QDataStream &stream, InputHid &input) {
		quint32 button;
		QString deviceName;
		QString devicePrefix;

		stream >> button;
		stream >> deviceName;
		stream >> devicePrefix;

		input.button       = static_cast< uint32_t >(button);
		input.deviceName   = deviceName.toStdString();
		input.devicePrefix = devicePrefix.toStdString();

		return stream;
	}

	bool operator==(const InputHid &rhs) const {
		return this->button == rhs.button && this->deviceName == rhs.deviceName
			   && this->devicePrefix == rhs.devicePrefix;
	}

	bool operator<(const InputHid &rhs) const {
		return this->button < rhs.button && this->deviceName < rhs.deviceName && this->devicePrefix < rhs.devicePrefix;
	}
};
Q_DECLARE_METATYPE(InputHid)

struct InputKeyboard {
	bool e0;
	uint16_t code;

	friend QDataStream &operator<<(QDataStream &stream, const InputKeyboard &output) {
		stream << output.e0;
		stream << static_cast< quint16 >(output.code);

		return stream;
	}

	friend QDataStream &operator>>(QDataStream &stream, InputKeyboard &input) {
		quint16 code;

		stream >> input.e0;
		stream >> code;

		input.code = static_cast< uint16_t >(code);

		return stream;
	}

	bool operator==(const InputKeyboard &rhs) const { return this->e0 == rhs.e0 && this->code == rhs.code; }

	bool operator<(const InputKeyboard &rhs) const { return this->e0 < rhs.e0 && this->code < rhs.code; }
};
Q_DECLARE_METATYPE(InputKeyboard)

enum class InputMouse { Left = 1, Right, Middle, Side_1, Side_2 };
Q_DECLARE_METATYPE(InputMouse)

GlobalShortcutEngine *GlobalShortcutEngine::platformInit() {
	return new GlobalShortcutWin();
}

void GlobalShortcutWin::registerMetaTypes() {
	static bool registered = false;

	// Only register the MetaTypes once.
	if (!registered) {
		registered = true;

		qRegisterMetaType< InputHid >();
		qRegisterMetaType< InputKeyboard >();
		qRegisterMetaType< InputMouse >();
	}
}

QList< Shortcut > GlobalShortcutWin::migrateSettings(const QList< Shortcut > &oldShortcuts) {
	constexpr QUuid KEYBOARD_UUID(0x6F1D2B61, 0xD5A0, 0x11CF, 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00);
	constexpr QUuid MOUSE_UUID(0x6F1D2B60, 0xD5A0, 0x11CF, 0xBF, 0xC7, 0x44, 0x45, 0x53, 0x54, 0x00, 0x00);

	QList< Shortcut > newShortcuts;

	for (Shortcut shortcut : oldShortcuts) {
		bool ok = true;

		for (QVariant &button : shortcut.qlButtons) {
			if (!button.isValid()) {
				// This happens when the user runs a version that uses
				// the old format after the migration is performed.
				ok = false;
				break;
			}

			if (button.userType() == qMetaTypeId< InputHid >() || button.userType() == qMetaTypeId< InputKeyboard >()
				|| button.userType() == qMetaTypeId< InputMouse >()) {
				// Already in the new format.
				continue;
			}

			const QVariantList entries = button.toList();
			if (entries.size() < 2) {
				ok = false;
				break;
			}

			auto value = entries.at(0).toUInt(&ok);
			if (!ok) {
				break;
			}

			const auto uuid = entries.at(1).toUuid();
			if (uuid == KEYBOARD_UUID) {
				InputKeyboard input;
				input.code = (value & ~0x8000U) >> 8;
				input.e0   = value & 0x8000U;

				// With DirectInput the extended bit is:
				// - Set for the Pause key.
				// - Unset for the Numlock key.
				// With raw input it's the opposite.
				if (input.code == 0x45) {
					input.e0 = !input.e0;
				}

				button = QVariant::fromValue(input);
			} else if (uuid == MOUSE_UUID) {
				value >>= 8;
				if (value < 3 || value > 7) {
					ok = false;
					break;
				}

				button = QVariant::fromValue(static_cast< InputMouse >(value - 2));
			} else {
				ok = false;
				break;
			}
		}

		if (ok) {
			newShortcuts << shortcut;
		}
	}

	return newShortcuts;
}

GlobalShortcutWin::GlobalShortcutWin() : m_msgQueue(GlobalShortcutWin::QUEUE_CAPACITY) {
	// Register the MetaTypes if they have not already been registered (e.g in Settings)
	registerMetaTypes();

	start();
}

GlobalShortcutWin::~GlobalShortcutWin() {
	requestInterruption();
	wakeUp();
	wait();
}

void GlobalShortcutWin::wakeUp() {
	{
		// Once the thread holds the mutex, it either sees what changed or is waiting already
		std::lock_guard< std::mutex > lock(m_wakeUpMutex);
	}
	m_condVar.notify_all();
}

void GlobalShortcutWin::run() {
	// Wait for MainWindow's constructor to finish, so that we can get the window's handle.
	while (!mumble_mw_hwnd) {
		yieldCurrentThread();
	}

	constexpr uint8_t NRID   = 5;
	RAWINPUTDEVICE rid[NRID] = {};

	rid[0].usUsagePage = HID_USAGE_PAGE_GENERIC;
	rid[0].usUsage     = HID_USAGE_GENERIC_MOUSE;
	rid[0].dwFlags     = RIDEV_INPUTSINK;
	rid[0].hwndTarget  = mumble_mw_hwnd;

	rid[1].usUsagePage = HID_USAGE_PAGE_GENERIC;
	rid[1].usUsage     = HID_USAGE_GENERIC_JOYSTICK;
	rid[1].dwFlags     = RIDEV_INPUTSINK | RIDEV_DEVNOTIFY;
	rid[1].hwndTarget  = mumble_mw_hwnd;

	rid[2].usUsagePage = HID_USAGE_PAGE_GENERIC;
	rid[2].usUsage     = HID_USAGE_GENERIC_GAMEPAD;
	rid[2].dwFlags     = RIDEV_INPUTSINK | RIDEV_DEVNOTIFY;
	rid[2].hwndTarget  = mumble_mw_hwnd;

	rid[3].usUsagePage = HID_USAGE_PAGE_GENERIC;
	rid[3].usUsage     = HID_USAGE_GENERIC_KEYBOARD;
	rid[3].dwFlags     = RIDEV_INPUTSINK | RIDEV_DEVNOTIFY;
	rid[3].hwndTarget  = mumble_mw_hwnd;

	rid[4].usUsagePage = HID_USAGE_PAGE_GENERIC;
	rid[4].usUsage     = HID_USAGE_GENERIC_MULTI_AXIS_CONTROLLER;
	rid[4].dwFlags     = RIDEV_INPUTSINK | RIDEV_DEVNOTIFY;
	rid[4].hwndTarget  = mumble_mw_hwnd;

	if (!RegisterRawInputDevices(rid, NRID, sizeof(RAWINPUTDEVICE))) {
		qWarning("GlobalShortcutWindows: RegisterRawInputDevices() failed with error %u!", GetLastError());
	}

	std::unique_lock< std::mutex > lock(m_wakeUpMutex);

	do {
		// Without checking first, a wake-up that happened while the previous messages were processed would be lost
		m_condVar.wait(lock, [this]() { return m_msgQueue.peek() || isInterruptionRequested(); });
		lock.unlock();

		if (bNeedRemap) {
			remap();
		}

		while (const std::unique_ptr< MsgRaw > *item = m_msgQueue.peek()) {
			const std::unique_ptr< MsgRaw > &msg = *item;

			switch (msg->type()) {
				case MsgRaw::Hid:
					processMsgHid(static_cast< MsgHid & >(*msg));
					break;
				case MsgRaw::Keyboard:
					processMsgKeyboard(static_cast< MsgKeyboard & >(*msg));
					break;
				case MsgRaw::Mouse:
					processMsgMouse(static_cast< MsgMouse & >(*msg));
					break;
			}

			m_msgQueue.pop();
		}

		lock.lock();
	} while (!isInterruptionRequested());
}

bool GlobalShortcutWin::isRateLimited(HANDLE device) {
	if (m_throttleThreshold[device] > 0) {
		m_throttleCounter[device]++;

		if (m_throttleCounter[device] < m_throttleThreshold[device]) {
			// Only let every throttleThreshold-th event through
			return true;
		}

		m_throttleCounter[device] = 0;

		if (m_msgQueue.size_approx() < GlobalShortcutWin::QUEUE_CAPACITY / 2) {
			// Queue is half empty, relax threshold
			m_throttleThreshold[device]--;
			if (m_throttleThreshold[device] == 0) {
				qInfo() << "GlobalShortcutWin: Throttle threshold disabled for device " << device;
			}
		}
	}

	return false;
}

void GlobalShortcutWin::tryPlaceEvent(HANDLE device, bool rawhid, std::unique_ptr< MsgRaw > &&event) {
	const bool enqueued = m_msgQueue.try_emplace(std::move(event));
	if (!enqueued) {
		qWarning() << "GlobalShortcutWin: Failed to enqueue input event - queue full?";

		if (rawhid) {
			// Cap m_throttle at 8192 to prevent excessive event dropping while still protecting the queue
			// 8192 = 2^13 feels like a good upper limit
			m_throttleThreshold[device] = std::min(static_cast< unsigned int >(8192), m_throttleThreshold[device] + 1);
			if (m_throttleThreshold[device] == 1) {
				qInfo() << "GlobalShortcutWin: Throttle threshold enabled for device " << device;
			}

			qInfo() << "GlobalShortcutWin: New throttle threshold for device " << device << " is "
					<< m_throttleThreshold[device];
		}
	}
}

void GlobalShortcutWin::injectRawInputMessage(HRAWINPUT handle) {
	UINT size = 0;
	if (GetRawInputData(handle, RID_INPUT, nullptr, &size, sizeof(RAWINPUTHEADER)) != 0) {
		return;
	}

	auto buffer = std::make_unique< uint8_t[] >(size);
	if (GetRawInputData(handle, RID_INPUT, buffer.get(), &size, sizeof(RAWINPUTHEADER)) <= 0) {
		return;
	}

	auto input = reinterpret_cast< const PRAWINPUT >(buffer.get());
	switch (input->header.dwType) {
		case RIM_TYPEMOUSE: {
			const RAWMOUSE &mouse = input->data.mouse;
			tryPlaceEvent(input->header.hDevice, false, std::make_unique< MsgMouse >(mouse.usButtonFlags));
			break;
		}
		case RIM_TYPEKEYBOARD: {
			const RAWKEYBOARD &keyboard = input->data.keyboard;
			if (keyboard.MakeCode == KEYBOARD_OVERRUN_MAKE_CODE) {
				// Invalid or unrecognizable combination of keys is pressed or
				// the number of keys pressed exceeds the limit for this keyboard.
				return;
			}

			if (keyboard.VKey == 0xFF) {
				// Discard "fake keys" which are part of an escaped sequence.
				return;
			}

			tryPlaceEvent(input->header.hDevice, false,
						  std::make_unique< MsgKeyboard >(keyboard.Flags, keyboard.MakeCode, keyboard.VKey));
			break;
		}
		case RIM_TYPEHID: {
			const RAWHID &hid = input->data.hid;
			MsgHid::RawReports reports(hid.bRawData, hid.dwSizeHid * hid.dwCount);

			if (reports.empty()) {
				break;
			}

			// We have had the problem that certain analog input devices (joysticks, wheels) would
			// overwhelm our input event queue with messages and freeze Mumble as a whole. Therefore
			// we have to implement rate-limiting for analog input events, while keyboard and mouse
			// inputs are fine. See: https://github.com/mumble-voip/mumble/issues/6696
			if (isRateLimited(input->header.hDevice)) {
				break;
			}

			tryPlaceEvent(input->header.hDevice, true,
						  std::make_unique< MsgHid >(input->header.hDevice, reports, hid.dwSizeHid));
			break;
		}
		default:
			return;
	}

	wakeUp();
}

void GlobalShortcutWin::processMsgHid(MsgHid &msg) {
	std::vector< bool > buttons;
	std::string deviceName;
	std::string devicePrefix;
	{
		// deviceRemoved() changes the devices on the main thread
		std::lock_guard< std::mutex > lock(m_devicesMutex);
		if (!updateButtons(msg, buttons, deviceName, devicePrefix)) {
			return;
		}
	}

	for (uint32_t i = 0; i < buttons.size(); ++i) {
		InputHid input;
		input.button       = i;
		input.deviceName   = deviceName;
		input.devicePrefix = devicePrefix;

		handleButton(QVariant::fromValue(input), buttons[i]);
	}
}

bool GlobalShortcutWin::updateButtons(MsgHid &msg, std::vector< bool > &buttons, std::string &deviceName,
									  std::string &devicePrefix) {
	auto iter = m_devices.find(msg.deviceHandle);
	if (iter == m_devices.end()) {
		iter = addDevice(msg.deviceHandle);
		if (iter == m_devices.cend()) {
			return false;
		}
	}

	auto &device = (*iter).second;
	if (device.buttons.empty()) {
		return false;
	}

	auto data = reinterpret_cast< PHIDP_PREPARSED_DATA >(&device.data[0]);

	ULONG nUsages = static_cast< ULONG >(device.buttons.size());
	std::vector< USAGE > usages(nUsages);
	if (HidP_GetUsages(HidP_Input, HID_USAGE_PAGE_BUTTON, 0, &usages[0], &nUsages, data, &msg.reports[0],
					   msg.reportSize)
		!= HIDP_STATUS_SUCCESS) {
		return false;
	}

	device.buttons.assign(device.buttons.size(), false);
	for (ULONG i = 0; i < nUsages; ++i) {
		if (usages[i] >= device.usageRange.first && usages[i] <= device.usageRange.second) {
			device.buttons[usages[i] - device.usageRange.first] = true;
		}
	}

	buttons      = device.buttons;
	deviceName   = device.name;
	devicePrefix = device.prefix;
	return true;
}

void GlobalShortcutWin::processMsgKeyboard(MsgKeyboard &msg) {
	if (msg.virtualKey == VK_NUMLOCK) {
		// Keys like “Pause / Break” and “Numlock” act strangely,
		// sometimes like they are not even the same physical key.
		// They use the so called escaped sequences, which we have to decipher.
		msg.scanCode = MapVirtualKey(msg.virtualKey, MAPVK_VK_TO_VSC) | 0x100;
	}

	// E0 and E1 are escape sequences used for certain special keys, such as PRINT and PAUSE/BREAK.
	// See https://www.win.tue.nl/~aeb/linux/kbd/scancodes-1.html.
	if (msg.flags & RI_KEY_E1) {
		// For escaped sequences, turn the virtual key into the correct scan code using MapVirtualKey().
		// MapVirtualKey() is unable to map VK_PAUSE (this is a known bug), hence we map that by hand.
		msg.scanCode = msg.virtualKey != VK_PAUSE ? MapVirtualKey(msg.virtualKey, MAPVK_VK_TO_VSC) : 0x45;
	}

	InputKeyboard input = {};
	input.code          = msg.scanCode;
	input.e0            = msg.flags & RI_KEY_E0;

	handleButton(QVariant::fromValue(input), !(msg.flags & RI_KEY_BREAK));
}

void GlobalShortcutWin::processMsgMouse(const MsgMouse &msg) {
	// Multiple mouse transitions can be contained in a single message.
	// See https://docs.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-rawmouse.
	if (msg.buttonFlags & RI_MOUSE_BUTTON_1_DOWN) {
		handleButton(QVariant::fromValue(InputMouse::Left), true);
	}

	if (msg.buttonFlags & RI_MOUSE_BUTTON_1_UP) {
		handleButton(QVariant::fromValue(InputMouse::Left), false);
	}

	if (msg.buttonFlags & RI_MOUSE_BUTTON_2_DOWN) {
		handleButton(QVariant::fromValue(InputMouse::Right), true);
	}

	if (msg.buttonFlags & RI_MOUSE_BUTTON_2_UP) {
		handleButton(QVariant::fromValue(InputMouse::Right), false);
	}

	if (msg.buttonFlags & RI_MOUSE_BUTTON_3_DOWN) {
		handleButton(QVariant::fromValue(InputMouse::Middle), true);
	}

	if (msg.buttonFlags & RI_MOUSE_BUTTON_3_UP) {
		handleButton(QVariant::fromValue(InputMouse::Middle), false);
	}

	if (msg.buttonFlags & RI_MOUSE_BUTTON_4_DOWN) {
		handleButton(QVariant::fromValue(InputMouse::Side_1), true);
	}

	if (msg.buttonFlags & RI_MOUSE_BUTTON_4_UP) {
		handleButton(QVariant::fromValue(InputMouse::Side_1), false);
	}

	if (msg.buttonFlags & RI_MOUSE_BUTTON_5_DOWN) {
		handleButton(QVariant::fromValue(InputMouse::Side_2), true);
	}

	if (msg.buttonFlags & RI_MOUSE_BUTTON_5_UP) {
		handleButton(QVariant::fromValue(InputMouse::Side_2), false);
	}
}

GlobalShortcutWin::DeviceMap::iterator GlobalShortcutWin::addDevice(const HANDLE deviceHandle) {
	RID_DEVICE_INFO deviceInfo = {};
	UINT size                  = sizeof(deviceInfo);
	if (GetRawInputDeviceInfo(deviceHandle, RIDI_DEVICEINFO, &deviceInfo, &size) <= 0) {
		return m_devices.end();
	}

	Device device;

	// E.g. "[045E:02EA]"
	std::stringstream nameStream;
	nameStream << std::uppercase << std::hex << std::setfill('0');
	nameStream << '[';
	nameStream << std::setw(4) << deviceInfo.hid.dwVendorId;
	nameStream << ':';
	nameStream << std::setw(4) << deviceInfo.hid.dwProductId;
	nameStream << ']';

	device.prefix = nameStream.str() + ':';

	if (GetRawInputDeviceInfo(deviceHandle, RIDI_DEVICENAME, nullptr, &size) == 0) {
		std::wstring name;
		name.resize(size);
		// E.g. "\\?\HID#VID_045E&PID_02FF&IG_00#8&15c9c520&0&0000#{4d1e55b2-f16f-11cf-88cb-001111000030}"
		if (GetRawInputDeviceInfo(deviceHandle, RIDI_DEVICENAME, &name[0], &size) > 0) {
			auto handle = CreateFile(name.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
									 nullptr, OPEN_EXISTING, 0, nullptr);
			if (handle != INVALID_HANDLE_VALUE) {
				// From
				// https://docs.microsoft.com/en-us/windows-hardware/drivers/ddi/hidsdi/nf-hidsdi-hidd_getproductstring:
				// "For USB devices, the maximum string length is 126 wide characters (not including the terminating
				// NULL character)."
				//
				// std::string::resize() doesn't take the NULL character into account, but an extra byte doesn't hurt.
				name.clear();
				name.resize(127);

				if (HidD_GetManufacturerString(handle, &name[0], static_cast< ULONG >(sizeof(wchar_t) * name.size()))) {
					nameStream << ' ' << utf16To8(name);
					name.clear();
				}

				if (HidD_GetProductString(handle, &name[0], static_cast< ULONG >(sizeof(wchar_t) * name.size()))) {
					nameStream << ' ' << utf16To8(name);
				}

				CloseHandle(handle);
			}
		}
	}

	device.name = nameStream.str();

	if (GetRawInputDeviceInfo(deviceHandle, RIDI_PREPARSEDDATA, nullptr, &size) != 0) {
		return m_devices.end();
	}

	device.data.resize(size);
	auto data = reinterpret_cast< PHIDP_PREPARSED_DATA >(&device.data[0]);
	if (GetRawInputDeviceInfo(deviceHandle, RIDI_PREPARSEDDATA, data, &size) <= 0) {
		return m_devices.end();
	}

	HIDP_CAPS caps;
	if (HidP_GetCaps(data, &caps) != HIDP_STATUS_SUCCESS) {
		return m_devices.end();
	}

	USHORT nCaps = caps.NumberInputButtonCaps;
	std::vector< HIDP_BUTTON_CAPS > buttonCaps(nCaps);
	if (nCaps > 0
		&& HidP_GetSpecificButtonCaps(HidP_Input, HID_USAGE_PAGE_BUTTON, 0, 0, buttonCaps.data(), &nCaps, data)
			   != HIDP_STATUS_SUCCESS) {
		return m_devices.end();
	}

	// The buttons can be described in several ranges and as single usages. Devices without any (e.g. pedals that only
	// have axes) are kept with no buttons, so that they aren't looked up again for every report.
	USAGE usageMin = std::numeric_limits< USAGE >::max();
	USAGE usageMax = 0;
	for (USHORT i = 0; i < nCaps; ++i) {
		const HIDP_BUTTON_CAPS &buttonCap = buttonCaps[i];
		usageMin = std::min(usageMin, buttonCap.IsRange ? buttonCap.Range.UsageMin : buttonCap.NotRange.Usage);
		usageMax = std::max(usageMax, buttonCap.IsRange ? buttonCap.Range.UsageMax : buttonCap.NotRange.Usage);
	}
	if (usageMin <= usageMax) {
		device.usageRange.first  = usageMin;
		device.usageRange.second = usageMax;
		device.buttons.resize(static_cast< std::size_t >(usageMax - usageMin) + 1);
	}

	qInfo("GlobalShortcutWin: \"%s\" added", device.name.c_str());

	return m_devices.insert({ deviceHandle, device }).first;
}

void GlobalShortcutWin::deviceRemoved(const HANDLE deviceHandle) {
	std::lock_guard< std::mutex > lock(m_devicesMutex);

	const auto iter = m_devices.find(deviceHandle);
	if (iter == m_devices.cend()) {
		return;
	}

	qInfo("GlobalShortcutWin: \"%s\" removed", (*iter).second.name.c_str());

	m_devices.erase(iter);
}

GlobalShortcutWin::ButtonInfo GlobalShortcutWin::buttonInfo(const QVariant &button) {
	ButtonInfo info;

	// Unfortunately qMetaTypeId() is not a constexpr function.
	// As a result, we cannot use a switch-case.
	if (button.userType() == qMetaTypeId< InputHid >()) {
		const auto input  = button.value< InputHid >();
		info.device       = QString::fromStdString(input.deviceName);
		info.devicePrefix = QString::fromStdString(input.devicePrefix);
		info.name         = QString::number(input.button);
	} else if (button.userType() == qMetaTypeId< InputKeyboard >()) {
		info.device = tr("Keyboard");

		const auto input = button.value< InputKeyboard >();
		wchar_t buffer[MAX_PATH];
		if (GetKeyNameText((input.code << 16) | (input.e0 << 24), buffer, MAX_PATH)) {
			info.name = QString::fromWCharArray(buffer);
		} else {
			// If GetKeyNameText() cannot find the name. Show a K prefix and the scan code instead of Unknown.
			// For keys like F13 - F24
			info.devicePrefix = QStringLiteral("K");
			info.name         = QString::number(static_cast< uint >(input.code));
		}
	} else if (button.userType() == qMetaTypeId< InputMouse >()) {
		info.device       = tr("Mouse");
		info.devicePrefix = QStringLiteral("M");

		const auto input = button.value< InputMouse >();
		info.name        = QString::number(static_cast< uint >(input));
	}

	return info;
}

std::string GlobalShortcutWin::utf16To8(const std::wstring &wstr) {
	if (wstr.empty()) {
		return {};
	}

	const std::u16string str16{ wstr.cbegin(), wstr.cend() };

	try {
		return utf8::utf16to8(str16);
	} catch (const utf8::invalid_utf16 &) {
		return {};
	}
}
