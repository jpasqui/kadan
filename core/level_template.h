#pragma once
// Reading lighting, sky and theme settings from a stock Pikmin 4 persistent level (.umap + .uexp),
// and applying them to a New level / Set up level recipe without hardcoding game data.
#include "level_native.h"
#include "new_level.h"
#include "package_reader.h"
#include "property_decoder.h"
#include <algorithm>
#include <cctype>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace P4MapKit { namespace LevelTemplate {

// Extracted lighting, sky and cave-theme properties from one stock persistent map.
// Property names and values are Unreal ImportText-ready pairs, matching NewLevel::Actor::Properties
// (dotted names like "SkyLight.SourceType" target a default subobject component).
struct Template {
    std::string Package;
    std::vector<std::pair<std::string, std::string>> EnvProperties;
    std::vector<std::pair<std::string, std::string>> SkyProperties;
    std::string CaveThemeType;
    std::string CaveLightMode;
    std::string VsPopParameterAsset;
    bool HasEnv = false;
    bool HasSky = false;
};

namespace Detail {

inline bool StartsWith(const std::string& Text, const std::string& Prefix) {
    return Text.size() >= Prefix.size() && Text.compare(0, Prefix.size(), Prefix) == 0;
}

inline bool EndsWith(const std::string& Text, const std::string& Suffix) {
    return Text.size() >= Suffix.size() && Text.compare(Text.size() - Suffix.size(), Suffix.size(), Suffix) == 0;
}

inline std::string Lower(std::string Text) {
    for (char& C : Text)
        if (C >= 'A' && C <= 'Z') C = char(C - 'A' + 'a');
    return Text;
}

inline std::string ShortClass(const std::string& Path) {
    const auto Dot = Path.find_last_of('.');
    return Dot == std::string::npos ? Path : Path.substr(Dot + 1);
}

inline std::string UnqualifiedEnum(const std::string& Text) {
    const auto Pos = Text.rfind("::");
    return Pos == std::string::npos ? Text : Text.substr(Pos + 2);
}

inline bool FormatScalar(const FDecodedValue& V, std::string& Out) {
    if (V.Kind == FDecodedValue::EKind::HardReference) {
        if (V.ReferenceIndex == 0 || V.Text.empty() || V.Text == "None") {
            Out = "None";
            return true;
        }
        Out = V.Text;
        return true;
    }
    if (V.Kind == FDecodedValue::EKind::SoftPath) {
        Out = V.Text.empty() ? "None" : V.Text;
        return true;
    }
    if (V.Kind == FDecodedValue::EKind::Boolean) {
        Out = (V.Text == "true" || V.Text == "True" || V.Text == "1") ? "True" : "False";
        return true;
    }
    if (V.Kind == FDecodedValue::EKind::Number) {
        if (V.Text.empty()) return false;
        Out = V.Text;
        return true;
    }
    if (V.Kind == FDecodedValue::EKind::Enum) {
        if (V.Text.empty()) return false;
        Out = UnqualifiedEnum(V.Text);
        return true;
    }
    if (V.Kind == FDecodedValue::EKind::Object && !V.Fields.empty()) {
        // LinearColor or plain struct of scalars: (R=...,G=...,B=...,A=...)
        std::string Text = "(";
        for (std::size_t I = 0; I < V.Fields.size(); ++I) {
            std::string Part;
            if (!FormatScalar(V.Fields[I].second, Part)) return false;
            if (I) Text += ',';
            Text += V.Fields[I].first + "=" + Part;
        }
        Text += ')';
        Out = std::move(Text);
        return true;
    }
    return false;
}

// Replaces or appends a single key=value entry inside Unreal struct text like "(a=1,b=2)".
inline std::string SetStructField(const std::string& Text, const std::string& Key, const std::string& Value) {
    if (Value.empty()) return Text;
    std::string Inner = Text;
    if (Inner.size() >= 2 && Inner.front() == '(' && Inner.back() == ')')
        Inner = Inner.substr(1, Inner.size() - 2);
    std::vector<std::string> Parts;
    std::size_t Start = 0;
    int Depth = 0;
    for (std::size_t I = 0; I <= Inner.size(); ++I) {
        if (I < Inner.size()) {
            if (Inner[I] == '(') ++Depth;
            else if (Inner[I] == ')' && Depth > 0) --Depth;
        }
        if (I == Inner.size() || (Inner[I] == ',' && Depth == 0)) {
            if (I > Start) Parts.push_back(Inner.substr(Start, I - Start));
            Start = I + 1;
        }
    }
    const std::string Prefix = Key + "=";
    bool Replaced = false;
    for (std::string& Part : Parts) {
        if (StartsWith(Part, Prefix)) {
            Part = Prefix + Value;
            Replaced = true;
            break;
        }
    }
    if (!Replaced) Parts.push_back(Prefix + Value);
    std::string Out = "(";
    for (std::size_t I = 0; I < Parts.size(); ++I) {
        if (I) Out += ',';
        Out += Parts[I];
    }
    Out += ')';
    return Out;
}

inline bool IsAllowedEnvProperty(const std::string& Name) {
    return Name == "EnvParamSceneDay" || Name == "EnvParamSceneNight" ||
        Name == "DirectionalLightAltitudeAngleOffset" || Name == "DirectionalLightAzimuthAngleOffset" ||
        Name == "bEnableSkyLightCache" || Name == "FogDensityScale" ||
        Name == "bOverrideDirectionalLightAngle" || Name == "OverrideDirectionalLightAltitudeAngle" ||
        Name == "OverrideDirectionalLightAzimuthAngle" || Name == "ShadowDistanceCurveRatio" ||
        Name == "XluDOFFarBlurThre" || Name == "bEnableCalcDistanceRateForDOF" ||
        Name == "bEnableDistanceBaseDOF" || Name == "bEnableSkyAtmosphere";
}

inline bool IsAllowedSkyLightProperty(const std::string& Name) {
    return Name == "SourceType" || Name == "Cubemap" || Name == "SourceCubemapAngle" ||
        Name == "SkyDistanceThreshold" || Name == "bLowerHemisphereIsBlack" || Name == "LowerHemisphereColor";
}

inline bool IsAllowedSkySphereProperty(const std::string& Name) {
    return Name == "SkyMaterial" || Name == "OverallIntensity" || Name == "ZenithColor" ||
        Name == "HorizonColor" || Name == "LowerHemisphereColor" || Name == "HorizonFalloff" ||
        Name == "SkyEmissionTintColor" || Name == "CloudColor" || Name == "CloudOpacity" ||
        Name == "SunDiscColor" || Name == "SunDiscBrightness" || Name == "SunDiscRadius" ||
        Name == "SunDiscInscatteringColor" || Name == "SunDiscPhaseG" || Name == "StarsBrightness";
}

} // namespace Detail

// Playable persistent maps in the game's Maps folder (excludes sublevels and utility/boot maps).
inline bool IsPersistentStockMap(const std::string& Package) {
    if (!Detail::EndsWith(Package, "_P")) return false;
    if (Detail::Lower(Package).find("/sublevels/") != std::string::npos) return false;
    return Detail::StartsWith(Package, "/Game/Carrot4/Maps/Main/Area/") ||
        Detail::StartsWith(Package, "/Game/Carrot4/Maps/Madori/Cave/") ||
        Detail::StartsWith(Package, "/Game/Carrot4/Maps/Madori/Ddb/");
}

// Whether a stock persistent map belongs to the same family as Kind (for the default picker filter).
// Dandori Challenges live under /Game/Carrot4/Maps/Madori/Cave/ alongside story caves.
inline bool MatchesKind(NewLevel::Kind K, const std::string& Package) {
    if (!IsPersistentStockMap(Package)) return false;
    if (NewLevel::IsArea(K)) return Detail::StartsWith(Package, "/Game/Carrot4/Maps/Main/Area/");
    if (NewLevel::IsCave(K) || K == NewLevel::Kind::Challenge)
        return Detail::StartsWith(Package, "/Game/Carrot4/Maps/Madori/Cave/");
    return Detail::StartsWith(Package, "/Game/Carrot4/Maps/Madori/Ddb/");
}

// The stock persistent map package that RecipeFor(K) models by default.
inline std::string DefaultBasePackage(NewLevel::Kind K) {
    if (NewLevel::IsArea(K)) return "/Game/Carrot4/Maps/Main/Area/Area001/Area001_P";
    if (NewLevel::IsCave(K)) return "/Game/Carrot4/Maps/Madori/Cave/Cave033/Cave033_F00/Cave033_F00_P";
    if (K == NewLevel::Kind::Challenge) return "/Game/Carrot4/Maps/Madori/Cave/Cave003/Cave003_F00/Cave003_F00_P";
    return "/Game/Carrot4/Maps/Madori/Ddb/DDB_AI001/DDB_AI001_P";
}

// Human-readable label for a stock persistent map in the picker.
inline std::string DisplayLabel(const std::string& Package) {
    const std::string Leaf = DandoriStage::Leaf(Package);
    if (Leaf == "Area001_P") return "Area001_P (Sun-Speckled Terrace)";
    if (Leaf == "Area002_P") return "Area002_P (Blossoming Arcadia)";
    if (Leaf == "Area003_P") return "Area003_P (Serene Shores)";
    if (Leaf == "Area004_P") return "Area004_P (Hero's Hideaway)";
    if (Leaf == "Area006_P") return "Area006_P (Giant's Hearth)";
    if (Leaf == "Area010_P") return "Area010_P (Primordial Thicket)";
    if (Leaf == "Area500_P") return "Area500_P (Rescue Command Post)";
    return Leaf;
}

// Reads BP_EnvController (and its SkyLight subobject), BP_CarrotSkySphere, and GameSettings theme/light
// fields from a cooked stock persistent .umap + .uexp pair.
inline bool ReadLevelTemplate(const std::string& Package, const std::vector<std::uint8_t>& Header,
    const std::vector<std::uint8_t>& Body, Template& Out, FReadError& Error) {
    Out = {};
    Error = {};
    if (Header.empty() || Body.empty()) {
        Error = {0, "level-template-empty-package"};
        return false;
    }
    const FPackageInventory Inv = ReadPackage(Header, Body);
    if (!Inv.Error.Code.empty()) {
        Error = Inv.Error;
        return false;
    }

    // Collect live level actors when PersistentLevel is present so template/CDO exports are skipped.
    std::set<std::int32_t> LiveActors;
    bool HasLevel = false;
    for (std::size_t I = 0; I < Inv.Exports.size(); ++I) {
        const auto& E = Inv.Exports[I];
        std::string Class;
        if (!Inv.Reference(E.Class, Class) || Detail::ShortClass(Class) != "Level") continue;
        if (E.Offset > Body.size() || E.Size > Body.size() - E.Offset) continue;
        const auto Tags = ReadPropertyEnvelopes(Body, Inv.Names, E.Offset, E.Offset + E.Size);
        if (!Tags.Error.Code.empty()) continue;
        const auto Native = ReadLevelNative(Body, Tags.End, E.Offset + E.Size);
        if (!Native.Error.Code.empty()) continue;
        for (std::int32_t Ref : Native.Actors)
            if (Ref > 0) LiveActors.insert(Ref);
        HasLevel = true;
        break;
    }

    const auto IsLive = [&](std::int32_t ExportOneBased, std::int32_t Outer) {
        if (!HasLevel) return true;
        return LiveActors.count(ExportOneBased) != 0 || (Outer > 0 && LiveActors.count(Outer) != 0);
    };

    Template Result;
    Result.Package = Package.empty() ? Inv.Package : Package;
    FPropertyDecoder Decoder(Inv, Body);
    std::int32_t EnvExport = 0;

    // First pass: find BP_EnvController, BP_CarrotSkySphere, BP_CarrotGameRule*, and MyWorldSettings.
    for (std::size_t I = 0; I < Inv.Exports.size(); ++I) {
        const auto& E = Inv.Exports[I];
        const std::int32_t OneBased = std::int32_t(I + 1);
        if (!IsLive(OneBased, E.Outer)) continue;
        if (Detail::StartsWith(E.Name, "Default__")) continue;
        std::string Class;
        if (!Inv.Reference(E.Class, Class)) continue;
        const std::string Short = Detail::ShortClass(Class);
        const bool IsEnv = Class == NewLevel::kEnv || Short == "BP_EnvController_C" || Short == "EnvController";
        const bool IsSky = Class == NewLevel::kSky || Short == "BP_CarrotSkySphere_C" || Short == "CarrotSkySphere";
        const bool IsRule = Detail::StartsWith(Short, "BP_CarrotGameRule") || Detail::StartsWith(Short, "CarrotGameRule");
        const bool IsWorldSettings = Short == "MyWorldSettings";
        if (!IsEnv && !IsSky && !IsRule && !IsWorldSettings) continue;
        if (E.Offset > Body.size() || E.Size > Body.size() - E.Offset) continue;

        const auto Tags = ReadPropertyEnvelopes(Body, Inv.Names, E.Offset, E.Offset + E.Size);
        if (!Tags.Error.Code.empty()) {
            Error = Tags.Error;
            return false;
        }
        if (IsEnv && !Result.HasEnv) {
            Result.HasEnv = true;
            EnvExport = OneBased;
            for (const auto& Tag : Tags.Properties) {
                if (!Detail::IsAllowedEnvProperty(Tag.Name)) continue;
                FDecodedValue V;
                std::string Text;
                if (!Decoder.TypedProperty(Tag, V, 0, Short) || !Detail::FormatScalar(V, Text)) {
                    Error = {Tag.TagOffset, "level-template-property-undecoded:" + Tag.Name};
                    return false;
                }
                Result.EnvProperties.emplace_back(Tag.Name, std::move(Text));
            }
        } else if (IsSky && !Result.HasSky) {
            Result.HasSky = true;
            for (const auto& Tag : Tags.Properties) {
                if (!Detail::IsAllowedSkySphereProperty(Tag.Name)) continue;
                FDecodedValue V;
                std::string Text;
                if (!Decoder.TypedProperty(Tag, V, 0, Short) || !Detail::FormatScalar(V, Text)) {
                    Error = {Tag.TagOffset, "level-template-property-undecoded:" + Tag.Name};
                    return false;
                }
                Result.SkyProperties.emplace_back(Tag.Name, std::move(Text));
            }
        } else if (IsRule && Result.CaveThemeType.empty() && Result.CaveLightMode.empty()) {
            for (const auto& Tag : Tags.Properties) {
                if (Tag.Name != "GameSettings") continue;
                FDecodedValue V;
                if (!Decoder.TypedProperty(Tag, V, 0, Short)) {
                    Error = {Tag.TagOffset, "level-template-property-undecoded:GameSettings"};
                    return false;
                }
                if (const FDecodedValue* Theme = V.Field("CaveThemeType")) {
                    std::string Text;
                    if (!Detail::FormatScalar(*Theme, Text)) {
                        Error = {Tag.TagOffset, "level-template-property-undecoded:GameSettings.CaveThemeType"};
                        return false;
                    }
                    Result.CaveThemeType = std::move(Text);
                }
                if (const FDecodedValue* Mode = V.Field("CaveLightMode")) {
                    std::string Text;
                    if (!Detail::FormatScalar(*Mode, Text)) {
                        Error = {Tag.TagOffset, "level-template-property-undecoded:GameSettings.CaveLightMode"};
                        return false;
                    }
                    Result.CaveLightMode = std::move(Text);
                }
            }
        } else if (IsWorldSettings && Result.VsPopParameterAsset.empty()) {
            for (const auto& Tag : Tags.Properties) {
                if (Tag.Name != "VsPopParameterAsset") continue;
                FDecodedValue V;
                std::string Text;
                if (!Decoder.TypedProperty(Tag, V, 0, Short) || !Detail::FormatScalar(V, Text)) {
                    Error = {Tag.TagOffset, "level-template-property-undecoded:VsPopParameterAsset"};
                    return false;
                }
                if (NewLevel::NamesObject(Text))
                    Result.VsPopParameterAsset = std::move(Text);
            }
        }
    }

    // Second pass: read SkyLight subobject owned by BP_EnvController.
    if (EnvExport > 0) {
        for (std::size_t I = 0; I < Inv.Exports.size(); ++I) {
            const auto& E = Inv.Exports[I];
            if (E.Outer != EnvExport || E.Name != "SkyLight") continue;
            if (E.Offset > Body.size() || E.Size > Body.size() - E.Offset) continue;
            const auto Tags = ReadPropertyEnvelopes(Body, Inv.Names, E.Offset, E.Offset + E.Size);
            if (!Tags.Error.Code.empty()) {
                Error = Tags.Error;
                return false;
            }
            for (const auto& Tag : Tags.Properties) {
                if (!Detail::IsAllowedSkyLightProperty(Tag.Name)) continue;
                FDecodedValue V;
                std::string Text;
                if (!Decoder.TypedProperty(Tag, V, 0, "SkyLightComponent") || !Detail::FormatScalar(V, Text)) {
                    Error = {Tag.TagOffset, "level-template-property-undecoded:SkyLight." + Tag.Name};
                    return false;
                }
                Result.EnvProperties.emplace_back("SkyLight." + Tag.Name, std::move(Text));
            }
            break;
        }
    }

    if (!Result.HasEnv && !Result.HasSky) {
        Error = {0, "level-template-no-environment"};
        return false;
    }
    Out = std::move(Result);
    return true;
}

// Applies a stock level's extracted lighting, sky and (for caves/stages) theme/light mode onto a recipe,
// keeping the target kind's gameplay rule, spawn layout, sublevels and world settings intact.
inline NewLevel::Recipe ApplyTemplate(NewLevel::Kind K, NewLevel::Recipe Base, const Template& From) {
    for (NewLevel::Actor& Actor : Base.Actors) {
        if (Actor.Class == NewLevel::kEnv && From.HasEnv) {
            Actor.Properties = From.EnvProperties;
        } else if (Actor.Class == NewLevel::kSky && From.HasSky) {
            Actor.Properties = From.SkyProperties;
        } else if (!NewLevel::IsArea(K) && Detail::StartsWith(Actor.Class, NewLevel::kGameRule)) {
            for (auto& Prop : Actor.Properties) {
                if (Prop.first != "GameSettings") continue;
                if (!From.CaveThemeType.empty())
                    Prop.second = Detail::SetStructField(Prop.second, "CaveThemeType", From.CaveThemeType);
                if (!From.CaveLightMode.empty())
                    Prop.second = Detail::SetStructField(Prop.second, "CaveLightMode", From.CaveLightMode);
            }
        }
    }
    const bool Battle = K == NewLevel::Kind::HubBattle || K == NewLevel::Kind::TitleBattle;
    if (Battle && !From.VsPopParameterAsset.empty()) {
        bool Updated = false;
        for (auto& Setting : Base.WorldSettings) {
            if (Setting.first == "VsPopParameterAsset") {
                Setting.second = From.VsPopParameterAsset;
                Updated = true;
                break;
            }
        }
        if (!Updated)
            Base.WorldSettings.emplace_back("VsPopParameterAsset", From.VsPopParameterAsset);
    }
    return Base;
}

} } // namespace P4MapKit::LevelTemplate
