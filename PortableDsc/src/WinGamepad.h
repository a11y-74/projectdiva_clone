#pragma once
#include "Types.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef DIRECTINPUT_VERSION
#define DIRECTINPUT_VERSION 0x0800
#endif
#include <windows.h>
#include <mmsystem.h>
#include <dinput.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_set>
#include <vector>

namespace Comfy::PortableDsc
{
	struct WinGamepadSnapshot
	{
		bool connected = false;
		bool isDualShockLayout = false;

		// Gameplay & menu buttons (PlayStation/Xbox physical layout)
		bool north = false; // Triangle / Y
		bool west = false;  // Square / X
		bool south = false; // Cross / A
		bool east = false;  // Circle / B

		bool dpadUp = false;
		bool dpadDown = false;
		bool dpadLeft = false;
		bool dpadRight = false;

		bool lb = false; // L1
		bool rb = false; // R1
		bool lt = false; // L2
		bool rt = false; // R2

		bool start = false;
		bool back = false;

		float lx = 0.0f;
		float ly = 0.0f;
		float rx = 0.0f;
		float ry = 0.0f;
	};

	class WinGamepad
	{
	public:
		WinGamepad() = default;
		~WinGamepad() { ShutdownDirectInput(); }

		WinGamepad(const WinGamepad&) = delete;
		WinGamepad& operator=(const WinGamepad&) = delete;

		void SetWindow(HWND hwnd)
		{
			targetHwnd = hwnd;
		}

		bool Poll(double dt)
		{
			prev = curr;
			curr = {};

			// 1. Poll ALL XInput slots (0..3) and merge so a virtual/ghost pad on slot 0 never blocks slot 1..3.
			const bool anyXInput = PollXInputAll(curr);

			// 2. Poll DirectInput8 non-XInput controllers (DualSense USB/BT, DualShock 4 USB/BT, Switch Pro,
			//    HORI Project DIVA controllers, 8BitDo, Logitech, generic HID pads) and merge cleanly.
			const bool anyDInput = PollDirectInput(curr, dt);

			// 3. Fallback to WinMM joyGetPosEx only when DirectInput8 didn't initialize or found no devices.
			if (!anyXInput && !anyDInput)
				PollWinMM(curr);

			// UI navigation repeat (D-Pad OR Left Stick)
			const bool up = curr.dpadUp || (curr.ly > 0.45f);
			const bool down = curr.dpadDown || (curr.ly < -0.45f);
			const bool left = curr.dpadLeft || (curr.lx < -0.45f);
			const bool right = curr.dpadRight || (curr.lx > 0.45f);

			navUpPressed = UpdateRepeat(up, prevNavUp, repUp, dt);
			navDownPressed = UpdateRepeat(down, prevNavDown, repDown, dt);
			navLeftPressed = UpdateRepeat(left, prevNavLeft, repLeft, dt);
			navRightPressed = UpdateRepeat(right, prevNavRight, repRight, dt);
			prevNavUp = up;
			prevNavDown = down;
			prevNavLeft = left;
			prevNavRight = right;

			return curr.connected;
		}

		void SetRumble(float leftMotor, float rightMotor)
		{
			EnsureXInputLoaded();
			if (!fnXInputSetState || activeXInputSlot < 0) return;
			RawXInputVibration vib {};
			vib.wLeftMotorSpeed = static_cast<WORD>(std::clamp(leftMotor, 0.0f, 1.0f) * 65535.0f);
			vib.wRightMotorSpeed = static_cast<WORD>(std::clamp(rightMotor, 0.0f, 1.0f) * 65535.0f);
			fnXInputSetState(static_cast<DWORD>(activeXInputSlot), &vib);
		}

		const WinGamepadSnapshot& Current() const { return curr; }
		const WinGamepadSnapshot& Previous() const { return prev; }

		bool NavUp() const { return navUpPressed; }
		bool NavDown() const { return navDownPressed; }
		bool NavLeft() const { return navLeftPressed; }
		bool NavRight() const { return navRightPressed; }

		bool StartPressed() const { return curr.start && !prev.start; }
		bool BackPressed() const { return curr.back && !prev.back; }
		bool SouthPressed() const { return curr.south && !prev.south; }
		bool EastPressed() const { return curr.east && !prev.east; }
		bool NorthPressed() const { return curr.north && !prev.north; }
		bool WestPressed() const { return curr.west && !prev.west; }
		bool LbPressed() const { return curr.lb && !prev.lb; }
		bool RbPressed() const { return curr.rb && !prev.rb; }

	private:
		struct RawXInputGamepad
		{
			WORD wButtons;
			BYTE bLeftTrigger;
			BYTE bRightTrigger;
			SHORT sThumbLX;
			SHORT sThumbLY;
			SHORT sThumbRX;
			SHORT sThumbRY;
		};

		struct RawXInputState
		{
			DWORD dwPacketNumber;
			RawXInputGamepad Gamepad;
		};

		struct RawXInputVibration
		{
			WORD wLeftMotorSpeed;
			WORD wRightMotorSpeed;
		};

		using FnXInputGetState = DWORD(WINAPI*)(DWORD dwUserIndex, RawXInputState* pState);
		using FnXInputSetState = DWORD(WINAPI*)(DWORD dwUserIndex, RawXInputVibration* pVibration);
		using FnDirectInput8Create = HRESULT(WINAPI*)(HINSTANCE hinst, DWORD dwVersion, REFIID riidltf, LPVOID* ppvOut, LPUNKNOWN punkOuter);

		struct DiPad
		{
			IDirectInputDevice8W* dev = nullptr;
			GUID instanceGuid {};
			WORD vid = 0;
			WORD pid = 0;
			bool hasZ = false;
			bool hasRz = false;
			bool hasRx = false;
			bool hasRy = false;
		};

		HWND targetHwnd = nullptr;

		bool xinputLoaded = false;
		FnXInputGetState fnXInputGetState = nullptr;
		FnXInputSetState fnXInputSetState = nullptr;
		int activeXInputSlot = -1;

		bool diAttempted = false;
		HMODULE diModule = nullptr;
		IDirectInput8W* di8 = nullptr;
		std::vector<DiPad> diPads;
		double diRescanTimer = 0.0;

		WinGamepadSnapshot curr {};
		WinGamepadSnapshot prev {};

		bool prevNavUp = false, prevNavDown = false, prevNavLeft = false, prevNavRight = false;
		double repUp = 0.0, repDown = 0.0, repLeft = 0.0, repRight = 0.0;
		bool navUpPressed = false, navDownPressed = false, navLeftPressed = false, navRightPressed = false;

		static float ApplyDeadzone(float raw, float deadzone)
		{
			const float mag = std::fabs(raw);
			if (mag <= deadzone) return 0.0f;
			const float scaled = (mag - deadzone) / (1.0f - deadzone);
			return std::clamp(raw < 0.0f ? -scaled : scaled, -1.0f, 1.0f);
		}

		static float MergeAxis(float a, float b)
		{
			return std::fabs(b) > std::fabs(a) ? b : a;
		}

		static void MergeSnapshot(WinGamepadSnapshot& dst, const WinGamepadSnapshot& src)
		{
			if (!src.connected) return;
			dst.connected = true;
			dst.isDualShockLayout = dst.isDualShockLayout || src.isDualShockLayout;
			dst.north = dst.north || src.north;
			dst.west = dst.west || src.west;
			dst.south = dst.south || src.south;
			dst.east = dst.east || src.east;
			dst.dpadUp = dst.dpadUp || src.dpadUp;
			dst.dpadDown = dst.dpadDown || src.dpadDown;
			dst.dpadLeft = dst.dpadLeft || src.dpadLeft;
			dst.dpadRight = dst.dpadRight || src.dpadRight;
			dst.lb = dst.lb || src.lb;
			dst.rb = dst.rb || src.rb;
			dst.lt = dst.lt || src.lt;
			dst.rt = dst.rt || src.rt;
			dst.start = dst.start || src.start;
			dst.back = dst.back || src.back;
			dst.lx = MergeAxis(dst.lx, src.lx);
			dst.ly = MergeAxis(dst.ly, src.ly);
			dst.rx = MergeAxis(dst.rx, src.rx);
			dst.ry = MergeAxis(dst.ry, src.ry);
		}

		static bool UpdateRepeat(bool held, bool wasHeld, double& timer, double dt)
		{
			if (!held)
			{
				timer = 0.0;
				return false;
			}
			if (!wasHeld)
			{
				timer = 0.30; // Initial repeat delay
				return true;
			}
			timer -= std::max(0.0, dt);
			if (timer <= 0.0)
			{
				timer = 0.075; // Smooth auto-repeat interval
				return true;
			}
			return false;
		}

		void EnsureXInputLoaded()
		{
			if (xinputLoaded) return;
			xinputLoaded = true;
			static const wchar_t* const kDlls[] = { L"xinput1_4.dll", L"xinput9_1_0.dll", L"xinput1_3.dll" };
			for (const wchar_t* dll : kDlls)
			{
				if (HMODULE mod = LoadLibraryW(dll))
				{
					fnXInputGetState = reinterpret_cast<FnXInputGetState>(GetProcAddress(mod, "XInputGetState"));
					fnXInputSetState = reinterpret_cast<FnXInputSetState>(GetProcAddress(mod, "XInputSetState"));
					if (fnXInputGetState) break;
				}
			}
		}

		bool PollXInputAll(WinGamepadSnapshot& out)
		{
			EnsureXInputLoaded();
			if (!fnXInputGetState) return false;

			bool any = false;
			RawXInputState state {};
			for (DWORD idx = 0; idx < 4; ++idx)
			{
				if (fnXInputGetState(idx, &state) != ERROR_SUCCESS)
					continue;
				WinGamepadSnapshot s {};
				const WORD b = state.Gamepad.wButtons;
				s.connected = true;
				s.dpadUp = (b & 0x0001) != 0;
				s.dpadDown = (b & 0x0002) != 0;
				s.dpadLeft = (b & 0x0004) != 0;
				s.dpadRight = (b & 0x0008) != 0;
				s.start = (b & 0x0010) != 0;
				s.back = (b & 0x0020) != 0;
				s.lb = (b & 0x0100) != 0;
				s.rb = (b & 0x0200) != 0;
				s.south = (b & 0x1000) != 0; // A
				s.east = (b & 0x2000) != 0;  // B
				s.west = (b & 0x4000) != 0;  // X
				s.north = (b & 0x8000) != 0; // Y
				s.lt = state.Gamepad.bLeftTrigger > 64;
				s.rt = state.Gamepad.bRightTrigger > 64;
				s.lx = ApplyDeadzone(static_cast<float>(state.Gamepad.sThumbLX) / 32767.0f, 0.22f);
				s.ly = ApplyDeadzone(static_cast<float>(state.Gamepad.sThumbLY) / 32767.0f, 0.22f);
				s.rx = ApplyDeadzone(static_cast<float>(state.Gamepad.sThumbRX) / 32767.0f, 0.22f);
				s.ry = ApplyDeadzone(static_cast<float>(state.Gamepad.sThumbRY) / 32767.0f, 0.22f);
				if (b != 0 || s.lt || s.rt || std::fabs(s.lx) > 0.0f || std::fabs(s.ly) > 0.0f || activeXInputSlot < 0)
					activeXInputSlot = static_cast<int>(idx);
				MergeSnapshot(out, s);
				any = true;
			}
			return any;
		}

		// Identify XInput devices via Raw Input device names ("IG_") so DirectInput8 never double-polls an XInput pad.
		static std::unordered_set<DWORD> CollectXInputVidPids()
		{
			std::unordered_set<DWORD> result;
			UINT numDevs = 0;
			if (GetRawInputDeviceList(nullptr, &numDevs, sizeof(RAWINPUTDEVICELIST)) != 0 || numDevs == 0)
				return result;
			std::vector<RAWINPUTDEVICELIST> list(numDevs);
			if (GetRawInputDeviceList(list.data(), &numDevs, sizeof(RAWINPUTDEVICELIST)) == static_cast<UINT>(-1))
				return result;
			for (const auto& d : list)
			{
				if (d.dwType != RIM_TYPEHID) continue;
				UINT nameLen = 0;
				if (GetRawInputDeviceInfoW(d.hDevice, RIDI_DEVICENAME, nullptr, &nameLen) != 0 || nameLen == 0)
					continue;
				std::wstring name(nameLen, L'\0');
				if (GetRawInputDeviceInfoW(d.hDevice, RIDI_DEVICENAME, name.data(), &nameLen) == static_cast<UINT>(-1))
					continue;
				if (name.find(L"IG_") == std::wstring::npos && name.find(L"ig_") == std::wstring::npos)
					continue;
				RID_DEVICE_INFO info {};
				info.cbSize = sizeof(info);
				UINT infoSize = sizeof(info);
				if (GetRawInputDeviceInfoW(d.hDevice, RIDI_DEVICEINFO, &info, &infoSize) != static_cast<UINT>(-1) &&
					info.dwType == RIM_TYPEHID)
				{
					const DWORD key = MAKELONG(static_cast<WORD>(info.hid.dwVendorId), static_cast<WORD>(info.hid.dwProductId));
					result.insert(key);
				}
			}
			return result;
		}

		static BOOL CALLBACK EnumAxisCallback(const DIDEVICEOBJECTINSTANCEW* obj, VOID* ctx)
		{
			auto* pad = reinterpret_cast<DiPad*>(ctx);
			if (!pad || !pad->dev || !obj) return DIENUM_CONTINUE;
			if (obj->dwType & DIDFT_AXIS)
			{
				DIPROPRANGE range {};
				range.diph.dwSize = sizeof(DIPROPRANGE);
				range.diph.dwHeaderSize = sizeof(DIPROPHEADER);
				range.diph.dwHow = DIPH_BYID;
				range.diph.dwObj = obj->dwType;
				range.lMin = -1000;
				range.lMax = 1000;
				pad->dev->SetProperty(DIPROP_RANGE, &range.diph);

				if (obj->guidType == GUID_ZAxis) pad->hasZ = true;
				else if (obj->guidType == GUID_RzAxis) pad->hasRz = true;
				else if (obj->guidType == GUID_RxAxis) pad->hasRx = true;
				else if (obj->guidType == GUID_RyAxis) pad->hasRy = true;
			}
			return DIENUM_CONTINUE;
		}

		struct DiEnumContext
		{
			WinGamepad* self = nullptr;
			std::unordered_set<DWORD> xinputVidPids;
		};

		static BOOL CALLBACK EnumDeviceCallback(const DIDEVICEINSTANCEW* inst, VOID* ctx)
		{
			auto* ec = reinterpret_cast<DiEnumContext*>(ctx);
			if (!ec || !ec->self || !ec->self->di8 || !inst) return DIENUM_CONTINUE;

			const WORD vid = LOWORD(inst->guidProduct.Data1);
			const WORD pid = HIWORD(inst->guidProduct.Data1);
			const DWORD vidPid = MAKELONG(vid, pid);
			if (ec->xinputVidPids.count(vidPid) != 0)
				return DIENUM_CONTINUE;

			for (const auto& existing : ec->self->diPads)
			{
				if (std::memcmp(&existing.instanceGuid, &inst->guidInstance, sizeof(GUID)) == 0)
					return DIENUM_CONTINUE;
			}

			IDirectInputDevice8W* dev = nullptr;
			if (FAILED(ec->self->di8->CreateDevice(inst->guidInstance, &dev, nullptr)) || !dev)
				return DIENUM_CONTINUE;

			if (FAILED(dev->SetDataFormat(&c_dfDIJoystick2)))
			{
				dev->Release();
				return DIENUM_CONTINUE;
			}

			const HWND hwnd = ec->self->targetHwnd ? ec->self->targetHwnd : GetDesktopWindow();
			if (FAILED(dev->SetCooperativeLevel(hwnd, DISCL_NONEXCLUSIVE | DISCL_BACKGROUND)))
			{
				// Retry with foreground fallback if background was rejected
				dev->SetCooperativeLevel(hwnd, DISCL_NONEXCLUSIVE | DISCL_FOREGROUND);
			}

			DiPad pad {};
			pad.dev = dev;
			pad.instanceGuid = inst->guidInstance;
			pad.vid = vid;
			pad.pid = pid;
			dev->EnumObjects(EnumAxisCallback, &pad, DIDFT_AXIS);
			dev->Acquire();
			ec->self->diPads.push_back(pad);
			return DIENUM_CONTINUE;
		}

		void EnsureDirectInput()
		{
			if (diAttempted) return;
			diAttempted = true;
			diModule = LoadLibraryW(L"dinput8.dll");
			if (!diModule) return;
			auto fnCreate = reinterpret_cast<FnDirectInput8Create>(GetProcAddress(diModule, "DirectInput8Create"));
			if (!fnCreate) return;
			static const GUID kIidDirectInput8W = { 0xBF798031, 0x483A, 0x4DA2, { 0xAA, 0x99, 0x5D, 0x64, 0xED, 0x36, 0x97, 0x00 } };
			if (FAILED(fnCreate(GetModuleHandleW(nullptr), DIRECTINPUT_VERSION, kIidDirectInput8W, reinterpret_cast<void**>(&di8), nullptr)))
				di8 = nullptr;
			if (di8)
				RescanDirectInputDevices();
		}

		void RescanDirectInputDevices()
		{
			if (!di8) return;
			DiEnumContext ctx {};
			ctx.self = this;
			ctx.xinputVidPids = CollectXInputVidPids();
			di8->EnumDevices(DI8DEVCLASS_GAMECTRL, EnumDeviceCallback, &ctx, DIEDFL_ATTACHEDONLY);
		}

		void ShutdownDirectInput()
		{
			for (auto& pad : diPads)
			{
				if (pad.dev)
				{
					pad.dev->Unacquire();
					pad.dev->Release();
					pad.dev = nullptr;
				}
			}
			diPads.clear();
			if (di8)
			{
				di8->Release();
				di8 = nullptr;
			}
			if (diModule)
			{
				FreeLibrary(diModule);
				diModule = nullptr;
			}
		}

		bool PollDirectInput(WinGamepadSnapshot& out, double dt)
		{
			EnsureDirectInput();
			if (!di8) return false;

			diRescanTimer += std::max(0.0, dt);
			if (diRescanTimer >= 1.5)
			{
				diRescanTimer = 0.0;
				RescanDirectInputDevices();
			}

			bool any = false;
			for (size_t i = 0; i < diPads.size(); )
			{
				DiPad& pad = diPads[i];
				if (!pad.dev) { diPads.erase(diPads.begin() + static_cast<ptrdiff_t>(i)); continue; }

				HRESULT hr = pad.dev->Poll();
				if (FAILED(hr))
				{
					hr = pad.dev->Acquire();
					if (SUCCEEDED(hr)) hr = pad.dev->Poll();
				}
				DIJOYSTATE2 js {};
				if (SUCCEEDED(hr))
					hr = pad.dev->GetDeviceState(sizeof(js), &js);

				if (hr == DIERR_UNPLUGGED || hr == DIERR_NOTACQUIRED)
				{
					if (hr == DIERR_UNPLUGGED)
					{
						pad.dev->Unacquire();
						pad.dev->Release();
						diPads.erase(diPads.begin() + static_cast<ptrdiff_t>(i));
						continue;
					}
					++i;
					continue;
				}
				if (FAILED(hr))
				{
					++i;
					continue;
				}

				auto btn = [&](int b) -> bool { return b >= 0 && b < 128 && (js.rgbButtons[b] & 0x80) != 0; };
				WinGamepadSnapshot s {};
				s.connected = true;

				if (pad.vid == 0x054C) // Sony DualShock 4 / DualSense / DualSense Edge (USB & Bluetooth!)
				{
					s.isDualShockLayout = true;
					s.west  = btn(0); // Square
					s.south = btn(1); // Cross
					s.east  = btn(2); // Circle
					s.north = btn(3); // Triangle
					s.lb    = btn(4); // L1
					s.rb    = btn(5); // R1
					s.lt    = btn(6) || (pad.hasRx && js.lRx > -300); // L2 digital or analog axis
					s.rt    = btn(7) || (pad.hasRy && js.lRy > -300); // R2 digital or analog axis
					s.back  = btn(8); // Share / Create
					s.start = btn(9); // Options
				}
				else if (pad.vid == 0x057E) // Nintendo Switch Pro / Joy-Con Grip
				{
					s.south = btn(0); // B
					s.east  = btn(1); // A
					s.west  = btn(2); // Y
					s.north = btn(3); // X
					s.lb    = btn(4); // L
					s.rb    = btn(5); // R
					s.lt    = btn(6); // ZL
					s.rt    = btn(7); // ZR
					s.back  = btn(8); // Minus
					s.start = btn(9); // Plus
				}
				else if (pad.vid == 0x0F0D) // HORI Project DIVA / PS/Switch arcade controllers
				{
					s.isDualShockLayout = true;
					s.west  = btn(0); // Square / Y
					s.south = btn(1); // Cross / B
					s.east  = btn(2); // Circle / A
					s.north = btn(3); // Triangle / X
					s.lb    = btn(4);
					s.rb    = btn(5);
					s.lt    = btn(6);
					s.rt    = btn(7);
					s.back  = btn(8);
					s.start = btn(9);
				}
				else // Generic DirectInput HID (Logitech F310/F710 D-mode, 8BitDo, etc.)
				{
					s.south = btn(0);
					s.east  = btn(1);
					s.west  = btn(2);
					s.north = btn(3);
					s.lb    = btn(4);
					s.rb    = btn(5);
					s.lt    = btn(6);
					s.rt    = btn(7);
					s.back  = btn(8);
					s.start = btn(9);
					if (!s.start && !s.back)
					{
						s.back  = btn(6);
						s.start = btn(7);
					}
				}

				const DWORD pov = js.rgdwPOV[0];
				if (LOWORD(pov) != 0xFFFF && pov <= 35900)
				{
					s.dpadUp    = (pov >= 31500 || pov <= 4500);
					s.dpadRight = (pov >= 4500 && pov <= 13500);
					s.dpadDown  = (pov >= 13500 && pov <= 22500);
					s.dpadLeft  = (pov >= 22500 && pov <= 31500);
				}

				s.lx = ApplyDeadzone(static_cast<float>(js.lX) / 1000.0f, 0.22f);
				s.ly = ApplyDeadzone(-static_cast<float>(js.lY) / 1000.0f, 0.22f);
				if (pad.hasZ && pad.hasRz)
				{
					s.rx = ApplyDeadzone(static_cast<float>(js.lZ) / 1000.0f, 0.22f);
					s.ry = ApplyDeadzone(-static_cast<float>(js.lRz) / 1000.0f, 0.22f);
				}
				else if (pad.hasRx && pad.hasRy)
				{
					s.rx = ApplyDeadzone(static_cast<float>(js.lRx) / 1000.0f, 0.22f);
					s.ry = ApplyDeadzone(-static_cast<float>(js.lRy) / 1000.0f, 0.22f);
				}

				MergeSnapshot(out, s);
				any = true;
				++i;
			}
			return any;
		}

		static float NormalizeAxis(DWORD val, UINT minV, UINT maxV, bool invertY = false)
		{
			if (maxV <= minV) return 0.0f;
			const float n = 2.0f * (static_cast<float>(val) - static_cast<float>(minV)) / static_cast<float>(maxV - minV) - 1.0f;
			return std::clamp(invertY ? -n : n, -1.0f, 1.0f);
		}

		bool PollWinMM(WinGamepadSnapshot& out)
		{
			const UINT maxDevs = joyGetNumDevs();
			bool any = false;
			for (UINT id = 0; id < std::min(maxDevs, 8u); ++id)
			{
				JOYINFOEX info {};
				info.dwSize = sizeof(info);
				info.dwFlags = JOY_RETURNALL;
				if (joyGetPosEx(id, &info) != JOYERR_NOERROR)
					continue;

				JOYCAPSW caps {};
				const bool hasCaps = (joyGetDevCapsW(id, &caps, sizeof(caps)) == JOYERR_NOERROR);
				const WORD vid = hasCaps ? caps.wMid : 0;
				const DWORD btns = info.dwButtons;

				WinGamepadSnapshot s {};
				s.connected = true;
				if (vid == 0x054C || vid == 0x0F0D) // Sony DualShock / DualSense / HORI
				{
					s.isDualShockLayout = true;
					s.west  = (btns & (1u << 0)) != 0; // Square
					s.south = (btns & (1u << 1)) != 0; // Cross
					s.east  = (btns & (1u << 2)) != 0; // Circle
					s.north = (btns & (1u << 3)) != 0; // Triangle
					s.lb    = (btns & (1u << 4)) != 0; // L1
					s.rb    = (btns & (1u << 5)) != 0; // R1
					s.lt    = (btns & (1u << 6)) != 0; // L2
					s.rt    = (btns & (1u << 7)) != 0; // R2
					s.back  = (btns & (1u << 8)) != 0; // Share/Create
					s.start = (btns & (1u << 9)) != 0; // Options
				}
				else if (vid == 0x057E) // Nintendo Switch Pro / HID
				{
					s.south = (btns & (1u << 0)) != 0; // B
					s.east  = (btns & (1u << 1)) != 0; // A
					s.west  = (btns & (1u << 2)) != 0; // Y
					s.north = (btns & (1u << 3)) != 0; // X
					s.lb    = (btns & (1u << 4)) != 0;
					s.rb    = (btns & (1u << 5)) != 0;
					s.lt    = (btns & (1u << 6)) != 0;
					s.rt    = (btns & (1u << 7)) != 0;
					s.back  = (btns & (1u << 8)) != 0;
					s.start = (btns & (1u << 9)) != 0;
				}
				else // Generic DirectInput HID
				{
					s.south = (btns & (1u << 0)) != 0;
					s.east  = (btns & (1u << 1)) != 0;
					s.west  = (btns & (1u << 2)) != 0;
					s.north = (btns & (1u << 3)) != 0;
					s.lb    = (btns & (1u << 4)) != 0;
					s.rb    = (btns & (1u << 5)) != 0;
					s.back  = (btns & (1u << 6)) != 0;
					s.start = (btns & (1u << 7)) != 0;
				}

				if (info.dwPOV != JOY_POVCENTERED && info.dwPOV <= 35900)
				{
					const DWORD pov = info.dwPOV;
					s.dpadUp    = (pov >= 31500 || pov <= 4500);
					s.dpadRight = (pov >= 4500 && pov <= 13500);
					s.dpadDown  = (pov >= 13500 && pov <= 22500);
					s.dpadLeft  = (pov >= 22500 && pov <= 31500);
				}

				if (hasCaps)
				{
					s.lx = ApplyDeadzone(NormalizeAxis(info.dwXpos, caps.wXmin, caps.wXmax, false), 0.22f);
					s.ly = ApplyDeadzone(NormalizeAxis(info.dwYpos, caps.wYmin, caps.wYmax, true), 0.22f);
					if (vid == 0x054C || vid == 0x057E)
					{
						s.rx = ApplyDeadzone(NormalizeAxis(info.dwZpos, caps.wZmin, caps.wZmax, false), 0.22f);
						s.ry = ApplyDeadzone(NormalizeAxis(info.dwRpos, caps.wRmin, caps.wRmax, true), 0.22f);
					}
					else
					{
						s.rx = ApplyDeadzone(NormalizeAxis(info.dwRpos, caps.wRmin, caps.wRmax, false), 0.22f);
						s.ry = ApplyDeadzone(NormalizeAxis(info.dwZpos, caps.wZmin, caps.wZmax, true), 0.22f);
					}
				}
				MergeSnapshot(out, s);
				any = true;
			}
			return any;
		}
	};
}
#endif
