/* Pinned Wine RTL functions with no guest callback dependency.
 * The types describe the Wasm64 call; the AMD64 gate supplies the guest registers. */

/* Bitmap operations; sorted and backward runs are not exposed. */
RTL_GATE_VOID(RtlInitializeBitMap, (uintptr_t, uintptr_t, uint32_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_VOID(RtlSetAllBits, (uintptr_t), (regs.gpr[1]))
RTL_GATE_VOID(RtlClearAllBits, (uintptr_t), (regs.gpr[1]))
RTL_GATE_VOID(RtlSetBits, (uintptr_t, uint32_t, uint32_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_VOID(RtlClearBits, (uintptr_t, uint32_t, uint32_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(uint8_t, RtlAreBitsSet, (uintptr_t, uint32_t, uint32_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(uint8_t, RtlAreBitsClear, (uintptr_t, uint32_t, uint32_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(uint32_t, RtlFindSetBits, (uintptr_t, uint32_t, uint32_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(uint32_t, RtlFindClearBits, (uintptr_t, uint32_t, uint32_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(uint32_t, RtlFindSetBitsAndClear, (uintptr_t, uint32_t, uint32_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(uint32_t, RtlFindClearBitsAndSet, (uintptr_t, uint32_t, uint32_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(uint32_t, RtlNumberOfSetBits, (uintptr_t), (regs.gpr[1]))
RTL_GATE_RETURN(uint32_t, RtlNumberOfClearBits, (uintptr_t), (regs.gpr[1]))
RTL_GATE_RETURN(int8_t, RtlFindMostSignificantBit, (uint64_t), (regs.gpr[1]))
RTL_GATE_RETURN(int8_t, RtlFindLeastSignificantBit, (uint64_t), (regs.gpr[1]))
RTL_GATE_RETURN(uint32_t, RtlFindNextForwardRunSet, (uintptr_t, uint32_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(uint32_t, RtlFindNextForwardRunClear, (uintptr_t, uint32_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))

/* Counted ANSI and UTF-16 strings. */
RTL_GATE_VOID(RtlInitString, (uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2]))
RTL_GATE_VOID(RtlCopyString, (uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2]))
RTL_GATE_VOID(RtlCopyUnicodeString, (uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2]))
RTL_GATE_RETURN(uint32_t, RtlDuplicateUnicodeString, (uint32_t, uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_VOID(RtlEraseUnicodeString, (uintptr_t), (regs.gpr[1]))
RTL_GATE_RETURN(int32_t, RtlCompareString, (uintptr_t, uintptr_t, uint8_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(int32_t, RtlCompareUnicodeString, (uintptr_t, uintptr_t, uint8_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(int32_t, RtlCompareUnicodeStrings, (uintptr_t, size_t, uintptr_t, size_t, uint8_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9], stack_argument(40)))
RTL_GATE_RETURN(uint8_t, RtlEqualString, (uintptr_t, uintptr_t, uint8_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(uint8_t, RtlEqualUnicodeString, (uintptr_t, uintptr_t, uint8_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(uint8_t, RtlPrefixString, (uintptr_t, uintptr_t, uint8_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(uint8_t, RtlPrefixUnicodeString, (uintptr_t, uintptr_t, uint8_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(uint32_t, RtlHashUnicodeString, (uintptr_t, uint8_t, uint32_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9]))
RTL_GATE_RETURN(uint32_t, RtlAppendAsciizToString, (uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2]))
RTL_GATE_RETURN(uint32_t, RtlAppendStringToString, (uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2]))
RTL_GATE_RETURN(uint32_t, RtlAppendUnicodeToString, (uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2]))
RTL_GATE_RETURN(uint32_t, RtlAppendUnicodeStringToString, (uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2]))
RTL_GATE_RETURN(uint32_t, RtlFindCharInUnicodeString, (uint32_t, uintptr_t, uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9]))
RTL_GATE_RETURN(int8_t, RtlUpperChar, (int8_t), (regs.gpr[1]))
RTL_GATE_VOID(RtlUpperString, (uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2]))

/* FILETIME, TIME_FIELDS, and unsigned DWORD epoch seconds. */
RTL_GATE_VOID(RtlTimeToTimeFields, (uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2]))
RTL_GATE_RETURN(uint8_t, RtlTimeFieldsToTime, (uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2]))
RTL_GATE_VOID(RtlTimeToElapsedTimeFields, (uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2]))
RTL_GATE_RETURN(uint8_t, RtlTimeToSecondsSince1970, (uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2]))
RTL_GATE_RETURN(uint8_t, RtlTimeToSecondsSince1980, (uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2]))
RTL_GATE_VOID(RtlSecondsSince1970ToTime, (uint32_t, uintptr_t), (regs.gpr[1], regs.gpr[2]))
RTL_GATE_VOID(RtlSecondsSince1980ToTime, (uint32_t, uintptr_t), (regs.gpr[1], regs.gpr[2]))

/* Counted UTF-8/UTF-16 buffers and ANSI/Unicode integer conversions. */
RTL_GATE_RETURN(uint32_t, RtlUTF8ToUnicodeN, (uintptr_t, uint32_t, uintptr_t, uintptr_t, uint32_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9], stack_argument(40)))
RTL_GATE_RETURN(uint32_t, RtlUnicodeToUTF8N, (uintptr_t, uint32_t, uintptr_t, uintptr_t, uint32_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9], stack_argument(40)))
RTL_GATE_RETURN(uint32_t, RtlCharToInteger, (uintptr_t, uint32_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(uint32_t, RtlUnicodeStringToInteger, (uintptr_t, uint32_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(uint32_t, RtlIntegerToChar, (uint32_t, uint32_t, uint32_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9]))
RTL_GATE_RETURN(uint32_t, RtlIntegerToUnicodeString, (uint32_t, uint32_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(uint32_t, RtlLargeIntegerToChar, (uintptr_t, uint32_t, uint32_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9]))
RTL_GATE_RETURN(uint32_t, RtlInt64ToUnicodeString, (uint64_t, uint32_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))

/* Wine's ordinal, one-WCHAR-to-one-WCHAR casing (not linguistic casing). */
RTL_GATE_RETURN(uint16_t, RtlUpcaseUnicodeChar, (uint16_t), (regs.gpr[1]))
RTL_GATE_RETURN(uint16_t, RtlDowncaseUnicodeChar, (uint16_t), (regs.gpr[1]))
RTL_GATE_RETURN(uint32_t, RtlUpcaseUnicodeString, (uintptr_t, uintptr_t, uint8_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(uint32_t, RtlDowncaseUnicodeString, (uintptr_t, uintptr_t, uint8_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))

/* Canonical/compatibility normalization and Wine's form-13 mapping. */
RTL_GATE_RETURN(uint32_t, RtlNormalizeString, (uint32_t, uintptr_t, int32_t, uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9], stack_argument(40)))
RTL_GATE_RETURN(uint32_t, RtlIsNormalizedString, (uint32_t, uintptr_t, int32_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9]))

/* Byte and ULONG memory routines using checked guest addresses. */
RTL_GATE_VOID(RtlCopyMemory, (uintptr_t, uintptr_t, size_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_VOID(RtlMoveMemory, (uintptr_t, uintptr_t, size_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_VOID(RtlFillMemory, (uintptr_t, size_t, uint8_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_VOID(RtlZeroMemory, (uintptr_t, size_t), (regs.gpr[1], regs.gpr[2]))
RTL_GATE_RETURN(size_t, RtlCompareMemory, (uintptr_t, uintptr_t, size_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(size_t, RtlCompareMemoryUlong, (uintptr_t, size_t, uint32_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_VOID(RtlFillMemoryUlong, (uintptr_t, uint32_t, uint32_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))

/* Counted UTF-16 GUID parsing and guest-heap string formatting. */
RTL_GATE_RETURN(uint32_t, RtlGUIDFromString, (uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2]))
RTL_GATE_RETURN(uint32_t, RtlStringFromGUID, (uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2]))

/* LZNT1. Format and byte counts use Wine's USHORT and ULONG ABI. */
RTL_GATE_RETURN(uint32_t, RtlGetCompressionWorkSpaceSize, (uint16_t, uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(uint32_t, RtlDecompressBuffer, (uint16_t, uintptr_t, uint32_t, uintptr_t, uint32_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9], stack_argument(40), stack_argument(48)))
RTL_GATE_RETURN(uint32_t, RtlDecompressFragment, (uint16_t, uintptr_t, uint32_t, uintptr_t, uint32_t, uint32_t, uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9], stack_argument(40), stack_argument(48), stack_argument(56), stack_argument(64)))

/* Text-to-address parsing only: no socket or host DNS policy. */
RTL_GATE_RETURN(uint32_t, RtlIpv4StringToAddressA, (uintptr_t, uint8_t, uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9]))
RTL_GATE_RETURN(uint32_t, RtlIpv4StringToAddressW, (uintptr_t, uint8_t, uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9]))
RTL_GATE_RETURN(uint32_t, RtlIpv4StringToAddressExA, (uintptr_t, uint8_t, uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9]))
RTL_GATE_RETURN(uint32_t, RtlIpv4StringToAddressExW, (uintptr_t, uint8_t, uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9]))
RTL_GATE_RETURN(uint32_t, RtlIpv6StringToAddressA, (uintptr_t, uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(uint32_t, RtlIpv6StringToAddressW, (uintptr_t, uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(uint32_t, RtlIpv6StringToAddressExA, (uintptr_t, uintptr_t, uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9]))
RTL_GATE_RETURN(uint32_t, RtlIpv6StringToAddressExW, (uintptr_t, uintptr_t, uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9]))

/* Address-to-text formatting only; pointers return the terminating NUL. */
RTL_GATE_RETURN(uintptr_t, RtlIpv4AddressToStringA, (uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2]))
RTL_GATE_RETURN(uintptr_t, RtlIpv4AddressToStringW, (uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2]))
RTL_GATE_RETURN(uint32_t, RtlIpv4AddressToStringExA, (uintptr_t, uint16_t, uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9]))
RTL_GATE_RETURN(uint32_t, RtlIpv4AddressToStringExW, (uintptr_t, uint16_t, uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9]))
RTL_GATE_RETURN(uintptr_t, RtlIpv6AddressToStringA, (uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2]))
RTL_GATE_RETURN(uintptr_t, RtlIpv6AddressToStringW, (uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2]))
RTL_GATE_RETURN(uint32_t, RtlIpv6AddressToStringExA, (uintptr_t, uint32_t, uint16_t, uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9], stack_argument(40)))
RTL_GATE_RETURN(uint32_t, RtlIpv6AddressToStringExW, (uintptr_t, uint32_t, uint16_t, uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9], stack_argument(40)))

/* Guest SID data routines, with no native token, identity or access checks. */
RTL_GATE_RETURN(uint32_t, RtlAllocateAndInitializeSid, (uintptr_t, uint8_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9], stack_argument(40), stack_argument(48), stack_argument(56), stack_argument(64), stack_argument(72), stack_argument(80), stack_argument(88)))
RTL_GATE_RETURN(uint32_t, RtlFreeSid, (uintptr_t), (regs.gpr[1]))
RTL_GATE_RETURN(uint32_t, RtlLengthRequiredSid, (uint32_t), (regs.gpr[1]))
RTL_GATE_RETURN(uint32_t, RtlLengthSid, (uintptr_t), (regs.gpr[1]))
RTL_GATE_RETURN(uint32_t, RtlInitializeSid, (uintptr_t, uintptr_t, uint8_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(uintptr_t, RtlSubAuthoritySid, (uintptr_t, uint32_t), (regs.gpr[1], regs.gpr[2]))
RTL_GATE_RETURN(uintptr_t, RtlIdentifierAuthoritySid, (uintptr_t), (regs.gpr[1]))
RTL_GATE_RETURN(uintptr_t, RtlSubAuthorityCountSid, (uintptr_t), (regs.gpr[1]))
RTL_GATE_RETURN(uint32_t, RtlCopySid, (uint32_t, uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(uint8_t, RtlValidSid, (uintptr_t), (regs.gpr[1]))
RTL_GATE_RETURN(uint32_t, RtlEqualSid, (uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2]))
RTL_GATE_RETURN(uint32_t, RtlEqualPrefixSid, (uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2]))

/* Parse and use caller-owned NLS data without switching the process code pages. */
RTL_GATE_VOID(RtlInitCodePageTable, (uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2]))
RTL_GATE_VOID(RtlInitNlsTables, (uintptr_t, uintptr_t, uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9]))
RTL_GATE_RETURN(uint32_t, RtlCustomCPToUnicodeN, (uintptr_t, uintptr_t, uint32_t, uintptr_t, uintptr_t, uint32_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9], stack_argument(40), stack_argument(48)))
RTL_GATE_RETURN(uint32_t, RtlUnicodeToCustomCPN, (uintptr_t, uintptr_t, uint32_t, uintptr_t, uintptr_t, uint32_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9], stack_argument(40), stack_argument(48)))
RTL_GATE_RETURN(uint32_t, RtlUpcaseUnicodeToCustomCPN, (uintptr_t, uintptr_t, uint32_t, uintptr_t, uintptr_t, uint32_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9], stack_argument(40), stack_argument(48)))

/* Descriptor structures and offsets only; guest data never changes host access. */
RTL_GATE_RETURN(uint32_t, RtlCreateSecurityDescriptor, (uintptr_t, uint32_t), (regs.gpr[1], regs.gpr[2]))
RTL_GATE_RETURN(uint8_t, RtlValidSecurityDescriptor, (uintptr_t), (regs.gpr[1]))
RTL_GATE_RETURN(uint32_t, RtlLengthSecurityDescriptor, (uintptr_t), (regs.gpr[1]))
RTL_GATE_RETURN(uint32_t, RtlGetOwnerSecurityDescriptor, (uintptr_t, uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(uint32_t, RtlSetOwnerSecurityDescriptor, (uintptr_t, uintptr_t, uint8_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(uint32_t, RtlGetGroupSecurityDescriptor, (uintptr_t, uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(uint32_t, RtlSetGroupSecurityDescriptor, (uintptr_t, uintptr_t, uint8_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(uint32_t, RtlGetDaclSecurityDescriptor, (uintptr_t, uintptr_t, uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9]))
RTL_GATE_RETURN(uint32_t, RtlSetDaclSecurityDescriptor, (uintptr_t, uint8_t, uintptr_t, uint8_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9]))
RTL_GATE_RETURN(uint32_t, RtlGetSaclSecurityDescriptor, (uintptr_t, uintptr_t, uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9]))
RTL_GATE_RETURN(uint32_t, RtlSetSaclSecurityDescriptor, (uintptr_t, uint8_t, uintptr_t, uint8_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9]))
RTL_GATE_RETURN(uint32_t, RtlGetControlSecurityDescriptor, (uintptr_t, uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(uint32_t, RtlSetControlSecurityDescriptor, (uintptr_t, uint16_t, uint16_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))

/* Wine resolves this through the registered guest module address index. */
RTL_GATE_RETURN(uintptr_t, RtlPcToFileHeader, (uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2]))
RTL_GATE_RETURN(uintptr_t, RtlLookupFunctionTable, (uintptr_t, uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))

/* AMD64 function metadata lookup and table lifetimes, not stack unwinding. */
RTL_GATE_RETURN(uintptr_t, RtlLookupFunctionEntry, (uintptr_t, uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(uint8_t, RtlAddFunctionTable, (uintptr_t, uint32_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(uint8_t, RtlDeleteFunctionTable, (uintptr_t), (regs.gpr[1]))
RTL_GATE_RETURN(uint32_t, RtlAddGrowableFunctionTable, (uintptr_t, uintptr_t, uint32_t, uint32_t, uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9], stack_argument(40), stack_argument(48)))
RTL_GATE_VOID(RtlGrowFunctionTable, (uintptr_t, uint32_t), (regs.gpr[1], regs.gpr[2]))
RTL_GATE_VOID(RtlDeleteGrowableFunctionTable, (uintptr_t), (regs.gpr[1]))
RTL_GATE_RETURN(uint8_t, RtlInstallFunctionTableCallback, (uintptr_t, uintptr_t, uint32_t, uintptr_t, uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9], stack_argument(40), stack_argument(48)))

/* Virtual unwind of a caller-owned AMD64 CONTEXT, never a live frame restore. */
RTL_GATE_RETURN(uintptr_t, RtlVirtualUnwind, (uint32_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9], stack_argument(40), stack_argument(48), stack_argument(56), stack_argument(64)))

/* Win64 CONTEXT and CONTEXT_EX records; not execution-state operations. */
RTL_GATE_RETURN(uint64_t, RtlGetEnabledExtendedFeatures, (uint64_t), (regs.gpr[1]))
RTL_GATE_RETURN(uint32_t, RtlGetExtendedContextLength, (uint32_t, uintptr_t), (regs.gpr[1], regs.gpr[2]))
RTL_GATE_RETURN(uint32_t, RtlGetExtendedContextLength2, (uint32_t, uintptr_t, uint64_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(uint32_t, RtlInitializeExtendedContext, (uintptr_t, uint32_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(uint32_t, RtlInitializeExtendedContext2, (uintptr_t, uint32_t, uintptr_t, uint64_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9]))
RTL_GATE_RETURN(uintptr_t, RtlLocateExtendedFeature, (uintptr_t, uint32_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(uintptr_t, RtlLocateExtendedFeature2, (uintptr_t, uint32_t, uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9]))
RTL_GATE_RETURN(uintptr_t, RtlLocateLegacyContext, (uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2]))
RTL_GATE_VOID(RtlSetExtendedFeaturesMask, (uintptr_t, uint64_t), (regs.gpr[1], regs.gpr[2]))
RTL_GATE_RETURN(uint64_t, RtlGetExtendedFeaturesMask, (uintptr_t), (regs.gpr[1]))
RTL_GATE_RETURN(uint32_t, RtlCopyContext, (uintptr_t, uint32_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(uint32_t, RtlCopyExtendedContext, (uintptr_t, uint32_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))

/* Enumerate, inspect and lock the allocator's real guest heaps. */
RTL_GATE_RETURN(uint32_t, RtlGetProcessHeaps, (uint32_t, uintptr_t), (regs.gpr[1], regs.gpr[2]))
RTL_GATE_RETURN(uint8_t, RtlLockHeap, (uintptr_t), (regs.gpr[1]))
RTL_GATE_RETURN(uint8_t, RtlUnlockHeap, (uintptr_t), (regs.gpr[1]))
RTL_GATE_RETURN(uint32_t, RtlWalkHeap, (uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2]))
RTL_GATE_RETURN(uint32_t, RtlQueryHeapInformation, (uintptr_t, uint32_t, uintptr_t, size_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9], stack_argument(40)))

/* Share Wine's allocator, synchronization and loader state with the guest. */
RTL_GATE_RETURN(uint32_t, RtlDeleteCriticalSection, (uintptr_t), (regs.gpr[1]))
RTL_GATE_RETURN(uint32_t, RtlInitializeCriticalSection, (uintptr_t), (regs.gpr[1]))
RTL_GATE_VOID(RtlInitializeSListHead, (uintptr_t), (regs.gpr[1]))
RTL_GATE_RETURN(uintptr_t, RtlInterlockedFlushSList, (uintptr_t), (regs.gpr[1]))
RTL_GATE_RETURN(uintptr_t, RtlInterlockedPushEntrySList, (uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2]))
RTL_GATE_VOID(RtlInitializeSRWLock, (uintptr_t), (regs.gpr[1]))
RTL_GATE_VOID(RtlAcquireSRWLockExclusive, (uintptr_t), (regs.gpr[1]))
RTL_GATE_VOID(RtlAcquireSRWLockShared, (uintptr_t), (regs.gpr[1]))
RTL_GATE_VOID(RtlReleaseSRWLockExclusive, (uintptr_t), (regs.gpr[1]))
RTL_GATE_VOID(RtlReleaseSRWLockShared, (uintptr_t), (regs.gpr[1]))
RTL_GATE_RETURN(uint8_t, RtlTryAcquireSRWLockExclusive, (uintptr_t), (regs.gpr[1]))
RTL_GATE_VOID(RtlWakeConditionVariable, (uintptr_t), (regs.gpr[1]))
RTL_GATE_VOID(RtlWakeAllConditionVariable, (uintptr_t), (regs.gpr[1]))
RTL_GATE_RETURN(uint32_t, RtlSleepConditionVariableSRW, (uintptr_t, uintptr_t, uintptr_t, uint32_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9]))
RTL_GATE_RETURN(uint32_t, RtlRunOnceBeginInitialize, (uintptr_t, uint32_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(uint32_t, RtlRunOnceComplete, (uintptr_t, uint32_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(uint32_t, LdrAddRefDll, (uint32_t, uintptr_t), (regs.gpr[1], regs.gpr[2]))
RTL_GATE_RETURN(uint32_t, LdrDisableThreadCalloutsForDll, (uintptr_t), (regs.gpr[1]))
RTL_GATE_RETURN(uint32_t, ApiSetQueryApiSetPresenceEx, (uintptr_t, uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(uint32_t, LdrUnloadDll, (uintptr_t), (regs.gpr[1]))
RTL_GATE_RETURN(uint16_t, RtlQueryDepthSList, (uintptr_t), (regs.gpr[1]))
RTL_GATE_RETURN(uintptr_t, RtlInterlockedPopEntrySList, (uintptr_t), (regs.gpr[1]))
RTL_GATE_RETURN(uint32_t, RtlTryEnterCriticalSection, (uintptr_t), (regs.gpr[1]))
RTL_GATE_RETURN(uintptr_t, RtlActivateActivationContextUnsafeFast, (uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2]))
RTL_GATE_VOID(RtlDeactivateActivationContextUnsafeFast, (uintptr_t), (regs.gpr[1]))
RTL_GATE_VOID(RtlGetDeviceFamilyInfoEnum, (uintptr_t, uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8]))
RTL_GATE_RETURN(uint32_t, RtlConvertDeviceFamilyInfoToString, (uintptr_t, uintptr_t, uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2], regs.gpr[8], regs.gpr[9]))
RTL_GATE_RETURN(uint32_t, ApiSetQueryApiSetPresence, (uintptr_t, uintptr_t), (regs.gpr[1], regs.gpr[2]))
RTL_GATE_VOID(RtlSetBit, (uintptr_t, uint32_t), (regs.gpr[1], regs.gpr[2]))
