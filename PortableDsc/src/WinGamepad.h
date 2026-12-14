#pragma once
#include "Types.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <mmsystem.h>
#include <algorithm>
#include <cmath>
#include <cstdint>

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
		bool Poll(double dt)
		{
			prev = curr;
			curr = {};

			if (!PollXInput(curr))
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

		using FnXInputGetState = DWORD(WINAPI*)(DWORD dwUserIndex, RawXInputState* pState);

		bool xinputLoaded = false;
		FnXInputGetState fnXInputGetState = nullptr;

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
					if (fnXInputGetState) break;
				}
			}
		}

		bool PollXInput(WinGamepadSnapshot& out)
		{
			EnsureXInputLoaded();
			if (!fnXInputGetState) return false;

			RawXInputState state {};
			for (DWORD idx = 0; idx < 4; ++idx)
			{
				if (fnXInputGetState(idx, &state) != ERROR_SUCCESS)
					continue;
				const WORD b = state.Gamepad.wButtons;
				out.connected = true;
				out.dpadUp = (b & 0x0001) != 0;
				out.dpadDown = (b & 0x0002) != 0;
				out.dpadLeft = (b & 0x0004) != 0;
				out.dpadRight = (b & 0x0008) != 0;
				out.start = (b & 0x0010) != 0;
				out.back = (b & 0x0020) != 0;
				out.lb = (b & 0x0100) != 0;
				out.rb = (b & 0x0200) != 0;
				out.south = (b & 0x1000) != 0; // A
				out.east = (b & 0x2000) != 0;  // B
				out.west = (b & 0x4000) != 0;  // X
				out.north = (b & 0x8000) != 0; // Y
				out.lt = state.Gamepad.bLeftTrigger > 64;
				out.rt = state.Gamepad.bRightTrigger > 64;
				out.lx = ApplyDeadzone(static_cast<float>(state.Gamepad.sThumbLX) / 32767.0f, 0.22f);
				out.ly = ApplyDeadzone(static_cast<float>(state.Gamepad.sThumbLY) / 32767.0f, 0.22f);
				out.rx = ApplyDeadzone(static_cast<float>(state.Gamepad.sThumbRX) / 32767.0f, 0.22f);
				out.ry = ApplyDeadzone(static_cast<float>(state.Gamepad.sThumbRY) / 32767.0f, 0.22f);
				return true;
			}
			return false;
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

				out.connected = true;
				if (vid == 0x054C) // Sony DualShock / DualSense USB HID
				{
					out.isDualShockLayout = true;
					out.west = (btns & (1u << 0)) != 0;  // Square
					out.south = (btns & (1u << 1)) != 0; // Cross
					out.east = (btns & (1u << 2)) != 0;  // Circle
					out.north = (btns & (1u << 3)) != 0; // Triangle
					out.lb = (btns & (1u << 4)) != 0;    // L1
					out.rb = (btns & (1u << 5)) != 0;    // R1
					out.lt = (btns & (1u << 6)) != 0;    // L2
					out.rt = (btns & (1u << 7)) != 0;    // R2
					out.back = (btns & (1u << 8)) != 0;  // Share/Create
					out.start = (btns & (1u << 9)) != 0; // Options
				}
				else if (vid == 0x057E) // Nintendo Switch Pro / HID
				{
					out.south = (btns & (1u << 0)) != 0; // B
					out.east = (btns & (1u << 1)) != 0;  // A
					out.west = (btns & (1u << 2)) != 0;  // Y
					out.north = (btns & (1u << 3)) != 0; // X
					out.lb = (btns & (1u << 4)) != 0;
					out.rb = (btns & (1u << 5)) != 0;
					out.lt = (btns & (1u << 6)) != 0;
					out.rt = (btns & (1u << 7)) != 0;
					out.back = (btns & (1u << 8)) != 0;
					out.start = (btns & (1u << 9)) != 0;
				}
				else // Generic DirectInput HID
				{
					out.south = (btns & (1u << 0)) != 0;
					out.east = (btns & (1u << 1)) != 0;
					out.west = (btns & (1u << 2)) != 0;
					out.north = (btns & (1u << 3)) != 0;
					out.lb = (btns & (1u << 4)) != 0;
					out.rb = (btns & (1u << 5)) != 0;
					out.back = (btns & (1u << 6)) != 0;
					out.start = (btns & (1u << 7)) != 0;
				}

				if (info.dwPOV != JOY_POVCENTERED && info.dwPOV <= 35900)
				{
					const DWORD pov = info.dwPOV;
					out.dpadUp = (pov >= 31500 || pov <= 4500);
					out.dpadRight = (pov >= 4500 && pov <= 13500);
					out.dpadDown = (pov >= 13500 && pov <= 22500);
					out.dpadLeft = (pov >= 22500 && pov <= 31500);
				}

				if (hasCaps)
				{
					out.lx = ApplyDeadzone(NormalizeAxis(info.dwXpos, caps.wXmin, caps.wXmax, false), 0.22f);
					out.ly = ApplyDeadzone(NormalizeAxis(info.dwYpos, caps.wYmin, caps.wYmax, true), 0.22f);
					// Sony DualShock 4/DualSense puts Right Stick on Z/R, triggers on U/V
					if (vid == 0x054C)
					{
						out.rx = ApplyDeadzone(NormalizeAxis(info.dwZpos, caps.wZmin, caps.wZmax, false), 0.22f);
						out.ry = ApplyDeadzone(NormalizeAxis(info.dwRpos, caps.wRmin, caps.wRmax, true), 0.22f);
					}
					else
					{
						out.rx = ApplyDeadzone(NormalizeAxis(info.dwRpos, caps.wRmin, caps.wRmax, false), 0.22f);
						out.ry = ApplyDeadzone(NormalizeAxis(info.dwZpos, caps.wZmin, caps.wZmax, true), 0.22f);
					}
				}
				return true;
			}
			return false;
		}
	};
}
#endif
