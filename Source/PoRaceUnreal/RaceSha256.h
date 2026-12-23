#pragma once

#include "CoreMinimal.h"

/** SHA-256 (FIPS 180-4), lower-case hex, for verifying UNITE policy_sha256 and training_card_sha256 (R10/R14). */
namespace RaceSha256
{
	FString Hex(const uint8* Data, int64 Num);
	inline FString Hex(const TArray<uint8>& Bytes) { return Hex(Bytes.GetData(), Bytes.Num()); }
	/** Hash of a file's bytes; empty string if the file cannot be read. */
	FString HexFile(const FString& Path);
}
