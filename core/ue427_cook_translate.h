// Translates UE 4.26 cooked packages whose native binary tails differ in UE 4.27 (Pikmin 4 Switch 2 Edition):
// - UMapBuildDataRegistry (*_BuiltData): UE 4.27 adds one 4-byte zero word after VirtualTexture in every FLightMap2D.
// - USkeletalMesh: UE 4.27 adds one 4-byte zero word (RayTracingData count) at the end of every LOD's buffer stream
//   and includes it in BuffersSize.
// Verified empirically against Pikmin 4 2.0.0 (Nintendo Switch 2 Edition) packages extracted via retoc --version UE4_27.
#pragma once
#include "cooked_export_rebuild.h"
#include "lighting_registry.h"
#include "skinned_native.h"
#include "texture_payload.h"
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace P4MapKit { namespace UE427 {

using Bytes = std::vector<std::uint8_t>;

namespace Detail {

inline void Put32(Bytes& B, std::size_t At, std::uint32_t V)
{
    for (unsigned I = 0; I < 4; ++I) B[At + I] = std::uint8_t(V >> (8 * I));
}

inline void Put64(Bytes& B, std::size_t At, std::uint64_t V)
{
    for (unsigned I = 0; I < 8; ++I) B[At + I] = std::uint8_t(V >> (8 * I));
}

inline std::uint64_t Get64(const Bytes& B, std::size_t At)
{
    std::uint64_t V = 0;
    for (unsigned I = 0; I < 8; ++I) V |= std::uint64_t(B[At + I]) << (8 * I);
    return V;
}

inline bool KnownTextureLayout(const std::string& Fmt, FTexturePixelLayout& Out)
{
    Out.Name = Fmt;
    Out.BlockZ = 1;
    if (Fmt == "PF_DXT1" || Fmt == "PF_BC4") { Out.BlockX = 4; Out.BlockY = 4; Out.Bytes = 8; return true; }
    if (Fmt == "PF_DXT5" || Fmt == "PF_BC5" || Fmt == "PF_BC6H" || Fmt == "PF_BC7") {
        Out.BlockX = 4; Out.BlockY = 4; Out.Bytes = 16; return true;
    }
    if (Fmt == "PF_B8G8R8A8" || Fmt == "PF_R8G8B8A8") { Out.BlockX = 1; Out.BlockY = 1; Out.Bytes = 4; return true; }
    if (Fmt == "PF_FloatRGBA") { Out.BlockX = 1; Out.BlockY = 1; Out.Bytes = 8; return true; }
    if (Fmt == "PF_A32B32G32R32F") { Out.BlockX = 1; Out.BlockY = 1; Out.Bytes = 16; return true; }
    if (Fmt == "PF_G8") { Out.BlockX = 1; Out.BlockY = 1; Out.Bytes = 1; return true; }
    if (Fmt == "PF_G16") { Out.BlockX = 1; Out.BlockY = 1; Out.Bytes = 2; return true; }
    if (Fmt == "PF_ASTC_4x4") { Out.BlockX = 4; Out.BlockY = 4; Out.Bytes = 16; return true; }
    if (Fmt == "PF_ASTC_6x6") { Out.BlockX = 6; Out.BlockY = 6; Out.Bytes = 16; return true; }
    if (Fmt == "PF_ASTC_8x8") { Out.BlockX = 8; Out.BlockY = 8; Out.Bytes = 16; return true; }
    if (Fmt == "PF_ASTC_10x10") { Out.BlockX = 10; Out.BlockY = 10; Out.Bytes = 16; return true; }
    if (Fmt == "PF_ASTC_12x12") { Out.BlockX = 12; Out.BlockY = 12; Out.Bytes = 16; return true; }
    return false;
}

inline bool IsTextureClass(const std::string& Cls)
{
    return Cls == "/Script/Engine.Texture2D" || Cls == "/Script/Engine.LightMapTexture2D" ||
           Cls == "/Script/Engine.ShadowMapTexture2D" || Cls == "/Script/Engine.TextureCube";
}

// Shifts absolute file offsets (SkipOffset and inline/non-rebased in-body FByteBulkData offsets) inside a
// cooked Texture export that moved by Delta bytes inside .uexp.
inline bool ShiftCookedTextureExport(const FPackageInventory& Pkg, const Bytes& Body, std::size_t ExportIndex,
    const FByteBulkContext& Ctx, std::int64_t Delta, Bytes& OutExport, std::string& Error)
{
    const auto& Ex = Pkg.Exports[ExportIndex];
    std::string Cls;
    if (!Pkg.Reference(Ex.Class, Cls) || !IsTextureClass(Cls)) {
        Error = "ue427-builtdata-unexpected-shifted-export-class";
        return false;
    }
    const auto Props = ReadPropertyEnvelopes(Body, Pkg.Names, Ex.Offset, Ex.Offset + Ex.Size);
    if (!Props.Error.Code.empty()) { Error = Props.Error.Code; return false; }
    FByteReader R(Body, Props.End, Ex.Offset + Ex.Size);
    FTextureNativePayload Tex;
    const ETextureShape Shape = Cls == "/Script/Engine.TextureCube" ? ETextureShape::Cube : ETextureShape::Plane;
    if (!ReadCookedTexturePayload(R, Pkg.Names, Shape, Cls == "/Script/Engine.LightMapTexture2D", Ctx, KnownTextureLayout, Tex)) {
        Error = R.Error.Code;
        return false;
    }
    Bytes Rewritten(Body.begin() + Ex.Offset, Body.begin() + Ex.Offset + Ex.Size);
    for (const auto& Platform : Tex.Platforms) {
        const std::size_t SkipRel = Platform.Start - Ex.Offset;
        if (SkipRel + 8 > Rewritten.size()) { Error = "ue427-texture-skip-bounds"; return false; }
        const std::int64_t NewSkip = Platform.SkipOffset + Delta;
        if (NewSkip < 0) { Error = "ue427-texture-skip-negative"; return false; }
        Put64(Rewritten, SkipRel, std::uint64_t(NewSkip));
        for (const auto& Mip : Platform.Mips) {
            const auto& H = Mip.Bulk.Header;
            const bool Separate = (H.Flags & BulkSeparate) != 0;
            const bool AtEnd = (H.Flags & BulkAtEnd) != 0;
            const bool Unused = (H.Flags & BulkUnused) != 0 || (H.Count == 0 && H.Size == 0);
            if (Unused || Separate) continue;
            // Inline bulk data (not AtEnd) or in-body AtEnd with BulkNoFixup stores absolute file offset.
            if (!AtEnd || (H.Flags & BulkNoFixup)) {
                const bool Size64 = (H.Flags & BulkSize64) != 0;
                const std::size_t OffRel = (H.Start - Ex.Offset) + (Size64 ? 20u : 12u);
                if (OffRel + 8 > Rewritten.size()) { Error = "ue427-texture-bulk-offset-bounds"; return false; }
                const std::int64_t OldOff = std::int64_t(Get64(Rewritten, OffRel));
                const std::int64_t NewOff = OldOff + Delta;
                if (NewOff < 0) { Error = "ue427-texture-bulk-offset-negative"; return false; }
                Put64(Rewritten, OffRel, std::uint64_t(NewOff));
            }
        }
    }
    OutExport = std::move(Rewritten);
    return true;
}

} // namespace Detail

// Translates a UE 4.26 cooked package containing UMapBuildDataRegistry exports to UE 4.27.
inline bool TranslateBuiltDataPackageToUE427(const Bytes& Header, const Bytes& Body, std::int64_t UbulkSize,
    Bytes& OutHeader, Bytes& OutBody, bool& Changed, std::string& Error)
{
    Changed = false;
    const auto Pkg = ReadPackage(Header, Body);
    if (!Pkg.Error.Code.empty()) { Error = Pkg.Error.Code; return false; }

    auto Resolve = [&](std::int32_t Idx, std::string& Obj, std::string& Cls) -> bool {
        if (Idx <= 0 || std::size_t(Idx) > Pkg.Exports.size()) return false;
        Obj = Pkg.Package + "." + Pkg.Exports[std::size_t(Idx - 1)].Name;
        return Pkg.Reference(Pkg.Exports[std::size_t(Idx - 1)].Class, Cls);
    };

    std::map<std::size_t, Bytes> Replacements;
    std::int64_t RunningDelta = 0;
    std::vector<std::pair<std::size_t, std::size_t>> Order;
    for (std::size_t I = 0; I < Pkg.Exports.size(); ++I) Order.emplace_back(Pkg.Exports[I].Offset, I);
    std::sort(Order.begin(), Order.end());

    FByteBulkContext Ctx;
    Ctx.FileSizes[0] = std::int64_t(Body.size());
    Ctx.FileSizes[1] = UbulkSize;
    Ctx.HeaderSize = Header.size();
    Ctx.BulkStart = Pkg.BulkDataStartOffset;
    Ctx.HasBulkStart = Pkg.HasBulkDataStartOffset;
    Ctx.RebasedSidecarOffsets = true;

    for (const auto& Item : Order) {
        const std::size_t I = Item.second;
        const auto& Ex = Pkg.Exports[I];
        std::string Cls;
        if (!Pkg.Reference(Ex.Class, Cls)) continue;
        if (Cls == "/Script/Engine.MapBuildDataRegistry") {
            const auto Props = ReadPropertyEnvelopes(Body, Pkg.Names, Ex.Offset, Ex.Offset + Ex.Size);
            if (!Props.Error.Code.empty()) { Error = Props.Error.Code; return false; }
            FReadError Err;
            // Already UE 4.27? Leave unchanged.
            LightingRegistry::Registry Already;
            if (LightingRegistry::Read(Body, Props.End, Ex.Offset + Ex.Size, Resolve, Already, Err,
                    LightingRegistry::Format::UE427))
                continue;
            Bytes NewTail;
            if (!LightingRegistry::TranslateTailToUE427(Body, Props.End, Ex.Offset + Ex.Size, Resolve, NewTail, Err)) {
                Error = Err.Code;
                return false;
            }
            if (NewTail.size() == (Ex.Offset + Ex.Size - Props.End))
                continue;
            Bytes NewExport(Body.begin() + Ex.Offset, Body.begin() + Props.End);
            NewExport.insert(NewExport.end(), NewTail.begin(), NewTail.end());
            RunningDelta += std::int64_t(NewExport.size()) - std::int64_t(Ex.Size);
            Replacements[I] = std::move(NewExport);
        } else if (RunningDelta != 0) {
            // An export after a grown registry moved by RunningDelta bytes in .uexp.
            if (Detail::IsTextureClass(Cls)) {
                Bytes Shifted;
                if (!Detail::ShiftCookedTextureExport(Pkg, Body, I, Ctx, RunningDelta, Shifted, Error))
                    return false;
                Replacements[I] = std::move(Shifted);
            } else if (Cls != "/Script/CoreUObject.MetaData" && Cls != "/Script/CoreUObject.ObjectRedirector") {
                Error = "ue427-builtdata-unsupported-export-after-registry: " + Cls;
                return false;
            }
        }
    }

    if (Replacements.empty()) {
        OutHeader = Header;
        OutBody = Body;
        Error.clear();
        return true;
    }

    Export::RewrittenPackage Rebuilt;
    if (!Export::RebuildCookedExports(Header, Body, Pkg.Names, Replacements, Rebuilt, Error))
        return false;

    // Verify every MapBuildDataRegistry export reads back as valid UE 4.27.
    const auto After = ReadPackage(Rebuilt.Header, Rebuilt.Body);
    if (!After.Error.Code.empty()) { Error = After.Error.Code; return false; }
    for (std::size_t I = 0; I < After.Exports.size(); ++I) {
        std::string Cls;
        if (!After.Reference(After.Exports[I].Class, Cls) || Cls != "/Script/Engine.MapBuildDataRegistry") continue;
        const auto Props = ReadPropertyEnvelopes(Rebuilt.Body, After.Names, After.Exports[I].Offset,
            After.Exports[I].Offset + After.Exports[I].Size);
        if (!Props.Error.Code.empty()) { Error = Props.Error.Code; return false; }
        LightingRegistry::Registry CheckReg;
        FReadError Err;
        if (!LightingRegistry::Read(Rebuilt.Body, Props.End, After.Exports[I].Offset + After.Exports[I].Size,
                Resolve, CheckReg, Err, LightingRegistry::Format::UE427)) {
            Error = "ue427-builtdata-readback: " + Err.Code;
            return false;
        }
    }

    OutHeader = std::move(Rebuilt.Header);
    OutBody = std::move(Rebuilt.Body);
    Changed = true;
    Error.clear();
    return true;
}

// Translates a UE 4.26 cooked package containing USkeletalMesh exports to UE 4.27 by appending each LOD's
// 4-byte zero RayTracingData count and incrementing BuffersSize by 4.
inline bool TranslateSkeletalMeshPackageToUE427(const Bytes& Header, const Bytes& Body,
    Bytes& OutHeader, Bytes& OutBody, bool& Changed, std::string& Error)
{
    Changed = false;
    const auto Pkg = ReadPackage(Header, Body);
    if (!Pkg.Error.Code.empty()) { Error = Pkg.Error.Code; return false; }

    std::map<std::size_t, Bytes> Replacements;
    for (std::size_t I = 0; I < Pkg.Exports.size(); ++I) {
        const auto& Ex = Pkg.Exports[I];
        std::string Cls;
        if (!Pkg.Reference(Ex.Class, Cls) || Cls != "/Script/Engine.SkeletalMesh") continue;
        const auto Props = ReadPropertyEnvelopes(Body, Pkg.Names, Ex.Offset, Ex.Offset + Ex.Size);
        if (!Props.Error.Code.empty()) { Error = Props.Error.Code; return false; }
        bool HasColors = false;
        for (const auto& P : Props.Properties)
            if (P.Name == "bHasVertexColors" && P.BoolValue) HasColors = true;
        FSkeletalMeshNative Mesh;
        FReadError Err;
        if (!ReadSkeletalMeshNative(Body, Props.End, Ex.Offset + Ex.Size, Pkg.Names, HasColors, Mesh, Err)) {
            Error = "ue427-skeletal-read: " + Err.Code;
            return false;
        }
        bool NeedsPatch = false;
        for (const auto& L : Mesh.LODs)
            if (!L.HasUE427RayTracingTail) NeedsPatch = true;
        if (!NeedsPatch) continue;

        Bytes NewExport;
        NewExport.reserve(Ex.Size + Mesh.LODs.size() * 4);
        std::size_t Cursor = Ex.Offset;
        for (const auto& L : Mesh.LODs) {
            if (L.HasUE427RayTracingTail) continue;
            if (L.BuffersSizeOffset < Cursor || L.StreamEndOffset < L.BuffersSizeOffset + 4 ||
                L.StreamEndOffset > Ex.Offset + Ex.Size) {
                Error = "ue427-skeletal-offset-bounds";
                return false;
            }
            NewExport.insert(NewExport.end(), Body.begin() + Cursor, Body.begin() + L.BuffersSizeOffset);
            const std::size_t SizeAt = NewExport.size();
            NewExport.resize(SizeAt + 4);
            Detail::Put32(NewExport, SizeAt, L.BuffersSize + 4u);
            NewExport.insert(NewExport.end(), Body.begin() + L.BuffersSizeOffset + 4, Body.begin() + L.StreamEndOffset);
            NewExport.insert(NewExport.end(), 4, 0);
            Cursor = L.StreamEndOffset;
        }
        NewExport.insert(NewExport.end(), Body.begin() + Cursor, Body.begin() + Ex.Offset + Ex.Size);

        // Verify the rewritten SkeletalMesh export reads back with HasUE427RayTracingTail == true on every LOD.
        const std::size_t RelTail = Props.End - Ex.Offset;
        FSkeletalMeshNative Verify;
        if (!ReadSkeletalMeshNative(NewExport, RelTail, NewExport.size(), Pkg.Names, HasColors, Verify, Err)) {
            Error = "ue427-skeletal-readback: " + Err.Code;
            return false;
        }
        for (const auto& L : Verify.LODs)
            if (!L.HasUE427RayTracingTail) { Error = "ue427-skeletal-readback-tail-missing"; return false; }

        Replacements[I] = std::move(NewExport);
    }

    if (Replacements.empty()) {
        OutHeader = Header;
        OutBody = Body;
        Error.clear();
        return true;
    }

    // Refuse if any export after a patched SkeletalMesh could hold absolute inline bulk offsets.
    std::size_t EarliestPatch = Body.size();
    for (const auto& R : Replacements) EarliestPatch = std::min(EarliestPatch, Pkg.Exports[R.first].Offset);
    for (std::size_t I = 0; I < Pkg.Exports.size(); ++I) {
        if (Replacements.count(I) || Pkg.Exports[I].Offset <= EarliestPatch) continue;
        std::string Cls;
        if (Pkg.Reference(Pkg.Exports[I].Class, Cls) && Detail::IsTextureClass(Cls)) {
            Error = "ue427-skeletal-texture-after-mesh";
            return false;
        }
    }

    Export::RewrittenPackage Rebuilt;
    if (!Export::RebuildCookedExports(Header, Body, Pkg.Names, Replacements, Rebuilt, Error))
        return false;
    OutHeader = std::move(Rebuilt.Header);
    OutBody = std::move(Rebuilt.Body);
    Changed = true;
    Error.clear();
    return true;
}

// Renames UE 4.26 TextureCompressionSettings::TC_ReflectionCapture to UE 4.27's TC_EncodedReflectionCapture
// in the NameMap, shifting every cooked texture export's absolute SkipOffset / inline bulk offsets by the
// resulting header growth.
inline bool TranslateCompressionNamesToUE427(const Bytes& Header, const Bytes& Body, std::int64_t UbulkSize,
    Bytes& OutHeader, Bytes& OutBody, bool& Changed, std::string& Error)
{
    Changed = false;
    const auto Pkg = ReadPackage(Header, Body);
    if (!Pkg.Error.Code.empty()) { Error = Pkg.Error.Code; return false; }
    bool HasOld = false;
    for (const auto& N : Pkg.Names)
        if (N == "TC_ReflectionCapture") { HasOld = true; break; }
    if (!HasOld) {
        OutHeader = Header;
        OutBody = Body;
        Error.clear();
        return true;
    }
    Export::RewrittenPackage Renamed;
    if (!Export::RewriteCookedNames(Header, Body, {{"TC_ReflectionCapture", "TC_EncodedReflectionCapture"}},
            Renamed, Error))
        return false;
    const std::int64_t HeaderDelta = std::int64_t(Renamed.Header.size()) - std::int64_t(Header.size());
    if (HeaderDelta == 0) {
        OutHeader = std::move(Renamed.Header);
        OutBody = std::move(Renamed.Body);
        Changed = Renamed.Changed;
        Error.clear();
        return true;
    }
    const auto AfterRename = ReadPackage(Renamed.Header, Renamed.Body);
    if (!AfterRename.Error.Code.empty()) { Error = AfterRename.Error.Code; return false; }
    FByteBulkContext Ctx;
    Ctx.FileSizes[0] = std::int64_t(Body.size());
    Ctx.FileSizes[1] = UbulkSize;
    Ctx.HeaderSize = Header.size();
    Ctx.BulkStart = Pkg.BulkDataStartOffset;
    Ctx.HasBulkStart = Pkg.HasBulkDataStartOffset;
    Ctx.RebasedSidecarOffsets = true;
    std::map<std::size_t, Bytes> Shifted;
    for (std::size_t I = 0; I < AfterRename.Exports.size(); ++I) {
        std::string Cls;
        if (!AfterRename.Reference(AfterRename.Exports[I].Class, Cls) || !Detail::IsTextureClass(Cls))
            continue;
        Bytes Fixed;
        if (!Detail::ShiftCookedTextureExport(AfterRename, Renamed.Body, I, Ctx, HeaderDelta, Fixed, Error))
            return false;
        Shifted[I] = std::move(Fixed);
    }
    if (Shifted.empty()) {
        OutHeader = std::move(Renamed.Header);
        OutBody = std::move(Renamed.Body);
        Changed = true;
        Error.clear();
        return true;
    }
    Export::RewrittenPackage Final;
    if (!Export::RebuildCookedExports(Renamed.Header, Renamed.Body, AfterRename.Names, Shifted, Final, Error))
        return false;
    OutHeader = std::move(Final.Header);
    OutBody = std::move(Final.Body);
    Changed = true;
    Error.clear();
    return true;
}

// Translates any UE 4.26 cooked package that needs UE 4.27 adjustments (BuiltData, SkeletalMesh, or
// renamed UE 4.27 texture compression settings).
inline bool TranslateCookedPackageToUE427(const Bytes& Header, const Bytes& Body, std::int64_t UbulkSize,
    Bytes& OutHeader, Bytes& OutBody, bool& Changed, std::string& Error)
{
    Changed = false;
    const auto Pkg = ReadPackageHeader(Header, Body.size());
    if (!Pkg.Error.Code.empty()) { Error = Pkg.Error.Code; return false; }
    bool HasBuiltData = false, HasSkeletal = false, HasOldCompression = false;
    for (const auto& Ex : Pkg.Exports) {
        std::string Cls;
        if (!Pkg.Reference(Ex.Class, Cls)) continue;
        if (Cls == "/Script/Engine.MapBuildDataRegistry") HasBuiltData = true;
        else if (Cls == "/Script/Engine.SkeletalMesh") HasSkeletal = true;
    }
    for (const auto& N : Pkg.Names)
        if (N == "TC_ReflectionCapture") { HasOldCompression = true; break; }
    Bytes CurH = Header, CurB = Body;
    if (HasBuiltData) {
        Bytes NextH, NextB;
        bool StepChanged = false;
        if (!TranslateBuiltDataPackageToUE427(CurH, CurB, UbulkSize, NextH, NextB, StepChanged, Error))
            return false;
        if (StepChanged) { CurH = std::move(NextH); CurB = std::move(NextB); Changed = true; }
    }
    if (HasSkeletal) {
        Bytes NextH, NextB;
        bool StepChanged = false;
        if (!TranslateSkeletalMeshPackageToUE427(CurH, CurB, NextH, NextB, StepChanged, Error))
            return false;
        if (StepChanged) { CurH = std::move(NextH); CurB = std::move(NextB); Changed = true; }
    }
    if (HasOldCompression) {
        Bytes NextH, NextB;
        bool StepChanged = false;
        if (!TranslateCompressionNamesToUE427(CurH, CurB, UbulkSize, NextH, NextB, StepChanged, Error))
            return false;
        if (StepChanged) { CurH = std::move(NextH); CurB = std::move(NextB); Changed = true; }
    }
    OutHeader = std::move(CurH);
    OutBody = std::move(CurB);
    Error.clear();
    return true;
}

}} // namespace P4MapKit::UE427
