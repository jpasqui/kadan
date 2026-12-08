#include "core/level_template.h"
#include <cstring>
#include <iostream>
#include <map>

using namespace P4MapKit;
using namespace P4MapKit::LevelTemplate;
namespace NL = P4MapKit::NewLevel;

#define CHECK(X) do { if (!(X)) { std::cerr << __LINE__ << ": " << #X << '\n'; return 1; } } while (false)

namespace {

void Put(std::vector<std::uint8_t>& B, std::uint64_t V, std::size_t W = 4) {
    for (std::size_t I = 0; I < W; ++I) B.push_back(std::uint8_t(V >> (I * 8)));
}
void Patch(std::vector<std::uint8_t>& B, std::size_t At, std::uint64_t V, std::size_t W = 4) {
    for (std::size_t I = 0; I < W; ++I) B[At + I] = std::uint8_t(V >> (I * 8));
}
void Str(std::vector<std::uint8_t>& B, const std::string& S) {
    Put(B, S.size() + 1);
    B.insert(B.end(), S.begin(), S.end());
    B.push_back(0);
}

struct Builder {
    std::vector<std::string> Names;
    std::map<std::string, std::uint32_t> NameMap;
    struct Imp { std::uint32_t Pkg, Cls, Name; std::int32_t Outer; };
    struct Exp { std::int32_t Cls, Outer; std::uint32_t Name; std::vector<std::uint8_t> Data; };
    std::vector<Imp> Imports;
    std::vector<Exp> Exports;

    Builder() { Name("None"); }
    std::uint32_t Name(const std::string& S) {
        auto It = NameMap.find(S);
        if (It != NameMap.end()) return It->second;
        const std::uint32_t Id = std::uint32_t(Names.size());
        Names.push_back(S);
        NameMap[S] = Id;
        return Id;
    }
    std::int32_t AddImport(const std::string& Pkg, const std::string& Cls, std::int32_t Outer, const std::string& N) {
        Imports.push_back({Name(Pkg), Name(Cls), Name(N), Outer});
        return -std::int32_t(Imports.size());
    }
    std::int32_t AddImportPath(const std::string& PkgPath, const std::string& ObjName, const std::string& Cls = "Object") {
        const std::int32_t P = AddImport("/Script/CoreUObject", "Package", 0, PkgPath);
        return AddImport("/Script/CoreUObject", Cls, P, ObjName);
    }
    std::int32_t AddExport(std::int32_t Cls, std::int32_t Outer, const std::string& N, std::vector<std::uint8_t> Data) {
        Exports.push_back({Cls, Outer, Name(N), std::move(Data)});
        return std::int32_t(Exports.size());
    }
    void PutFName(std::vector<std::uint8_t>& B, const std::string& S) {
        Put(B, Name(S));
        Put(B, 0);
    }
    void PutObjectProp(std::vector<std::uint8_t>& B, const std::string& Prop, std::int32_t Ref) {
        PutFName(B, Prop);
        PutFName(B, "ObjectProperty");
        Put(B, 4); Put(B, 0); Put(B, 0, 1);
        Put(B, std::uint32_t(Ref));
    }
    void PutFloatProp(std::vector<std::uint8_t>& B, const std::string& Prop, float Val) {
        PutFName(B, Prop);
        PutFName(B, "FloatProperty");
        Put(B, 4); Put(B, 0); Put(B, 0, 1);
        std::uint32_t Bits = 0;
        std::memcpy(&Bits, &Val, 4);
        Put(B, Bits);
    }
    void PutBoolProp(std::vector<std::uint8_t>& B, const std::string& Prop, bool Val) {
        PutFName(B, Prop);
        PutFName(B, "BoolProperty");
        Put(B, 0); Put(B, 0);
        Put(B, Val ? 1u : 0u, 1); // BoolValue
        Put(B, 0, 1); // PropertyGuid flag
    }
    void PutByteEnumProp(std::vector<std::uint8_t>& B, const std::string& Prop, const std::string& EnumType, const std::string& Value) {
        PutFName(B, Prop);
        PutFName(B, "ByteProperty");
        Put(B, 8); Put(B, 0);
        PutFName(B, EnumType);
        Put(B, 0, 1);
        PutFName(B, Value);
    }
    void PutEnumProp(std::vector<std::uint8_t>& B, const std::string& Prop, const std::string& EnumType, const std::string& Value) {
        PutFName(B, Prop);
        PutFName(B, "EnumProperty");
        Put(B, 8); Put(B, 0);
        PutFName(B, EnumType);
        Put(B, 0, 1);
        PutFName(B, Value);
    }
    void PutStructProp(std::vector<std::uint8_t>& B, const std::string& Prop, const std::string& StructType, const std::vector<std::uint8_t>& Inner) {
        PutFName(B, Prop);
        PutFName(B, "StructProperty");
        Put(B, Inner.size()); Put(B, 0);
        PutFName(B, StructType);
        for (int I = 0; I < 16; ++I) B.push_back(0); // StructGuid
        Put(B, 0, 1);
        B.insert(B.end(), Inner.begin(), Inner.end());
    }
    void PutNone(std::vector<std::uint8_t>& B) { PutFName(B, "None"); }

    void Build(const std::string& Pkg, std::vector<std::uint8_t>& Header, std::vector<std::uint8_t>& Body) {
        Header.clear();
        Body.clear();
        Put(Header, 0x9e2a83c1);
        Put(Header, UINT32_MAX - 6);
        for (int I = 0; I < 5; ++I) Put(Header, 0);
        Str(Header, Pkg);
        const std::size_t Flags = Header.size();
        Put(Header, 0x80000000);
        for (int I = 0; I < 17; ++I) Put(Header, 0);

        const std::size_t NameAt = Header.size();
        for (const std::string& N : Names) { Str(Header, N); Put(Header, 123); }

        const std::size_t ImportAt = Header.size();
        for (const auto& I : Imports) {
            Put(Header, I.Pkg); Put(Header, 0);
            Put(Header, I.Cls); Put(Header, 0);
            Put(Header, std::uint32_t(I.Outer));
            Put(Header, I.Name); Put(Header, 0);
        }

        const std::size_t ExportAt = Header.size();
        std::vector<std::size_t> OffsetPatches;
        for (const auto& E : Exports) {
            Put(Header, std::uint32_t(E.Cls));
            Put(Header, 0); // Super
            Put(Header, 0); // Template
            Put(Header, std::uint32_t(E.Outer));
            Put(Header, E.Name); Put(Header, 0);
            Put(Header, 1); // ObjectFlags
            Put(Header, E.Data.size(), 8);
            OffsetPatches.push_back(Header.size());
            Put(Header, 0, 8);
            for (int K = 0; K < 3; ++K) Put(Header, 0);
            for (int K = 0; K < 4; ++K) Put(Header, 0);
            Put(Header, 0); Put(Header, 0); Put(Header, 1); Put(Header, UINT32_MAX);
            for (int K = 0; K < 4; ++K) Put(Header, 0);
        }

        const std::size_t HeaderSize = Header.size();
        Patch(Header, 24, HeaderSize);
        Patch(Header, Flags + 4, Names.size());
        Patch(Header, Flags + 8, NameAt);
        Patch(Header, Flags + 20, Exports.size());
        Patch(Header, Flags + 24, ExportAt);
        Patch(Header, Flags + 28, Imports.size());
        Patch(Header, Flags + 32, ImportAt);

        for (std::size_t I = 0; I < Exports.size(); ++I) {
            Patch(Header, OffsetPatches[I], HeaderSize + Body.size(), 8);
            Body.insert(Body.end(), Exports[I].Data.begin(), Exports[I].Data.end());
        }
        Put(Body, 0x9e2a83c1);
    }
};

} // namespace

int main() {
    // Stock persistent map filtering and kind matching.
    CHECK(IsPersistentStockMap("/Game/Carrot4/Maps/Main/Area/Area001/Area001_P"));
    CHECK(IsPersistentStockMap("/Game/Carrot4/Maps/Madori/Cave/Cave033/Cave033_F00/Cave033_F00_P"));
    CHECK(IsPersistentStockMap("/Game/Carrot4/Maps/Madori/Ddb/DDB_AI001/DDB_AI001_P"));
    CHECK(!IsPersistentStockMap("/Game/Carrot4/Maps/Main/Area/Area001/Sublevels/Area001_Ground"));
    CHECK(!IsPersistentStockMap("/Game/Carrot4/Maps/Main/Area/Area001/Sublevels/Area001_Fake_P"));
    CHECK(!IsPersistentStockMap("/Game/Carrot4/Maps/Boot_P"));
    CHECK(!IsPersistentStockMap("/Game/Carrot4/Maps/Title/Title_P"));
    CHECK(!IsPersistentStockMap("/Game/Mods/foo/Maps/Main/Area/Area005/Area005_P"));

    CHECK(MatchesKind(NL::Kind::Area, "/Game/Carrot4/Maps/Main/Area/Area002/Area002_P"));
    CHECK(!MatchesKind(NL::Kind::Area, "/Game/Carrot4/Maps/Madori/Cave/Cave033/Cave033_F00/Cave033_F00_P"));
    CHECK(MatchesKind(NL::Kind::NightArea, "/Game/Carrot4/Maps/Main/Area/Area006/Area006_P"));
    CHECK(MatchesKind(NL::Kind::CaveFloor, "/Game/Carrot4/Maps/Madori/Cave/Cave033/Cave033_F00/Cave033_F00_P"));
    CHECK(MatchesKind(NL::Kind::Challenge, "/Game/Carrot4/Maps/Madori/Cave/Cave003/Cave003_F00/Cave003_F00_P"));
    CHECK(MatchesKind(NL::Kind::HubBattle, "/Game/Carrot4/Maps/Madori/Ddb/DDB_AI002/DDB_AI002_P"));
    CHECK(MatchesKind(NL::Kind::TitleBattle, "/Game/Carrot4/Maps/Madori/Ddb/DDB_AI001/DDB_AI001_P"));
    CHECK(!MatchesKind(NL::Kind::HubBattle, "/Game/Carrot4/Maps/Main/Area/Area001/Area001_P"));

    CHECK(DefaultBasePackage(NL::Kind::Area) == "/Game/Carrot4/Maps/Main/Area/Area001/Area001_P");
    CHECK(DefaultBasePackage(NL::Kind::CaveFloor) == "/Game/Carrot4/Maps/Madori/Cave/Cave033/Cave033_F00/Cave033_F00_P");
    CHECK(DefaultBasePackage(NL::Kind::Challenge) == "/Game/Carrot4/Maps/Madori/Cave/Cave003/Cave003_F00/Cave003_F00_P");
    CHECK(DefaultBasePackage(NL::Kind::HubBattle) == "/Game/Carrot4/Maps/Madori/Ddb/DDB_AI001/DDB_AI001_P");

    CHECK(DisplayLabel("/Game/Carrot4/Maps/Main/Area/Area001/Area001_P") == "Area001_P (Sun-Speckled Terrace)");
    CHECK(DisplayLabel("/Game/Carrot4/Maps/Main/Area/Area004/Area004_P") == "Area004_P (Hero's Hideaway)");
    CHECK(DisplayLabel("/Game/Carrot4/Maps/Madori/Cave/Cave033/Cave033_F00/Cave033_F00_P") == "Cave033_F00_P");

    // Synthetic stock map with BP_EnvController, SkyLight (SLS_CapturedScene), BP_CarrotSkySphere, and GameSettings.
    Builder B;
    const std::int32_t EnvClass = B.AddImportPath("/Game/Carrot4/Core/Graphics/System/BP_EnvController", "BP_EnvController_C", "BlueprintGeneratedClass");
    const std::int32_t SkyClass = B.AddImportPath("/Game/Carrot4/Terrain/Sky/BP_CarrotSkySphere", "BP_CarrotSkySphere_C", "BlueprintGeneratedClass");
    const std::int32_t SkyLightClass = B.AddImportPath("/Script/Engine", "SkyLightComponent", "Class");
    const std::int32_t RuleClass = B.AddImportPath("/Game/Carrot4/Placeables/GameRule/BP_CarrotGameRuleStory", "BP_CarrotGameRuleStory_C", "BlueprintGeneratedClass");
    const std::int32_t WsClass = B.AddImportPath("/Script/Carrot4", "MyWorldSettings", "Class");
    const std::int32_t VppAsset = B.AddImportPath("/Game/Carrot4/Core/VS/Pop/VPP_06", "VPP_06");
    const std::int32_t EnvDay = B.AddImportPath("/Game/Carrot4/Core/Graphics/GraphicsEnv/Area/Area002/EP_Area002_Day", "EP_Area002_Day");
    const std::int32_t EnvNight = B.AddImportPath("/Game/Carrot4/Core/Graphics/GraphicsEnv/Area/Area002/EP_Area002_Night", "EP_Area002_Night");
    const std::int32_t SkyMat = B.AddImportPath("/Game/Carrot4/Terrain/Sky/Area002/MI_Area002_Sky", "MI_Area002_Sky");

    std::vector<std::uint8_t> EnvData;
    B.PutObjectProp(EnvData, "EnvParamSceneDay", EnvDay);
    B.PutObjectProp(EnvData, "EnvParamSceneNight", EnvNight);
    B.PutFloatProp(EnvData, "DirectionalLightAltitudeAngleOffset", -7.0f);
    B.PutFloatProp(EnvData, "DirectionalLightAzimuthAngleOffset", 29.0f);
    B.PutBoolProp(EnvData, "bEnableSkyLightCache", true);
    // Actor reference should be ignored (not on allowlist).
    B.PutObjectProp(EnvData, "CarrotSkySphere", EnvDay);
    B.PutNone(EnvData);
    Put(EnvData, 0); // ObjectId flag
    const std::int32_t EnvExp = B.AddExport(EnvClass, 0, "BP_EnvController_2", EnvData);

    std::vector<std::uint8_t> SkyLightData;
    B.PutByteEnumProp(SkyLightData, "SourceType", "ESkyLightSourceType", "SLS_CapturedScene");
    B.PutNone(SkyLightData);
    Put(SkyLightData, 0);
    B.AddExport(SkyLightClass, EnvExp, "SkyLight", SkyLightData);

    std::vector<std::uint8_t> SkyData;
    B.PutObjectProp(SkyData, "SkyMaterial", SkyMat);
    B.PutNone(SkyData);
    Put(SkyData, 0);
    B.AddExport(SkyClass, 0, "BP_CarrotSkySphere_2", SkyData);

    std::vector<std::uint8_t> SettingsInner;
    B.PutEnumProp(SettingsInner, "CaveThemeType", "ECaveThemeType", "ECaveThemeType::Brick");
    B.PutEnumProp(SettingsInner, "CaveLightMode", "ECaveLightMode", "ECaveLightMode::Dark");
    B.PutNone(SettingsInner);
    std::vector<std::uint8_t> RuleData;
    B.PutStructProp(RuleData, "GameSettings", "CarrotGameSettings", SettingsInner);
    B.PutNone(RuleData);
    Put(RuleData, 0);
    B.AddExport(RuleClass, 0, "BP_CarrotGameRuleStory_0", RuleData);

    std::vector<std::uint8_t> WsData;
    B.PutObjectProp(WsData, "VsPopParameterAsset", VppAsset);
    B.PutNone(WsData);
    Put(WsData, 0);
    B.AddExport(WsClass, 0, "MyWorldSettings", WsData);

    std::vector<std::uint8_t> Header, Body;
    B.Build("/Game/Carrot4/Maps/Main/Area/Area002/Area002_P", Header, Body);

    Template T;
    FReadError Err;
    CHECK(ReadLevelTemplate("/Game/Carrot4/Maps/Main/Area/Area002/Area002_P", Header, Body, T, Err));
    CHECK(T.HasEnv && T.HasSky);
    CHECK(T.CaveThemeType == "Brick" && T.CaveLightMode == "Dark");
    CHECK(T.VsPopParameterAsset == "/Game/Carrot4/Core/VS/Pop/VPP_06.VPP_06");
    const auto HasProp = [](const std::vector<std::pair<std::string, std::string>>& Props,
                             const std::string& K, const std::string& V) {
        for (const auto& P : Props) if (P.first == K && P.second == V) return true;
        return false;
    };
    CHECK(HasProp(T.EnvProperties, "EnvParamSceneDay", "/Game/Carrot4/Core/Graphics/GraphicsEnv/Area/Area002/EP_Area002_Day.EP_Area002_Day"));
    CHECK(HasProp(T.EnvProperties, "EnvParamSceneNight", "/Game/Carrot4/Core/Graphics/GraphicsEnv/Area/Area002/EP_Area002_Night.EP_Area002_Night"));
    CHECK(HasProp(T.EnvProperties, "DirectionalLightAltitudeAngleOffset", "-7.0"));
    CHECK(HasProp(T.EnvProperties, "DirectionalLightAzimuthAngleOffset", "29.0"));
    CHECK(HasProp(T.EnvProperties, "bEnableSkyLightCache", "True"));
    CHECK(HasProp(T.EnvProperties, "SkyLight.SourceType", "SLS_CapturedScene"));
    // Disallowed actor ref must be omitted.
    for (const auto& P : T.EnvProperties) CHECK(P.first != "CarrotSkySphere");
    CHECK(HasProp(T.SkyProperties, "SkyMaterial", "/Game/Carrot4/Terrain/Sky/Area002/MI_Area002_Sky.MI_Area002_Sky"));

    // ApplyTemplate onto an Area preserves BP_CarrotGameRuleStory (bSuckWasurena=True) and CameraClassOverride.
    const NL::Recipe MergedArea = ApplyTemplate(NL::Kind::Area, NL::RecipeFor(NL::Kind::Area), T);
    for (const NL::Actor& A : MergedArea.Actors) {
        if (A.Class == NL::kEnv) {
            CHECK(HasProp(A.Properties, "EnvParamSceneDay", "/Game/Carrot4/Core/Graphics/GraphicsEnv/Area/Area002/EP_Area002_Day.EP_Area002_Day"));
            CHECK(HasProp(A.Properties, "SkyLight.SourceType", "SLS_CapturedScene"));
        } else if (A.Class == NL::kSky) {
            CHECK(HasProp(A.Properties, "SkyMaterial", "/Game/Carrot4/Terrain/Sky/Area002/MI_Area002_Sky.MI_Area002_Sky"));
        } else if (A.Class == NL::Rule("BP_CarrotGameRuleStory")) {
            CHECK(A.Properties[0].second == "(bSuckWasurena=True)");
        }
    }
    CHECK(MergedArea.WorldSettings[0].first == "CameraClassOverride");

    // ApplyTemplate onto a Challenge updates CaveThemeType and CaveLightMode while keeping timer & GameRule.
    const NL::Recipe MergedChallenge = ApplyTemplate(NL::Kind::Challenge, NL::RecipeFor(NL::Kind::Challenge), T);
    for (const NL::Actor& A : MergedChallenge.Actors) {
        if (A.Class == NL::Rule("BP_CarrotGameRuleStoryCaveOtakaraCollect")) {
            const std::string& GS = A.Properties[0].second;
            CHECK(GS.find("GameRule=StoryCaveOtakaraCollection") != std::string::npos);
            CHECK(GS.find("Minutes=5.000000") != std::string::npos);
            CHECK(GS.find("CaveThemeType=Brick") != std::string::npos);
            CHECK(GS.find("CaveLightMode=Dark") != std::string::npos);
        }
    }
    CHECK(!HasProp(MergedChallenge.WorldSettings, "VsPopParameterAsset", "/Game/Carrot4/Core/VS/Pop/VPP_06.VPP_06"));

    // ApplyTemplate onto a Battle copies VsPopParameterAsset into WorldSettings while preserving bSplitScreen.
    const NL::Recipe MergedBattle = ApplyTemplate(NL::Kind::HubBattle, NL::RecipeFor(NL::Kind::HubBattle), T);
    CHECK(HasProp(MergedBattle.WorldSettings, "VsPopParameterAsset", "/Game/Carrot4/Core/VS/Pop/VPP_06.VPP_06"));
    CHECK(HasProp(MergedBattle.WorldSettings, "bSplitScreen", "True"));

    // Undecodable allowlisted properties must fail the read and name the property instead of silently skipping it.
    {
        auto PutUndecodableProp = [](Builder& Bld, std::vector<std::uint8_t>& Data, const std::string& Prop) {
            // A StructProperty with an unrecognized/empty struct payload cannot be turned into scalar text.
            Bld.PutStructProp(Data, Prop, "UnsupportedCustomStruct", {0xde, 0xad, 0xbe, 0xef});
        };

        // EnvController undecodable allowlisted property.
        {
            Builder UB;
            const std::int32_t UEnvClass = UB.AddImportPath("/Game/Carrot4/Core/Graphics/System/BP_EnvController", "BP_EnvController_C", "BlueprintGeneratedClass");
            std::vector<std::uint8_t> Data;
            PutUndecodableProp(UB, Data, "FogDensityScale");
            UB.PutNone(Data);
            Put(Data, 0);
            UB.AddExport(UEnvClass, 0, "BP_EnvController_2", Data);
            std::vector<std::uint8_t> H, Bo;
            UB.Build("/Game/Carrot4/Maps/Main/Area/Area002/Area002_P", H, Bo);
            Template Out;
            FReadError UErr;
            CHECK(!ReadLevelTemplate("/Game/Carrot4/Maps/Main/Area/Area002/Area002_P", H, Bo, Out, UErr));
            CHECK(UErr.Code.find("FogDensityScale") != std::string::npos);
        }

        // SkyLight subobject undecodable allowlisted property.
        {
            Builder UB;
            const std::int32_t UEnvClass = UB.AddImportPath("/Game/Carrot4/Core/Graphics/System/BP_EnvController", "BP_EnvController_C", "BlueprintGeneratedClass");
            const std::int32_t USkyLightClass = UB.AddImportPath("/Script/Engine", "SkyLightComponent", "Class");
            std::vector<std::uint8_t> EnvD;
            UB.PutNone(EnvD);
            Put(EnvD, 0);
            const std::int32_t UEnvExp = UB.AddExport(UEnvClass, 0, "BP_EnvController_2", EnvD);
            std::vector<std::uint8_t> SkyD;
            PutUndecodableProp(UB, SkyD, "LowerHemisphereColor");
            UB.PutNone(SkyD);
            Put(SkyD, 0);
            UB.AddExport(USkyLightClass, UEnvExp, "SkyLight", SkyD);
            std::vector<std::uint8_t> H, Bo;
            UB.Build("/Game/Carrot4/Maps/Main/Area/Area002/Area002_P", H, Bo);
            Template Out;
            FReadError UErr;
            CHECK(!ReadLevelTemplate("/Game/Carrot4/Maps/Main/Area/Area002/Area002_P", H, Bo, Out, UErr));
            CHECK(UErr.Code.find("SkyLight.LowerHemisphereColor") != std::string::npos);
        }

        // SkySphere undecodable allowlisted property.
        {
            Builder UB;
            const std::int32_t USkyClass = UB.AddImportPath("/Game/Carrot4/Terrain/Sky/BP_CarrotSkySphere", "BP_CarrotSkySphere_C", "BlueprintGeneratedClass");
            std::vector<std::uint8_t> Data;
            PutUndecodableProp(UB, Data, "ZenithColor");
            UB.PutNone(Data);
            Put(Data, 0);
            UB.AddExport(USkyClass, 0, "BP_CarrotSkySphere_2", Data);
            std::vector<std::uint8_t> H, Bo;
            UB.Build("/Game/Carrot4/Maps/Main/Area/Area002/Area002_P", H, Bo);
            Template Out;
            FReadError UErr;
            CHECK(!ReadLevelTemplate("/Game/Carrot4/Maps/Main/Area/Area002/Area002_P", H, Bo, Out, UErr));
            CHECK(UErr.Code.find("ZenithColor") != std::string::npos);
        }

        // GameRule GameSettings undecodable field.
        {
            Builder UB;
            const std::int32_t URuleClass = UB.AddImportPath("/Game/Carrot4/Placeables/GameRule/BP_CarrotGameRuleStory", "BP_CarrotGameRuleStory_C", "BlueprintGeneratedClass");
            std::vector<std::uint8_t> Data;
            PutUndecodableProp(UB, Data, "GameSettings");
            UB.PutNone(Data);
            Put(Data, 0);
            UB.AddExport(URuleClass, 0, "BP_CarrotGameRuleStory_0", Data);
            std::vector<std::uint8_t> H, Bo;
            UB.Build("/Game/Carrot4/Maps/Main/Area/Area002/Area002_P", H, Bo);
            Template Out;
            FReadError UErr;
            CHECK(!ReadLevelTemplate("/Game/Carrot4/Maps/Main/Area/Area002/Area002_P", H, Bo, Out, UErr));
            CHECK(UErr.Code.find("GameSettings") != std::string::npos);
        }
    }

    // Malformed/empty packages are refused.
    Template Bad;
    CHECK(!ReadLevelTemplate("/Game/Carrot4/Maps/Main/Area/Area001/Area001_P", {}, {}, Bad, Err));
    CHECK(!Err.Code.empty());
    CHECK(!ReadLevelTemplate("/Game/Carrot4/Maps/Main/Area/Area001/Area001_P", {1, 2, 3, 4}, {5, 6, 7, 8}, Bad, Err));
    CHECK(!Err.Code.empty());

    std::cout << "level_template_test passed\n";
    return 0;
}
