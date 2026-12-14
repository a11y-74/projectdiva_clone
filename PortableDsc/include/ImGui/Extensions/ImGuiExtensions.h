#pragma once
#include <string_view>

namespace ImGui
{
	inline const char* StringViewStart(std::string_view v) { return v.data(); }
	inline const char* StringViewEnd(std::string_view v) { return v.data() + v.size(); }
}

inline int ImTextCharFromUtf8(unsigned int* out_char, const char* in_text, const char* in_text_end)
{
	unsigned int c = 0;
	const unsigned char* str = reinterpret_cast<const unsigned char*>(in_text);
	if (str >= reinterpret_cast<const unsigned char*>(in_text_end))
		return 0;
	const unsigned char lead = str[0];
	if (lead < 0x80)
	{
		*out_char = lead;
		return 1;
	}
	if ((lead & 0xE0) == 0xC0)
	{
		if (str + 2 > reinterpret_cast<const unsigned char*>(in_text_end)) return 0;
		c = ((lead & 0x1F) << 6) | (str[1] & 0x3F);
		*out_char = c;
		return 2;
	}
	if ((lead & 0xF0) == 0xE0)
	{
		if (str + 3 > reinterpret_cast<const unsigned char*>(in_text_end)) return 0;
		c = ((lead & 0x0F) << 12) | ((str[1] & 0x3F) << 6) | (str[2] & 0x3F);
		*out_char = c;
		return 3;
	}
	if ((lead & 0xF8) == 0xF0)
	{
		if (str + 4 > reinterpret_cast<const unsigned char*>(in_text_end)) return 0;
		c = ((lead & 0x07) << 18) | ((str[1] & 0x3F) << 12) | ((str[2] & 0x3F) << 6) | (str[3] & 0x3F);
		*out_char = c;
		return 4;
	}
	*out_char = 0xFFFD;
	return 1;
}
