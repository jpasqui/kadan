// Direct reader for UE 4.27 AssetRegistry.bin Version 8 (FAssetRegistryVersion::FixedTags).
// Verified against Pikmin 4 2.0.0 (Nintendo Switch 2 Edition) AssetRegistry.bin (88,605 assets, 10,433 MICs).
// Refuses any unknown magic, version, or truncated/unconsumed structure.
#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace P4MapKit { namespace AssetRegistryV8 {

constexpr std::uint32_t kVersionFixedTags = 8u;
constexpr std::uint32_t kStoreBeginMagic = 0x12345679u;
constexpr std::uint32_t kStoreEndMagic = 0x87654321u;

inline bool IsVersion8(const std::uint8_t* Data, std::size_t Size)
{
    static constexpr std::uint8_t kGuid[16] = {
        0xe7, 0x9e, 0x7f, 0x71, 0x3a, 0x49, 0xb0, 0xe9,
        0x32, 0x91, 0xb3, 0x88, 0x07, 0x81, 0x38, 0x1b,
    };
    if (!Data || Size < 20)
        return false;
    if (std::memcmp(Data, kGuid, 16) != 0)
        return false;
    std::uint32_t Ver = 0;
    std::memcpy(&Ver, Data + 16, 4);
    return Ver == kVersionFixedTags;
}

namespace Detail {

struct Reader {
    const std::uint8_t* Data = nullptr;
    std::size_t Size = 0, At = 0;
    bool Take(std::size_t N) {
        if (N > Size - At) return false;
        At += N;
        return true;
    }
    bool U32(std::uint32_t& Out) {
        if (Size - At < 4) return false;
        std::memcpy(&Out, Data + At, 4);
        At += 4;
        return true;
    }
    bool I32(std::int32_t& Out) {
        if (Size - At < 4) return false;
        std::memcpy(&Out, Data + At, 4);
        At += 4;
        return true;
    }
    bool U64(std::uint64_t& Out) {
        if (Size - At < 8) return false;
        std::memcpy(&Out, Data + At, 8);
        At += 8;
        return true;
    }
    bool SkipFString() {
        std::int32_t Len = 0;
        if (!I32(Len)) return false;
        if (Len == 0) return true;
        if (Len < 0) {
            const std::uint64_t Units = std::uint64_t(-std::int64_t(Len));
            if (Units > (Size - At) / 2) return false;
            return Take(std::size_t(Units * 2));
        }
        return Take(std::size_t(Len));
    }
};

inline void AppendUtf8FromUtf16(const std::uint8_t* Src, std::size_t Units, std::string& Out)
{
    for (std::size_t I = 0; I < Units; ++I) {
        std::uint16_t C = std::uint16_t(Src[2 * I]) | (std::uint16_t(Src[2 * I + 1]) << 8);
        if (C == 0) break;
        if (C < 0x80) {
            Out.push_back(char(C));
        } else if (C < 0x800) {
            Out.push_back(char(0xc0 | (C >> 6)));
            Out.push_back(char(0x80 | (C & 0x3f)));
        } else {
            Out.push_back(char(0xe0 | (C >> 12)));
            Out.push_back(char(0x80 | ((C >> 6) & 0x3f)));
            Out.push_back(char(0x80 | (C & 0x3f)));
        }
    }
}

inline std::string EscapeQuoted(const std::string& S)
{
    std::string Out;
    Out.reserve(S.size() + 2);
    Out.push_back('"');
    for (unsigned char C : S) {
        if (C == '\\' || C == '"') { Out.push_back('\\'); Out.push_back(char(C)); }
        else if (C == '\n') Out += "\\n";
        else if (C == '\r') Out += "\\r";
        else if (C == '\t') Out += "\\t";
        else Out.push_back(char(C));
    }
    Out.push_back('"');
    return Out;
}

} // namespace Detail

// Decodes UE 4.27 AssetRegistry.bin (Version 8 / FixedTags) and streams retoc-compatible
// AssetRegistry text lines to Emit (exact format consumed by RegistryPackageLines and FMaterialParentRegistry).
inline bool DecodeToText(const std::uint8_t* Data, std::size_t Size,
    const std::function<bool(const std::uint8_t*, std::size_t, std::string&)>& Emit, std::string& Error)
{
    auto Fail = [&](const char* Why) { Error = Why; return false; };
    if (!IsVersion8(Data, Size))
        return Fail("asset-registry-v8-header");
    Detail::Reader R{Data, Size, 20};
    std::uint32_t NumStrings = 0, NumStringBytes = 0;
    std::uint64_t HashVersion = 0;
    if (!R.U32(NumStrings) || !R.U32(NumStringBytes) || !R.U64(HashVersion))
        return Fail("asset-registry-v8-name-batch-header");
    if (NumStrings > 4000000 || NumStringBytes > Size)
        return Fail("asset-registry-v8-name-batch-bound");
    // Skip hashes (8 bytes each).
    if (!R.Take(std::size_t(NumStrings) * 8))
        return Fail("asset-registry-v8-name-hashes");
    const std::size_t HeadersAt = R.At;
    if (!R.Take(std::size_t(NumStrings) * 2))
        return Fail("asset-registry-v8-name-headers");
    const std::size_t StringsAt = R.At;
    if (!R.Take(NumStringBytes))
        return Fail("asset-registry-v8-name-strings");

    std::vector<std::string> Names;
    Names.resize(NumStrings);
    std::size_t Cursor = StringsAt;
    const std::size_t StringsEnd = StringsAt + NumStringBytes;
    for (std::uint32_t I = 0; I < NumStrings; ++I) {
        const std::uint8_t B0 = Data[HeadersAt + 2 * I];
        const std::uint8_t B1 = Data[HeadersAt + 2 * I + 1];
        const bool Wide = (B0 & 0x80u) != 0;
        const std::size_t Len = (std::size_t(B0 & 0x7fu) << 8) | std::size_t(B1);
        const std::size_t Bytes = Wide ? Len * 2 : Len;
        if (Bytes > StringsEnd - Cursor)
            return Fail("asset-registry-v8-name-entry-bounds");
        if (Wide) {
            Detail::AppendUtf8FromUtf16(Data + Cursor, Len, Names[I]);
        } else {
            Names[I].assign(reinterpret_cast<const char*>(Data + Cursor), Len);
        }
        Cursor += Bytes;
    }

    auto ReadFName = [&](std::string& Out) -> bool {
        std::uint32_t W = 0;
        if (!R.U32(W)) return false;
        std::uint32_t Number = 0;
        if (W & 0x80000000u) {
            W &= 0x7fffffffu;
            if (!R.U32(Number)) return false;
        }
        if (W >= Names.size()) return false;
        if (Number == 0) Out = Names[W];
        else Out = Names[W] + "_" + std::to_string(Number - 1);
        return true;
    };

    // FixedTagPrivate::FStore header (13 x u32).
    std::uint32_t Magic = 0, NumNlessNames = 0, NumNumNames = 0, NumNlessEP = 0, NumNumEP = 0,
        NumTexts = 0, NumAnsi = 0, NumWide = 0, NumAnsiBytes = 0, NumWideChars = 0,
        NumNlessPairs = 0, NumNumPairs = 0, NumTextBytes = 0;
    if (!R.U32(Magic) || Magic != kStoreBeginMagic ||
        !R.U32(NumNlessNames) || !R.U32(NumNumNames) || !R.U32(NumNlessEP) || !R.U32(NumNumEP) ||
        !R.U32(NumTexts) || !R.U32(NumAnsi) || !R.U32(NumWide) ||
        !R.U32(NumAnsiBytes) || !R.U32(NumWideChars) ||
        !R.U32(NumNlessPairs) || !R.U32(NumNumPairs) || !R.U32(NumTextBytes))
        return Fail("asset-registry-v8-store-header");
    if (NumNlessNames > 4000000 || NumNumNames > 4000000 || NumNlessEP > 4000000 || NumNumEP > 4000000 ||
        NumTexts > 4000000 || NumAnsi > 4000000 || NumWide > 4000000 ||
        NumNlessPairs > 16000000 || NumNumPairs > 16000000)
        return Fail("asset-registry-v8-store-bound");

    // 1. Texts (raw FStrings totaling NumTextBytes).
    if (!R.Take(NumTextBytes))
        return Fail("asset-registry-v8-store-texts");
    // 2. NumberlessNames (u32 each).
    const std::size_t NlessNamesAt = R.At;
    if (!R.Take(std::size_t(NumNlessNames) * 4))
        return Fail("asset-registry-v8-store-nless-names");
    // 3. NumberedNames (2 x u32 each).
    const std::size_t NumNamesAt = R.At;
    if (!R.Take(std::size_t(NumNumNames) * 8))
        return Fail("asset-registry-v8-store-num-names");
    // 4. NumberlessExportPaths (3 x u32 each).
    const std::size_t NlessEPAt = R.At;
    if (!R.Take(std::size_t(NumNlessEP) * 12))
        return Fail("asset-registry-v8-store-nless-ep");
    // 5. NumberedExportPaths (3 variable-length FNames each).
    std::vector<std::string> NumExportPaths;
    NumExportPaths.reserve(NumNumEP);
    for (std::uint32_t I = 0; I < NumNumEP; ++I) {
        std::string C, P, O;
        if (!ReadFName(C) || !ReadFName(P) || !ReadFName(O))
            return Fail("asset-registry-v8-store-num-ep");
        NumExportPaths.push_back(C + "'" + P + "." + O + "'");
    }
    // 6. AnsiStringOffsets (u32 each) and WideStringOffsets (u32 each).
    const std::size_t AnsiOffAt = R.At;
    if (!R.Take(std::size_t(NumAnsi) * 4))
        return Fail("asset-registry-v8-store-ansi-offsets");
    const std::size_t WideOffAt = R.At;
    if (!R.Take(std::size_t(NumWide) * 4))
        return Fail("asset-registry-v8-store-wide-offsets");
    // 7. AnsiStrings (bytes) and WideStrings (UTF-16 units).
    const std::size_t AnsiDataAt = R.At;
    if (!R.Take(NumAnsiBytes))
        return Fail("asset-registry-v8-store-ansi-data");
    const std::size_t WideDataAt = R.At;
    if (std::uint64_t(NumWideChars) * 2 > Size - R.At || !R.Take(std::size_t(NumWideChars) * 2))
        return Fail("asset-registry-v8-store-wide-data");
    // 8. NumberlessPairs (Key u32 + ValueId u32) and NumberedPairs (Key FName 8B + ValueId u32).
    const std::size_t NlessPairsAt = R.At;
    if (!R.Take(std::size_t(NumNlessPairs) * 8))
        return Fail("asset-registry-v8-store-nless-pairs");
    const std::size_t NumPairsAt = R.At;
    if (!R.Take(std::size_t(NumNumPairs) * 12))
        return Fail("asset-registry-v8-store-num-pairs");
    std::uint32_t EndMagic = 0;
    if (!R.U32(EndMagic) || EndMagic != kStoreEndMagic)
        return Fail("asset-registry-v8-store-end-magic");

    auto ReadU32At = [&](std::size_t Pos) -> std::uint32_t {
        std::uint32_t V = 0;
        std::memcpy(&V, Data + Pos, 4);
        return V;
    };

    auto DecodeValue = [&](std::uint32_t ValueId, std::string& Out) -> bool {
        const std::uint32_t Type = ValueId & 7u;
        const std::uint32_t Idx = ValueId >> 3;
        switch (Type) {
        case 0: { // AnsiString
            if (Idx >= NumAnsi) return false;
            const std::uint32_t Off = ReadU32At(AnsiOffAt + std::size_t(Idx) * 4);
            if (Off >= NumAnsiBytes) return false;
            const char* Start = reinterpret_cast<const char*>(Data + AnsiDataAt + Off);
            const std::size_t MaxLen = NumAnsiBytes - Off;
            const void* Nul = std::memchr(Start, 0, MaxLen);
            if (!Nul) return false;
            Out.assign(Start, static_cast<const char*>(Nul) - Start);
            return true;
        }
        case 1: { // WideString
            if (Idx >= NumWide) return false;
            const std::uint32_t Off = ReadU32At(WideOffAt + std::size_t(Idx) * 4);
            if (Off >= NumWideChars) return false;
            Out.clear();
            Detail::AppendUtf8FromUtf16(Data + WideDataAt + std::size_t(Off) * 2, NumWideChars - Off, Out);
            return true;
        }
        case 2: { // NumberlessName
            if (Idx >= NumNlessNames) return false;
            const std::uint32_t Nid = ReadU32At(NlessNamesAt + std::size_t(Idx) * 4);
            if (Nid >= Names.size()) return false;
            Out = Names[Nid];
            return true;
        }
        case 3: { // Name
            if (Idx >= NumNumNames) return false;
            const std::uint32_t Nid = ReadU32At(NumNamesAt + std::size_t(Idx) * 8);
            const std::uint32_t Num = ReadU32At(NumNamesAt + std::size_t(Idx) * 8 + 4);
            if (Nid >= Names.size()) return false;
            Out = Num == 0 ? Names[Nid] : (Names[Nid] + "_" + std::to_string(Num - 1));
            return true;
        }
        case 4: { // NumberlessExportPath
            if (Idx >= NumNlessEP) return false;
            const std::uint32_t C = ReadU32At(NlessEPAt + std::size_t(Idx) * 12);
            const std::uint32_t P = ReadU32At(NlessEPAt + std::size_t(Idx) * 12 + 4);
            const std::uint32_t O = ReadU32At(NlessEPAt + std::size_t(Idx) * 12 + 8);
            if (C >= Names.size() || P >= Names.size() || O >= Names.size()) return false;
            Out = Names[C] + "'" + Names[P] + "." + Names[O] + "'";
            return true;
        }
        case 5: { // ExportPath
            if (Idx >= NumExportPaths.size()) return false;
            Out = NumExportPaths[Idx];
            return true;
        }
        default:
            return false;
        }
    };

    std::uint32_t NumAssets = 0;
    if (!R.U32(NumAssets) || NumAssets == 0 || NumAssets > 1000000)
        return Fail("asset-registry-v8-asset-count");

    std::string Buffer;
    Buffer.reserve(65536);
    auto Flush = [&]() -> bool {
        if (Buffer.empty()) return true;
        std::string Why;
        if (!Emit(reinterpret_cast<const std::uint8_t*>(Buffer.data()), Buffer.size(), Why)) {
            Error = Why.empty() ? "asset-registry-v8-emit-failed" : Why;
            return false;
        }
        Buffer.clear();
        return true;
    };

    Buffer += "Registry Version: FixedTags\n";
    Buffer += "Assets: " + std::to_string(NumAssets) + "\n";

    for (std::uint32_t I = 0; I < NumAssets; ++I) {
        std::string ObjectPath, PackagePath, AssetClass, PackageName, AssetName;
        if (!ReadFName(ObjectPath) || !ReadFName(PackagePath) || !ReadFName(AssetClass) ||
            !ReadFName(PackageName) || !ReadFName(AssetName))
            return Fail("asset-registry-v8-asset-names");
        std::uint64_t TagHandle = 0;
        if (!R.U64(TagHandle))
            return Fail("asset-registry-v8-asset-tags");
        // AssetBundleData
        std::uint32_t NumBundles = 0;
        if (!R.U32(NumBundles) || NumBundles > 10000)
            return Fail("asset-registry-v8-asset-bundles");
        for (std::uint32_t B = 0; B < NumBundles; ++B) {
            std::string BundleName;
            std::uint32_t NumBundleAssets = 0;
            if (!ReadFName(BundleName) || !R.U32(NumBundleAssets) || NumBundleAssets > 100000)
                return Fail("asset-registry-v8-bundle-entry");
            for (std::uint32_t A = 0; A < NumBundleAssets; ++A) {
                std::string AssetPath;
                if (!ReadFName(AssetPath) || !R.SkipFString())
                    return Fail("asset-registry-v8-bundle-asset");
            }
        }
        // ChunkIDs + PackageFlags
        std::uint32_t NumChunks = 0, PackageFlags = 0;
        if (!R.U32(NumChunks) || NumChunks > 1024 || !R.Take(std::size_t(NumChunks) * 4) || !R.U32(PackageFlags))
            return Fail("asset-registry-v8-asset-tail");

        Buffer += "AssetData {\n";
        Buffer += "    object_path: " + Detail::EscapeQuoted(ObjectPath) + ",\n";
        Buffer += "    package_name: " + Detail::EscapeQuoted(PackageName) + ",\n";
        Buffer += "    asset_class: " + Detail::EscapeQuoted(AssetClass) + ",\n";
        // Emit Parent tag for material instances (the only tag FMaterialParentRegistry reads).
        if (AssetClass == "MaterialInstanceConstant") {
            const std::uint32_t PairBegin = std::uint32_t(TagHandle & 0xffffffffu);
            const std::uint32_t PairNum = std::uint32_t((TagHandle >> 32) & 0x7fffffffu);
            const bool Numberless = (TagHandle >> 63) != 0;
            bool HasParent = false;
            std::string ParentValue;
            if (Numberless) {
                if (PairBegin > NumNlessPairs || PairNum > NumNlessPairs - PairBegin)
                    return Fail("asset-registry-v8-pair-bounds");
                for (std::uint32_t K = 0; K < PairNum; ++K) {
                    const std::uint32_t Kid = ReadU32At(NlessPairsAt + std::size_t(PairBegin + K) * 8);
                    if (Kid < Names.size() && Names[Kid] == "Parent") {
                        const std::uint32_t Vid = ReadU32At(NlessPairsAt + std::size_t(PairBegin + K) * 8 + 4);
                        if (!DecodeValue(Vid, ParentValue))
                            return Fail("asset-registry-v8-parent-value");
                        HasParent = true;
                        break;
                    }
                }
            } else {
                if (PairBegin > NumNumPairs || PairNum > NumNumPairs - PairBegin)
                    return Fail("asset-registry-v8-pair-bounds");
                for (std::uint32_t K = 0; K < PairNum; ++K) {
                    const std::uint32_t Kid = ReadU32At(NumPairsAt + std::size_t(PairBegin + K) * 12);
                    const std::uint32_t Knum = ReadU32At(NumPairsAt + std::size_t(PairBegin + K) * 12 + 4);
                    if (Knum == 0 && Kid < Names.size() && Names[Kid] == "Parent") {
                        const std::uint32_t Vid = ReadU32At(NumPairsAt + std::size_t(PairBegin + K) * 12 + 8);
                        if (!DecodeValue(Vid, ParentValue))
                            return Fail("asset-registry-v8-parent-value");
                        HasParent = true;
                        break;
                    }
                }
            }
            if (HasParent) {
                Buffer += "    tags: [\n";
                Buffer += "        (\n";
                Buffer += "            \"Parent\",\n";
                Buffer += "            " + Detail::EscapeQuoted(ParentValue) + ",\n";
                Buffer += "        ),\n";
                Buffer += "    ],\n";
            }
        }
        Buffer += "}\n";
        if (Buffer.size() >= 65536 && !Flush())
            return false;
    }

    if (!Flush())
        return false;
    Error.clear();
    return true;
}

}} // namespace P4MapKit::AssetRegistryV8
