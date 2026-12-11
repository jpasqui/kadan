// Tests core/asset_registry_v8.h (UE 4.27 AssetRegistry.bin Version 8 / FixedTags) feeding
// both Export::RegistryPackageLines and FMaterialParentRegistry.
#include "../core/asset_registry_v8.h"
#include "../core/export_registry.h"
#include "../core/material_family_registry.h"
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

using namespace P4MapKit;

static void Check(bool Good, const char* What)
{
    if (!Good) { std::cerr << "asset_registry_v8_test failed: " << What << "\n"; std::exit(1); }
}

static void Put32(std::vector<std::uint8_t>& B, std::uint32_t V)
{
    for (unsigned I = 0; I < 4; ++I) B.push_back(std::uint8_t(V >> (8 * I)));
}

static void Put64(std::vector<std::uint8_t>& B, std::uint64_t V)
{
    for (unsigned I = 0; I < 8; ++I) B.push_back(std::uint8_t(V >> (8 * I)));
}

static std::vector<std::uint8_t> BuildSampleV8()
{
    std::vector<std::uint8_t> Out = {
        0xe7, 0x9e, 0x7f, 0x71, 0x3a, 0x49, 0xb0, 0xe9,
        0x32, 0x91, 0xb3, 0x88, 0x07, 0x81, 0x38, 0x1b,
    };
    Put32(Out, AssetRegistryV8::kVersionFixedTags);

    const std::vector<std::string> Names = {
        "/Game/Carrot4/Mat/M_Base.M_Base",           // 0
        "/Game/Carrot4/Mat",                         // 1
        "Material",                                  // 2
        "/Game/Carrot4/Mat/M_Base",                  // 3
        "M_Base",                                    // 4
        "/Game/Carrot4/Mat/MI_Child.MI_Child",       // 5
        "MaterialInstanceConstant",                  // 6
        "/Game/Carrot4/Mat/MI_Child",                // 7
        "MI_Child",                                  // 8
        "Parent",                                    // 9
    };

    std::string StringBlob;
    for (const auto& N : Names) StringBlob += N;
    Put32(Out, std::uint32_t(Names.size()));
    Put32(Out, std::uint32_t(StringBlob.size()));
    Put64(Out, 0xc1640000ULL);
    for (std::size_t I = 0; I < Names.size(); ++I) Put64(Out, 0x1000ULL + I);
    for (const auto& N : Names) {
        const std::uint16_t Len = std::uint16_t(N.size());
        Out.push_back(std::uint8_t((Len >> 8) & 0x7f));
        Out.push_back(std::uint8_t(Len & 0xff));
    }
    Out.insert(Out.end(), StringBlob.begin(), StringBlob.end());

    // FStore: 1 AnsiString ("Material'/Game/Carrot4/Mat/M_Base.M_Base'\0"), 1 NumberlessPair ("Parent" -> Ansi[0])
    const std::string ParentVal = "Material'/Game/Carrot4/Mat/M_Base.M_Base'";
    Put32(Out, AssetRegistryV8::kStoreBeginMagic);
    Put32(Out, 0);                                     // NumNlessNames
    Put32(Out, 0);                                     // NumNumNames
    Put32(Out, 0);                                     // NumNlessEP
    Put32(Out, 0);                                     // NumNumEP
    Put32(Out, 0);                                     // NumTexts
    Put32(Out, 1);                                     // NumAnsi
    Put32(Out, 0);                                     // NumWide
    Put32(Out, std::uint32_t(ParentVal.size() + 1));   // NumAnsiBytes
    Put32(Out, 0);                                     // NumWideChars
    Put32(Out, 1);                                     // NumNlessPairs
    Put32(Out, 0);                                     // NumNumPairs
    Put32(Out, 0);                                     // NumTextBytes
    // AnsiStringOffsets[0] = 0
    Put32(Out, 0);
    // AnsiData
    Out.insert(Out.end(), ParentVal.begin(), ParentVal.end());
    Out.push_back(0);
    // NumberlessPairs[0] = (Key=9 "Parent", ValueId=(0<<3)|0 = Ansi[0])
    Put32(Out, 9);
    Put32(Out, 0);
    Put32(Out, AssetRegistryV8::kStoreEndMagic);

    // 2 Assets: M_Base (Material) and MI_Child (MaterialInstanceConstant)
    Put32(Out, 2);
    // Asset 0: M_Base
    Put32(Out, 0); Put32(Out, 1); Put32(Out, 2); Put32(Out, 3); Put32(Out, 4);
    Put64(Out, 0x8000000000000000ULL); // 0 pairs
    Put32(Out, 0); // 0 bundles
    Put32(Out, 1); Put32(Out, 0); // 1 chunk [0]
    Put32(Out, 0); // PackageFlags
    // Asset 1: MI_Child
    Put32(Out, 5); Put32(Out, 1); Put32(Out, 6); Put32(Out, 7); Put32(Out, 8);
    Put64(Out, 0x8000000100000000ULL); // Numberless, Num=1, Begin=0
    Put32(Out, 0); // 0 bundles
    Put32(Out, 1); Put32(Out, 0); // 1 chunk [0]
    Put32(Out, 0); // PackageFlags
    return Out;
}

int main()
{
    const auto Bytes = BuildSampleV8();
    Check(AssetRegistryV8::IsVersion8(Bytes.data(), Bytes.size()), "detects version 8 header");
    auto BadVer = Bytes;
    BadVer[16] = 7;
    Check(!AssetRegistryV8::IsVersion8(BadVer.data(), BadVer.size()), "rejects version 7");

    Export::RegistryPackageLines Names;
    Material::FMaterialParentRegistry Materials;
    std::string Error;
    const bool Ok = AssetRegistryV8::DecodeToText(Bytes.data(), Bytes.size(),
        [&](const std::uint8_t* Part, std::size_t Size, std::string& Why) -> bool {
            if (!Names.Feed(Part, Size)) { Why = Names.Error; return false; }
            if (!Materials.Feed(Part, Size)) { Why = Materials.Error(); return false; }
            return true;
        }, Error);
    Check(Ok && Names.Finish() && Materials.Finish(), "decodes and feeds both registries");
    Check(Names.Names.size() == 2 && Names.Names[0] == "/Game/Carrot4/Mat/M_Base" &&
          Names.Names[1] == "/Game/Carrot4/Mat/MI_Child", "extracts package names");
    Material::FMaterialRegistryFamily Family;
    std::string FamErr;
    Check(Materials.Family("/Game/Carrot4/Mat/MI_Child", Family, FamErr) &&
          Family.Master.Package == "/Game/Carrot4/Mat/M_Base" && Family.Members.size() == 2,
          "resolves material family through Parent tag");

    // Truncated input is refused.
    auto Trunc = Bytes;
    Trunc.resize(Bytes.size() - 8);
    std::string TruncErr;
    Check(!AssetRegistryV8::DecodeToText(Trunc.data(), Trunc.size(),
        [](const std::uint8_t*, std::size_t, std::string&) { return true; }, TruncErr),
        "refuses truncated AssetRegistry v8");
    std::cout << "asset_registry_v8_test: passed\n";
    return 0;
}
