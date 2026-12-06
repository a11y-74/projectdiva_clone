#pragma once
#include "Types.h"
#include <charconv>
#include <cstdlib>
#include <cstring>

namespace Comfy::Util::StringParsing
{
	std::string_view GetLine(const char* textBuffer);
	std::string_view GetWord(const char* textBuffer);
	std::string_view GetProperty(const char* textBuffer);
	std::string_view GetValue(const char* textBuffer);

	void AdvanceToNextLine(const char*& textBuffer);
	void AdvanceToStartOfLine(const char*& textBuffer, const char* bufferStart = nullptr);
	void AdvanceToStartOfPreviousLine(const char*& textBuffer, const char* bufferStart = nullptr);
	void AdvanceToNextProperty(const char*& textBuffer);

	std::string_view GetLineAdvanceToNextLine(const char*& textBuffer);
	std::string_view AdvanceToStartOfPreviousLineGetLine(const char*& textBuffer, const char* bufferStart = nullptr);
	std::string_view GetPropertyAdvanceToNextProperty(const char*& textBuffer);

	bool IsComment(std::string_view line, char identifier = '#');
	std::string_view GetLineAdvanceToNonCommentLine(const char*& textBuffer);
	std::string_view AdvanceToStartOfPreviousLineGetNonCommentLine(const char*& textBuffer, const char* bufferStart = nullptr);

	bool ParseBool(std::string_view string);

	template <typename T>
	T ParseType(std::string_view string)
	{
		if constexpr (std::is_same<T, bool>::value)
		{
			return ParseBool(string);
		}
		else if constexpr (std::is_floating_point<T>::value)
		{
			if (string.empty())
				return T {};
			char buf[64];
			const size_t n = std::min(string.size(), sizeof(buf) - 1);
			std::memcpy(buf, string.data(), n);
			buf[n] = '\0';
			return static_cast<T>(std::strtod(buf, nullptr));
		}
		else
		{
			T value = {};
			std::from_chars(string.data(), string.data() + string.size(), value);
			return value;
		}
	}

	template <typename T, size_t Size>
	std::array<T, Size> ParseTypeArray(std::string_view string)
	{
		std::array<T, Size> value;
		for (size_t i = 0; i < Size; i++)
		{
			auto word = GetWord(string.data());
			value[i] = ParseType<T>(word);
			if (i + 1 < Size)
				string = string.substr(word.size() + 1);
		}
		return value;
	}
}
