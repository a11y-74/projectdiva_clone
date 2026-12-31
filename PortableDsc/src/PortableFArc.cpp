#include "IO/Archive/FArc.h"
#include "Core/Logger.h"
#include "Misc/EndianHelper.h"
#include "IO/Crypto/Crypto.h"
#include "Misc/StringUtil.h"
#include <zlib.h>

namespace Comfy::IO
{
	void FArcEntry::ReadIntoBuffer(void* outFileContent) const
	{
		parentFArc.ReadEntryContent(*this, outFileContent);
	}

	std::unique_ptr<u8[]> FArcEntry::ReadArray() const
	{
		auto result = std::make_unique<u8[]>(OriginalSize);
		ReadIntoBuffer(result.get());
		return result;
	}

	std::unique_ptr<FArc> FArc::Open(std::string_view filePath)
	{
		auto farc = std::make_unique<FArc>();
		if (!farc->OpenStream(filePath))
		{
			Logger::LogErrorLine("FArc::Open(): Unable to open '%s'", filePath.data());
			return nullptr;
		}

		if (!farc->ParseHeaderAndEntries())
		{
			Logger::LogErrorLine("FArc::Open(): Unable to parse '%s'", filePath.data());
			return nullptr;
		}

		return farc;
	}

	FArc::~FArc()
	{
		stream.Close();
	}

	std::vector<FArcEntry>& FArc::GetEntries()
	{
		return entries;
	}

	const FArcEntry* FArc::FindFile(std::string_view name, bool caseSensitive)
	{
		return (caseSensitive) ?
			FindIfOrNull(entries, [&](auto& e) { return (e.Name == name); }) :
			FindIfOrNull(entries, [&](auto& e) { return Util::MatchesInsensitive(e.Name, name); });
	}

	bool FArc::OpenStream(std::string_view filePath)
	{
		stream.OpenRead(filePath);
		return stream.IsOpen();
	}

	void FArc::ReadEntryContent(const FArcEntry& entry, void* outFileContent)
	{
		if (outFileContent == nullptr || !stream.IsOpen())
			return;

		// NOTE: Could this be related to the IV size?
		const size_t dataOffset = (encryptionFormat == FArcEncryptionFormat::Modern) ? 16 : 0;

		if (flags & FArcFlags_Compressed)
		{
			stream.Seek(entry.Offset);

			// NOTE: Since the farc file size is only stored in a 32bit integer, decompressing it as a single block should be safe enough (?)
			const auto remaining = static_cast<size_t>(stream.GetLength() - entry.Offset);
			const auto paddedSize = Min(FArcEncryption::GetPaddedSize(entry.CompressedSize, alignment) + 16, remaining);
			if (paddedSize <= dataOffset) return;

			thread_local std::vector<u8> tlEncrypted;
			thread_local std::vector<u8> tlCompressed;
			if (tlCompressed.size() < paddedSize)
				tlCompressed.resize(paddedSize);

			if (flags & FArcFlags_Encrypted)
			{
				if (tlEncrypted.size() < paddedSize)
					tlEncrypted.resize(paddedSize);
				stream.ReadBuffer(tlEncrypted.data(), paddedSize);

				DecryptFileContent(tlEncrypted.data(), tlCompressed.data(), paddedSize);
			}
			else
			{
				stream.ReadBuffer(tlCompressed.data(), paddedSize);
			}

			z_stream zStream;
			zStream.zalloc = Z_NULL;
			zStream.zfree = Z_NULL;
			zStream.opaque = Z_NULL;
			zStream.avail_in = static_cast<uInt>(paddedSize - dataOffset);
			zStream.next_in = reinterpret_cast<Bytef*>(tlCompressed.data() + dataOffset);
			zStream.avail_out = static_cast<uInt>(entry.OriginalSize);
			zStream.next_out = reinterpret_cast<Bytef*>(outFileContent);

			const int initResult = inflateInit2(&zStream, 31);
			assert(initResult == Z_OK);

			// NOTE: This will sometimes fail with Z_DATA_ERROR "incorrect data check" which I believe to be caused by alignment issues with the very last data block of the file
			//		 The file content should however still have been inflated correctly
			const int inflateResult = inflate(&zStream, Z_FINISH);
			// assert(inflateResult == Z_STREAM_END && zStream.msg == nullptr);

			const int endResult = inflateEnd(&zStream);
			assert(endResult == Z_OK);
		}
		else if (flags & FArcFlags_Encrypted)
		{
			stream.Seek(entry.Offset);

			const auto paddedSize = FArcEncryption::GetPaddedSize(entry.OriginalSize) + dataOffset;
			auto encryptedData = std::make_unique<u8[]>(paddedSize);

			stream.ReadBuffer(encryptedData.get(), paddedSize);
			u8* fileOutput = reinterpret_cast<u8*>(outFileContent);

			if (paddedSize == entry.OriginalSize)
			{
				DecryptFileContent(encryptedData.get(), fileOutput, paddedSize);
			}
			else
			{
				// NOTE: Suboptimal temporary file copy to avoid AES padding issues. All encrypted farcs should however always be either compressed or have correct alignment
				auto decryptedData = std::make_unique<u8[]>(paddedSize);

				DecryptFileContent(encryptedData.get(), decryptedData.get(), paddedSize);

				const u8* decryptedOffsetData = decryptedData.get() + dataOffset;
				std::copy(decryptedOffsetData, decryptedOffsetData + entry.OriginalSize, fileOutput);
			}
		}
		else
		{
			stream.Seek(entry.Offset);
			stream.ReadBuffer(outFileContent, entry.OriginalSize);
		}
	}

	bool FArc::ParseHeaderAndEntries()
	{
		if (stream.GetLength() <= FileAddr(sizeof(u32[2])))
			return false;

		std::array<u32, 2> parsedSignatureData;
		stream.ReadBuffer(parsedSignatureData.data(), sizeof(parsedSignatureData));

		signature = static_cast<FArcSignature>(Util::ByteSwapU32(parsedSignatureData[0]));
		const auto parsedHeaderSize = Util::ByteSwapU32(parsedSignatureData[1]);

		// NOTE: Empty but valid FArc
		if (signature == FArcSignature::UnCompressed && parsedHeaderSize <= sizeof(u32))
			return true;

		if (stream.GetLength() <= (stream.GetPosition() + static_cast<FileAddr>(parsedHeaderSize)))
			return false;

		if (signature == FArcSignature::UnCompressed || signature == FArcSignature::Compressed)
		{
			encryptionFormat = FArcEncryptionFormat::None;

			u32 parsedAlignment;
			stream.ReadBuffer(&parsedAlignment, sizeof(parsedAlignment));

			alignment = Util::ByteSwapU32(parsedAlignment);
			flags = (signature == FArcSignature::Compressed) ? FArcFlags_Compressed : FArcFlags_None;

			const auto headerSize = (parsedHeaderSize - sizeof(alignment));

			auto headerData = std::make_unique<u8[]>(headerSize);
			stream.ReadBuffer(headerData.get(), headerSize);

			u8* currentHeaderPosition = headerData.get();
			const u8* headerEnd = headerData.get() + headerSize;

			return ParseAllEntriesByRange(currentHeaderPosition, headerEnd);
		}
		else if (signature == FArcSignature::Extended)
		{
			std::array<u32, 2> parsedFormatData;
			stream.ReadBuffer(parsedFormatData.data(), sizeof(parsedFormatData));

			flags = static_cast<FArcFlags>(Util::ByteSwapU32(parsedFormatData[0]));

			// NOTE: Peek at the next 8 bytes which are either the alignment value followed by padding or the start of the AES IV
			std::array<u32, 2> parsedNextData;
			stream.ReadBuffer(parsedNextData.data(), sizeof(parsedNextData));

			alignment = Util::ByteSwapU32(parsedNextData[0]);
			isModern = (parsedNextData[1] != 0);

			// NOTE: If the padding is not zero and the potential alignment value is unreasonably high we treat it as an encrypted entry table
			constexpr u32 reasonableAlignmentThreshold = 0x1000;
			const bool encryptedEntries = (flags & FArcFlags_Encrypted) && isModern && (alignment >= reasonableAlignmentThreshold);

			encryptionFormat = (flags & FArcFlags_Encrypted) ? (encryptedEntries ? FArcEncryptionFormat::Modern : FArcEncryptionFormat::Classic) : FArcEncryptionFormat::None;

			// Modern archives can pad both the table prefix and each record independently.
			auto parseTable = [&](const u8* table, size_t length) {
				if (length < 16) return false;
				auto word = [](const u8* p) {
					return (u32(p[0]) << 24) | (u32(p[1]) << 16) | (u32(p[2]) << 8) | p[3];
				};
				const size_t prefix = word(table), count = word(table + 8), fields = word(table + 12);
				alignment = word(table + 4);
				if (prefix < 16 || prefix > length || fields < 16 || count > (length-prefix)/fields ||
					!alignment || alignment > 65536) return false;
				const u8* pos = table + prefix;
				const u8* end = table + length;
				entries.reserve(entries.size() + count);
				for (size_t i = 0; i < count; ++i) {
					if (!ParseAdvanceSingleEntry(pos, end) || fields - 16 > size_t(end - pos)) return false;
					pos += fields - 16;
				}
				return true;
			};
			if (parsedHeaderSize < 24) return false;
			if (encryptedEntries)
			{
				stream.Seek(stream.GetPosition() - FileAddr(sizeof(parsedNextData)));
				stream.ReadBuffer(aesIV.data(), aesIV.size());

				const auto paddedHeaderSize = size_t(parsedHeaderSize - 24);
				if (!paddedHeaderSize || paddedHeaderSize % 16) return false;

				// NOTE: Allocate encrypted and decrypted data as a continuous block
				auto headerData = std::make_unique<u8[]>(paddedHeaderSize * 2);

				u8* encryptedHeaderData = headerData.get();
				u8* decryptedHeaderData = headerData.get() + paddedHeaderSize;

				stream.ReadBuffer(encryptedHeaderData, paddedHeaderSize);

				return DecryptFileContent(encryptedHeaderData, decryptedHeaderData, paddedHeaderSize) &&
					parseTable(decryptedHeaderData, paddedHeaderSize);
			}
			else
			{
				if (isModern) {
					stream.Seek(stream.GetPosition() - FileAddr(sizeof(parsedNextData)));
					std::vector<u8> table(parsedHeaderSize - 8);
					stream.ReadBuffer(table.data(), table.size());
					return parseTable(table.data(), table.size());
				}
				stream.Seek(stream.GetPosition() - FileAddr(sizeof(u32)));

				const auto headerSize = (parsedHeaderSize - 12);

				auto headerData = std::make_unique<u8[]>(headerSize);
				stream.ReadBuffer(headerData.get(), headerSize);

				u8* currentHeaderPosition = headerData.get();
				const u8* headerEnd = currentHeaderPosition + headerSize;

				{
					const u32 reserved0 = Util::ByteSwapU32(*reinterpret_cast<u32*>(currentHeaderPosition));
					currentHeaderPosition += sizeof(u32);

					const u32 reserved1 = Util::ByteSwapU32(*reinterpret_cast<u32*>(currentHeaderPosition));
					currentHeaderPosition += sizeof(u32);

					return ParseAllEntriesByRange(currentHeaderPosition, headerEnd);
				}
			}
		}
		else
		{
			// NOTE: Not a FArc file or invalid format, might wanna add some error logging
			return false;
		}

		return true;
	}

	bool FArc::ParseAdvanceSingleEntry(const u8*& headerDataPointer, const u8* const headerEnd)
	{
		auto newEntry = FArcEntry(*this);

		const auto terminator = std::find(headerDataPointer, headerEnd, u8(0));
		if (headerDataPointer == terminator || terminator == headerEnd)
			return false;
		newEntry.Name.assign(reinterpret_cast<const char*>(headerDataPointer),
			static_cast<size_t>(terminator - headerDataPointer));

		headerDataPointer = terminator + 1;
		const size_t fields = (signature == FArcSignature::UnCompressed ? 2 : 3) + (isModern ? 1 : 0);
		if (static_cast<size_t>(headerEnd - headerDataPointer) < fields * sizeof(u32))
			return false;

		auto readWord = [](const u8* p) { u32 v; std::memcpy(&v, p, sizeof(v)); return Util::ByteSwapU32(v); };
		newEntry.Offset = static_cast<FileAddr>(readWord(headerDataPointer));

		headerDataPointer += sizeof(u32);

		newEntry.CompressedSize = readWord(headerDataPointer);

		headerDataPointer += sizeof(u32);

		if (signature == FArcSignature::UnCompressed)
		{
			newEntry.OriginalSize = newEntry.CompressedSize;
		}
		else
		{
			newEntry.OriginalSize = readWord(headerDataPointer);

			headerDataPointer += sizeof(u32);
		}

		if (newEntry.Offset > stream.GetLength() ||
			static_cast<FileAddr>(newEntry.CompressedSize) > stream.GetLength() - newEntry.Offset)
			return false;

		if (isModern)
		{
			const u32 parsedReserved = readWord(headerDataPointer);
			headerDataPointer += sizeof(u32);
		}

		entries.push_back(std::move(newEntry));
		return true;
	}

	bool FArc::ParseAllEntriesByRange(const u8* headerStart, const u8* headerEnd)
	{
		while (headerStart < headerEnd)
		{
			if (*headerStart == 0) return true; // alignment padding
			if (!ParseAdvanceSingleEntry(headerStart, headerEnd))
				return false;
		}

		return true;
	}

	bool FArc::ParseAllEntriesByCount(const u8* headerData, size_t entryCount, const u8* const headerEnd)
	{
		if (entryCount > static_cast<size_t>(headerEnd - headerData) / 9)
			return false;
		entries.reserve(entryCount);
		for (size_t i = 0; i < entryCount; i++)
		{
			if (!ParseAdvanceSingleEntry(headerData, headerEnd))
				return false;
		}

		return true;
	}

	bool FArc::DecryptFileContent(const u8* encryptedData, u8* decryptedData, size_t dataSize)
	{
		if (encryptionFormat == FArcEncryptionFormat::Classic)
		{
			return Crypto::DecryptAesEcb(encryptedData, decryptedData, dataSize, FArcEncryption::ClassicKey);
		}
		else if (encryptionFormat == FArcEncryptionFormat::Modern)
		{
			return Crypto::DecryptAesCbc(encryptedData, decryptedData, dataSize, FArcEncryption::ModernKey, aesIV);
		}
		else
		{
			assert(false);
		}

		return false;
	}
}
