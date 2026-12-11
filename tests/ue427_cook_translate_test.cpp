// Host test for UE 4.26 <-> UE 4.27 MapBuildDataRegistry lighting translation (core/lighting_registry.h)
// and UE 4.27 SkeletalMesh / BuiltData package translation (core/ue427_cook_translate.h).
#include "../core/lighting_registry.h"
#include "../core/ue427_cook_translate.h"
#include <cstdlib>
#include <iostream>
#include <vector>

using namespace P4MapKit;

static void Check(bool Good, const char* What)
{
    if (!Good) { std::cerr << "ue427_cook_translate_test failed: " << What << "\n"; std::exit(1); }
}

static void Put32(std::vector<std::uint8_t>& B, std::uint32_t V)
{
    for (unsigned I = 0; I < 4; ++I) B.push_back(std::uint8_t(V >> (8 * I)));
}

static void PutFloat(std::vector<std::uint8_t>& B, float V)
{
    std::uint32_t Bits = 0;
    std::memcpy(&Bits, &V, 4);
    Put32(B, Bits);
}

static LightingRegistry::Bytes MakeMinimalRegistryTail(bool UE427)
{
    LightingRegistry::Bytes B;
    Put32(B, 0);          // HasGuid = 0
    B.push_back(1);       // Strip Global = 1
    B.push_back(0);       // Strip Class = 0
    Put32(B, 1);          // 1 MeshBuildData
    Put32(B, 1); Put32(B, 2); Put32(B, 3); Put32(B, 4); // Mesh GUID
    Put32(B, 2);          // LightMap2D kind = 2
    Put32(B, 0);          // 0 light guids
    Put32(B, 0); Put32(B, 0); Put32(B, 0); Put32(B, 0); // 4 null textures
    for (int I = 0; I < 32; ++I) PutFloat(B, 0.f);      // Scale[4][4] + Add[4][4]
    for (int I = 0; I < 4; ++I) PutFloat(B, 1.f);       // CoordScale[2] + CoordBias[2]
    for (int I = 0; I < 4; ++I) Put32(B, 0);            // Channels[4]
    for (int I = 0; I < 4; ++I) PutFloat(B, 1.f);       // Penumbra[4]
    Put32(B, 0);          // VirtualTexture = 0
    if (UE427) Put32(B, 0); // UE 4.27 extra zero word!
    Put32(B, 0);          // ShadowMap kind = 0
    Put32(B, 0);          // IrrelevantLights = 0
    Put32(B, 16); Put32(B, 0); // PerInstanceLightmapData: elemSize=16, count=0
    Put32(B, 0);          // LightVolumes = 0
    Put32(B, 0);          // VolumetricLightmaps = 0
    Put32(B, 0);          // Lights = 0
    Put32(B, 0);          // Reflections = 0
    Put32(B, 0);          // Skies = 0
    return B;
}

int main()
{
    auto Resolve = [](std::int32_t, std::string&, std::string&) { return false; };
    const auto Tail426 = MakeMinimalRegistryTail(false);
    const auto Tail427 = MakeMinimalRegistryTail(true);
    Check(Tail427.size() == Tail426.size() + 4, "UE 4.27 tail has 4 extra bytes per FLightMap2D");

    LightingRegistry::Registry Reg426, Reg427;
    FReadError Err;
    Check(LightingRegistry::Read(Tail426, 0, Tail426.size(), Resolve, Reg426, Err, LightingRegistry::Format::UE426),
          "reads UE 4.26 tail");
    Check(!LightingRegistry::Read(Tail427, 0, Tail427.size(), Resolve, Reg426, Err, LightingRegistry::Format::UE426),
          "UE 4.26 reader rejects UE 4.27 tail");
    Check(LightingRegistry::Read(Tail427, 0, Tail427.size(), Resolve, Reg427, Err, LightingRegistry::Format::UE427),
          "reads UE 4.27 tail");
    Check(Reg426.Canonical == Reg427.Canonical, "canonical form matches across UE 4.26 and UE 4.27");

    LightingRegistry::Bytes To427, To426;
    Check(LightingRegistry::TranslateTailToUE427(Tail426, 0, Tail426.size(), Resolve, To427, Err) && To427 == Tail427,
          "translates UE 4.26 tail to exact UE 4.27 bytes");
    Check(LightingRegistry::TranslateTailToUE426(Tail427, 0, Tail427.size(), Resolve, To426, Err) && To426 == Tail426,
          "translates UE 4.27 tail to exact UE 4.26 bytes");

    // Non-zero UE 4.27 extra word is strictly refused.
    auto Bad427 = Tail427;
    Bad427[Reg426.LightMapVirtualTailOffsets[0]] = 1;
    Check(!LightingRegistry::TranslateTailToUE426(Bad427, 0, Bad427.size(), Resolve, To426, Err),
          "refuses non-zero UE 4.27 FLightMap2D extra word");

    // UE 4.26 TC_ReflectionCapture -> UE 4.27 TC_EncodedReflectionCapture name translation.
    {
        auto Put = [](std::vector<std::uint8_t>& B, std::uint64_t V, std::size_t W = 4) {
            for (std::size_t I = 0; I < W; ++I) B.push_back(std::uint8_t(V >> (I * 8)));
        };
        auto Patch = [](std::vector<std::uint8_t>& B, std::size_t A, std::uint64_t V, std::size_t W = 4) {
            Export::PackageRewriteDetail::Put(B, A, V, W);
        };
        auto Str = [](std::vector<std::uint8_t>& B, const std::string& V) {
            Export::PackageRewriteDetail::String(B, V);
        };
        std::vector<std::uint8_t> H, Body;
        Put(H, 0x9e2a83c1); Put(H, UINT32_MAX - 6); for (int I = 0; I < 3; ++I) Put(H, 0);
        Put(H, 0);
        const auto SizeAt = H.size(); Put(H, 0); Str(H, "/Game/Test");
        const auto Flags = H.size(); Put(H, 0x80000000); for (int I = 0; I < 17; ++I) Put(H, 0);
        Put(H, 1); Put(H, 1); Put(H, 7);
        for (int I = 0; I < 2; ++I) { Put(H, 4, 2); Put(H, 26, 2); Put(H, 0, 2); Put(H, 0); Str(H, ""); }
        Put(H, 0); Put(H, 0); Put(H, 123); Put(H, 0);
        Put(H, 0); const auto BulkAt = H.size(); Put(H, 0, 8); Put(H, 0); Put(H, 0);
        const auto PreloadAt = H.size(); Put(H, 1); Put(H, 0);
        const auto NamesAt = H.size();
        const std::vector<std::string> Names{"/Script/Engine", "Package", "Class", "StaticMesh", "Mesh", "None",
                                             "TC_ReflectionCapture"};
        for (const auto& N : Names) { Str(H, N); Put(H, 123); }
        const auto Imports = H.size();
        for (const auto V : {0u, 0u, 1u, 0u, 0u, 0u, 0u, 0u, 0u, 2u, 0u, UINT32_MAX, 3u, 0u}) Put(H, V);
        const auto ExportAt = H.size();
        Put(H, UINT32_MAX - 1); for (int I = 0; I < 3; ++I) Put(H, 0); Put(H, 4); Put(H, 0); Put(H, 1);
        Put(H, 8, 8); const auto Offset = H.size(); Put(H, 0, 8);
        for (int I = 0; I < 10; ++I) Put(H, 0); Put(H, UINT32_MAX); for (int I = 0; I < 4; ++I) Put(H, 0);
        const auto Preload = H.size(); Put(H, UINT32_MAX);
        Body = {5, 0, 0, 0, 0, 0, 0, 0, 0xc1, 0x83, 0x2a, 0x9e};
        Patch(H, SizeAt, H.size()); Patch(H, Offset, H.size(), 8); Patch(H, BulkAt, H.size() + 8, 8);
        Patch(H, Flags + 4, Names.size()); Patch(H, Flags + 8, NamesAt); Patch(H, Flags + 20, 1);
        Patch(H, Flags + 24, ExportAt); Patch(H, Flags + 28, 2); Patch(H, Flags + 32, Imports);
        Patch(H, PreloadAt + 4, Preload);

        UE427::Bytes OutH, OutB;
        bool Changed = false;
        std::string Error;
        Check(UE427::TranslateCookedPackageToUE427(H, Body, 0, OutH, OutB, Changed, Error),
              "translates TC_ReflectionCapture to TC_EncodedReflectionCapture");
        Check(Changed, "TC_ReflectionCapture package marked changed");
        const auto Parsed = ReadPackageHeader(OutH, OutB.size());
        Check(Parsed.Error.Code.empty() && Parsed.Names.back() == "TC_EncodedReflectionCapture",
              "NameMap now holds TC_EncodedReflectionCapture");
        UE427::Bytes OutH2, OutB2;
        bool Changed2 = false;
        Check(UE427::TranslateCookedPackageToUE427(OutH, OutB, 0, OutH2, OutB2, Changed2, Error) && !Changed2,
              "TC_EncodedReflectionCapture translation is idempotent");
    }

    std::cout << "ue427_cook_translate_test: passed\n";
    return 0;
}
