#pragma once

// Include after the xrCDB precompiled header.
#include <array>
#include <cstddef>
#include <bcrypt.h>

#pragma comment(lib, "bcrypt.lib")

namespace CDB
{
// Call only in the opted-in WM14 wall-intact preview. The caller verifies that
// this is the initialized reader for the selected loose file, pins the actual
// file and directory chain against changes, and owns the reader exclusively.
// Keep the reader and pins through the synchronous copy of the same bytes.
// Bounds, preview validation, and publication are separate caller obligations.
inline bool matches_wm14_wall_intact_cform(const IReader* reader) noexcept
{
	constexpr s64 expected_size = 770633516;
	constexpr std::array<unsigned char, 32> expected_digest{{
		0xcb, 0xe6, 0xb3, 0x89, 0x6f, 0xe7, 0xc3, 0x99,
		0x89, 0x5d, 0x8f, 0xd3, 0xbe, 0x66, 0x49, 0x2f,
		0x24, 0xe4, 0x3f, 0xb1, 0x45, 0x4e, 0x66, 0x0d,
		0x0f, 0x06, 0x8a, 0x03, 0x0a, 0x49, 0x4c, 0x3b
	}};
	constexpr ULONG chunk_size = 1024 * 1024;
	if (!reader || reader->tell64() != 0 || reader->length64() != expected_size)
		return false;

	const auto* bytes = static_cast<const unsigned char*>(reader->pointer());
	BCRYPT_ALG_HANDLE algorithm = nullptr;
	if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
		return false;

	BCRYPT_HASH_HANDLE hash = nullptr;
	// The Windows provider allocates and frees its own hash-object buffer.
	bool matches = false;
	if (BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) >= 0)
	{
		s64 offset = 0;
		while (offset < expected_size)
		{
			const s64 remaining = expected_size - offset;
			const ULONG count = remaining < chunk_size ? static_cast<ULONG>(remaining) : chunk_size;
			// BCrypt's input pointer is non-const, but the API only reads it.
			if (BCryptHashData(hash, const_cast<PUCHAR>(bytes + offset), count, 0) < 0)
				break;
			offset += count;
		}

		if (offset == expected_size)
		{
			std::array<unsigned char, expected_digest.size()> digest{};
			matches = BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) >= 0 &&
				digest == expected_digest;
		}
		if (BCryptDestroyHash(hash) < 0)
			matches = false;
	}
	if (BCryptCloseAlgorithmProvider(algorithm, 0) < 0)
		matches = false;

	return matches;
}
}
