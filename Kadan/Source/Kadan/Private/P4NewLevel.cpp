// New level and Set up level: a creator's level of a kind, with what the game's own levels of the kind hold
// (core/new_level.h).
#include "P4NewLevel.h"
#include "P4DandoriStage.h"
#include "P4ExportNavigation.h"
#include "P4GameLighting.h"
#include "P4GroundTypes.h"
#include "P4KadanContainerIndex.h"
#include "P4KadanImport.h"
#include "P4KadanPathDefaults.h"
#include "P4KadanSettings.h"
#include "P4ModDescriptor.h"
#include "P4NativeConstructionPreview.h"
#include "P4KadanReadOnly.h"
#include "P4NewArea.h"
#include "P4NewCave.h"
#include "P4WorldSettingsDetails.h"
#include "P4MapKitCore/level_template.h"
#include "P4MapKitCore/new_level.h"
#include "BSPOps.h"
#include "Components/BrushComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Polys.h"
#include "Engine/TextureCube.h"
#include "Model.h"
#include "AssetRegistryModule.h"
#include "Builders/CubeBuilder.h"
#include "Editor.h"
#include "EditorLevelUtils.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Level.h"
#include "Engine/LevelStreamingAlwaysLoaded.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "GameFramework/Actor.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/MessageDialog.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "ScopedTransaction.h"
#include "UObject/Package.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
namespace NL = P4MapKit::NewLevel;
namespace LT = P4MapKit::LevelTemplate;

std::string Utf8(const FString& Text) { return TCHAR_TO_UTF8(*Text); }
FString Wide(const std::string& Text) { return UTF8_TO_TCHAR(Text.c_str()); }

NL::Kind CoreKind(EP4LevelKind Kind)
{
    switch (Kind)
    {
    case EP4LevelKind::Area: return NL::Kind::Area;
    case EP4LevelKind::Challenge: return NL::Kind::Challenge;
    case EP4LevelKind::HubBattle: return NL::Kind::HubBattle;
    case EP4LevelKind::NightArea: return NL::Kind::NightArea;
    case EP4LevelKind::Cave: return NL::Kind::CaveFloor;
    case EP4LevelKind::CaveLastFloor: return NL::Kind::CaveLastFloor;
    default: return NL::Kind::TitleBattle;
    }
}

UClass* ClassAt(const FString& Path)
{
    return LoadObject<UClass>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
}

// The import settings the Kadan panel keeps: the game's files and the tools that read them.
FP4KadanImportSettings SavedImportSettings()
{
    FP4KadanPathDefaults Current;
    P4KadanSettings::Read(P4KadanSettings::GameFolder, Current.GameFolder);
    P4KadanSettings::Read(P4KadanSettings::GamePaks, Current.GamePaks);
    P4KadanSettings::Read(P4KadanSettings::Retoc, Current.Retoc);
    P4KadanSettings::Read(P4KadanSettings::Repak, Current.Repak);
    const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("Kadan"));
    const FP4KadanPathDefaults Found = P4KadanDiscoverPaths(Current, Plugin ? Plugin->GetBaseDir() : FString(),
        FPaths::ProjectDir(), FPaths::ProjectSavedDir(), FPlatformMisc::GetEnvironmentVariable(TEXT("PATH")));
    FP4KadanImportSettings Settings;
    Settings.GameFolder = Found.GameFolder;
    Settings.GamePaks = Found.GamePaks;
    Settings.Retoc = Found.Retoc;
    Settings.Repak = Found.Repak;
    // The panel's editor import: best effort, keeping what cannot be rebuilt as the game's.
    Settings.AllowGameBackedLevels = true;
    return Settings;
}

bool InProject(const FString& Path)
{
    return LoadObject<UObject>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet) != nullptr;
}

// Every one of the game's objects at Paths is in the project, imported from the game's files when Import is set.
// The packages of those still missing are named in Missing.
bool HaveGameObjects(const TArray<FString>& Paths, bool Import, TArray<FString>& Missing, TArray<FString>* Told = nullptr)
{
    TArray<FString> Absent;
    for (const FString& Path : Paths)
        if (!InProject(Path))
            Absent.Add(Path);
    if (Absent.Num() && Import)
    {
        const FP4KadanImportSettings Settings = SavedImportSettings();
        for (const FString& Path : Absent)
        {
            const FP4KadanImportResult Result = P4KadanImportMap(Settings, FPackageName::ObjectPathToPackageName(Path), true);
            if (Told && !InProject(Path))
            {
                for (int32 Index = 0; Index < Result.Problems.Num() && Index < 3; ++Index)
                    Told->Add(Result.Problems[Index]);
                for (int32 Index = 0; Index < Result.Warnings.Num() && Index < 2; ++Index)
                    Told->Add(Result.Warnings[Index]);
                if (!Result.Problems.Num())
                    Told->Add(FString::Printf(TEXT("(%s: import %s, %d not imported; game files %s, containers %s)"),
                        *FPackageName::GetShortName(Path), Result.Ok ? TEXT("ran") : TEXT("failed"), Result.NotImported.Num(),
                        Settings.GameFolder.IsEmpty() ? TEXT("not set") : *Settings.GameFolder,
                        Settings.GamePaks.IsEmpty() ? TEXT("not set") : *Settings.GamePaks));
            }
        }
    }
    Missing.Reset();
    for (const FString& Path : Absent)
        if (!InProject(Path))
            Missing.Add(FPackageName::ObjectPathToPackageName(Path));
    return Missing.Num() == 0;
}

// The classes the recipe places.
TArray<FString> ClassPaths(const NL::Recipe& Recipe)
{
    TArray<FString> Paths;
    for (const NL::Actor& Actor : Recipe.Actors)
        Paths.AddUnique(Wide(Actor.Class));
    return Paths;
}

// The classes the recipe places and the game's objects its values name (NL::Assets).
TArray<FString> RecipePaths(const NL::Recipe& Recipe)
{
    TArray<FString> Paths = ClassPaths(Recipe);
    for (const std::string& Asset : NL::Assets(Recipe))
        Paths.AddUnique(Wide(Asset));
    return Paths;
}

// Sets a property from Unreal's property text. Why names the property when it cannot. Text that names an object the
// project lacks, or one of another kind than the property takes, cannot be set: Unreal reports success for it and
// leaves the property empty (FObjectPropertyBase::ImportText_Internal).
bool SetText(UObject* Object, const std::string& Name, const std::string& Text, FString& Why)
{
    FProperty* Property = FindFProperty<FProperty>(Object->GetClass(), *Wide(Name));
    void* Value = Property ? Property->ContainerPtrToValuePtr<void>(Object) : nullptr;
    if (!Property || !Property->ImportText(*Wide(Text), Value, PPF_None, Object))
    {
        Why = FString::Printf(TEXT("%s of %s"), *Wide(Name), *Object->GetClass()->GetName());
        return false;
    }
    const FObjectProperty* Reference = CastField<FObjectProperty>(Property);
    if (Reference && Text != "None" && !Reference->GetObjectPropertyValue(Value))
    {
        Why = FString::Printf(TEXT("%s of %s, because %s is %s"), *Wide(Name), *Object->GetClass()->GetName(),
            *FPackageName::ObjectPathToPackageName(Wide(Text)),
            InProject(Wide(Text)) ? TEXT("not of the kind it takes") : TEXT("not in the project"));
        return false;
    }
    return true;
}

// A volume's brush from a builder, as the editor's volume factories make it (ActorFactory.cpp's
// CreateBrushForVolumeActor, which the engine does not export).
void BuildVolumeBrush(AVolume* Volume, UBrushBuilder* Builder)
{
    Volume->PreEditChange(nullptr);
    const EObjectFlags Flags = Volume->GetFlags() & (RF_Transient | RF_Transactional);
    Volume->PolyFlags = 0;
    Volume->Brush = NewObject<UModel>(Volume, NAME_None, Flags);
    Volume->Brush->Initialize(nullptr, true);
    Volume->Brush->Polys = NewObject<UPolys>(Volume->Brush, NAME_None, Flags);
    Volume->GetBrushComponent()->Brush = Volume->Brush;
    Volume->BrushBuilder = DuplicateObject<UBrushBuilder>(Builder, Volume);
    Builder->Build(Volume->GetWorld(), Volume);
    FBSPOps::csgPrepMovingBrush(Volume);
    for (FPoly& Poly : Volume->Brush->Polys->Element)
        Poly.Material = nullptr;
    Volume->PostEditChange();
}

AActor* Place(ULevel* Level, UClass* Class, const FVector& Location, float Yaw)
{
    if (!Level || !Level->OwningWorld || !Class)
        return nullptr;
    FActorSpawnParameters Spawn;
    Spawn.OverrideLevel = Level;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    const FTransform Where(FRotator(0.f, Yaw, 0.f), Location);
    return Level->OwningWorld->SpawnActor(Class, &Where, Spawn);
}

void BuildBoundsBrush(ANavMeshBoundsVolume* Bounds, const FVector& Size)
{
    UCubeBuilder* Builder = NewObject<UCubeBuilder>();
    Builder->X = Size.X;
    Builder->Y = Size.Y;
    Builder->Z = Size.Z;
    BuildVolumeBrush(Bounds, Builder);
}

// Ensures a freshly placed or updated BP_EnvController has its SkyLight source/cubemap matched to
// EnvParamSceneDay when left at the Blueprint default (SLS_SpecifiedCubemap with no cubemap).
void EnsureEnvSkyLightMatchesScene(AActor* Actor)
{
    if (!IsValid(Actor))
        return;
    const FObjectPropertyBase* SkyProp = FindFProperty<FObjectPropertyBase>(Actor->GetClass(), TEXT("SkyLight"));
    USkyLightComponent* Light =
        SkyProp ? Cast<USkyLightComponent>(SkyProp->GetObjectPropertyValue_InContainer(Actor)) : nullptr;
    if (!Light || Light->SourceType != SLS_SpecifiedCubemap || Light->Cubemap != nullptr)
        return;
    uint8 DesiredSource = 0;
    UTextureCube* DesiredCubemap = nullptr;
    if (!P4EnvSceneSkyLightDefaults(Actor, DesiredSource, DesiredCubemap))
        return;
    if (DesiredSource == uint8(SLS_CapturedScene))
        Light->SourceType = SLS_CapturedScene;
    else if (DesiredSource == uint8(SLS_SpecifiedCubemap) && DesiredCubemap)
        Light->Cubemap = DesiredCubemap;
}

void ApplyRecipeProperties(AActor* Actor, const NL::Actor& Recipe, bool ClearPreviewValues, TArray<FString>& Problems)
{
    // The actor's own values, then its components', which the construction scripts make again.
    const auto Set = [&](bool Components)
    {
        for (const auto& Value : Recipe.Properties)
        {
            const size_t Dot = Value.first.find('.');
            if ((Dot != std::string::npos) != Components)
                continue;
            UObject* Object = Actor;
            if (Components)
            {
                const FName Name(*Wide(Value.first.substr(0, Dot)));
                Object = nullptr;
                for (UActorComponent* Component : Actor->GetComponents())
                    if (Component && Component->GetFName() == Name)
                        Object = Component;
            }
            const std::string PropName = Components ? Value.first.substr(Dot + 1) : Value.first;
            if (ClearPreviewValues && Object)
                if (FProperty* Prop = FindFProperty<FProperty>(Object->GetClass(), *Wide(PropName)))
                    P4RestoreNativePreviewValue(Object, Prop);
            FString Why = Wide(Value.first);
            if (!Object || !SetText(Object, PropName, Value.second, Why))
                Problems.Add(TEXT("Kadan could not set ") + Why + TEXT("."));
        }
    };
    Set(false);
    Actor->PostEditChange();
    Actor->RerunConstructionScripts();
    Set(true);
    if (Recipe.Class == NL::kEnv)
        EnsureEnvSkyLightMatchesScene(Actor);
}

// Resets a property on Object back to its archetype/CDO default (clearing any remembered preview value first).
void ResetPropertyToArchetype(UObject* Object, const TCHAR* Name)
{
    if (!Object)
        return;
    FProperty* Prop = FindFProperty<FProperty>(Object->GetClass(), Name);
    UObject* Archetype = Object->GetArchetype();
    if (!Prop || !Archetype || !Archetype->IsA(Object->GetClass()))
        return;
    P4RestoreNativePreviewValue(Object, Prop);
    Prop->CopyCompleteValue(Prop->ContainerPtrToValuePtr<void>(Object), Prop->ContainerPtrToValuePtr<void>(Archetype));
}

// Updates an existing BP_EnvController or BP_CarrotSkySphere in an open level to match Entry.
// Must be called while native previews are suspended so real saved values are written cleanly.
bool UpdateExistingActorFromRecipe(AActor* Actor, const NL::Actor& Entry, TArray<FString>& Problems)
{
    if (!IsValid(Actor))
        return false;
    Actor->Modify();
    if (Entry.Class == NL::kEnv)
    {
        for (const TCHAR* Name : {TEXT("EnvParamSceneDay"), TEXT("EnvParamSceneNight"),
                 TEXT("DirectionalLightAltitudeAngleOffset"), TEXT("DirectionalLightAzimuthAngleOffset"),
                 TEXT("bEnableSkyLightCache"), TEXT("FogDensityScale"), TEXT("bOverrideDirectionalLightAngle"),
                 TEXT("OverrideDirectionalLightAltitudeAngle"), TEXT("OverrideDirectionalLightAzimuthAngle"),
                 TEXT("ShadowDistanceCurveRatio"), TEXT("XluDOFFarBlurThre"), TEXT("bEnableCalcDistanceRateForDOF"),
                 TEXT("bEnableDistanceBaseDOF"), TEXT("bEnableSkyAtmosphere")})
            ResetPropertyToArchetype(Actor, Name);
        for (UActorComponent* Component : Actor->GetComponents())
            if (Component && Component->GetFName() == TEXT("SkyLight"))
            {
                Component->Modify();
                for (const TCHAR* Name : {TEXT("SourceType"), TEXT("Cubemap"), TEXT("SourceCubemapAngle"),
                         TEXT("SkyDistanceThreshold"), TEXT("bLowerHemisphereIsBlack"), TEXT("LowerHemisphereColor")})
                    ResetPropertyToArchetype(Component, Name);
            }
    }
    else if (Entry.Class == NL::kSky)
    {
        for (const TCHAR* Name : {TEXT("SkyMaterial"), TEXT("OverallIntensity"), TEXT("ZenithColor"),
                 TEXT("HorizonColor"), TEXT("LowerHemisphereColor"), TEXT("HorizonFalloff"),
                 TEXT("SkyEmissionTintColor"), TEXT("CloudColor"), TEXT("CloudOpacity"), TEXT("SunDiscColor"),
                 TEXT("SunDiscBrightness"), TEXT("SunDiscRadius"), TEXT("SunDiscInscatteringColor"),
                 TEXT("SunDiscPhaseG"), TEXT("StarsBrightness")})
            ResetPropertyToArchetype(Actor, Name);
    }
    ApplyRecipeProperties(Actor, Entry, true, Problems);
    Actor->GetOutermost()->MarkPackageDirty();
    return true;
}

// Reads a stock persistent map (.umap + .uexp) from the configured game containers or extracted folder.
bool ReadStockBaseTemplate(const FString& BaseLevel, LT::Template& Out, FString& Error)
{
    Out = {};
    Error.Reset();
    FString Package = BaseLevel.TrimStartAndEnd();
    if (Package.Contains(TEXT(".")))
        Package = FPackageName::ObjectPathToPackageName(Package);
    if (!Package.StartsWith(TEXT("/Game/")))
    {
        Error = TEXT("Choose a stock game level under /Game/ to base this level on.");
        return false;
    }
    const FP4KadanImportSettings Settings = SavedImportSettings();
    FString HeaderFile, BodyFile, TempDir;
    ON_SCOPE_EXIT
    {
        if (!TempDir.IsEmpty())
            IFileManager::Get().DeleteDirectory(*TempDir, false, true);
    };
    if (!Settings.GamePaks.IsEmpty() && !Settings.Retoc.IsEmpty())
    {
        FP4KadanContainerIndex Index;
        FString RelPath;
        if (!P4KadanReadContainerIndex(Settings, Index, Error))
            return false;
        if (!Index.Resolve(Package, RelPath, Error))
        {
            Error = TEXT("The game's containers do not hold ") + Package + TEXT(".");
            return false;
        }
        TempDir = FPaths::ProjectSavedDir() / TEXT("Kadan/TempBaseLevel") / FGuid::NewGuid().ToString(EGuidFormats::Digits);
        if (!P4KadanConvertOriginal(Settings, Index, Package, TempDir, Error))
            return false;
        HeaderFile = TempDir / RelPath;
        BodyFile = FPaths::ChangeExtension(HeaderFile, TEXT("uexp"));
    }
    else if (!Settings.GameFolder.IsEmpty())
    {
        const FString Rel = Package.RightChop(6) + TEXT(".umap");
        for (const FString& Candidate : {Settings.GameFolder / TEXT("Carrot4/Content") / Rel,
                 Settings.GameFolder / TEXT("Content") / Rel, Settings.GameFolder / Rel})
            if (IFileManager::Get().FileExists(*Candidate))
            {
                HeaderFile = Candidate;
                BodyFile = FPaths::ChangeExtension(Candidate, TEXT("uexp"));
                break;
            }
        if (HeaderFile.IsEmpty())
        {
            Error = TEXT("The extracted game folder does not hold ") + Package + TEXT(".");
            return false;
        }
    }
    else
    {
        Error = TEXT("Set the game Paks folder and retoc in Kadan Import to base a level on ") +
            FPackageName::GetShortName(Package) + TEXT(".");
        return false;
    }
    TArray<uint8> HeaderBytes, BodyBytes;
    if (!FFileHelper::LoadFileToArray(HeaderBytes, *HeaderFile, FILEREAD_Silent) ||
        !FFileHelper::LoadFileToArray(BodyBytes, *BodyFile, FILEREAD_Silent))
    {
        Error = TEXT("Kadan could not read ") + Package + TEXT(" from the game's files.");
        return false;
    }
    const std::vector<std::uint8_t> Header(HeaderBytes.GetData(), HeaderBytes.GetData() + HeaderBytes.Num());
    const std::vector<std::uint8_t> Body(BodyBytes.GetData(), BodyBytes.GetData() + BodyBytes.Num());
    P4MapKit::FReadError ReadErr;
    if (!LT::ReadLevelTemplate(Utf8(Package), Header, Body, Out, ReadErr))
    {
        Error = TEXT("Kadan could not read lighting and sky settings from ") + FPackageName::GetShortName(Package) +
            TEXT(" (") + Wide(ReadErr.Code) + TEXT(").");
        return false;
    }
    return true;
}

bool ResolveRecipe(NL::Kind K, const FString& BaseLevel, NL::Recipe& Out, FString& Error)
{
    Out = NL::RecipeFor(K);
    if (BaseLevel.TrimStartAndEnd().IsEmpty())
        return true;
    LT::Template T;
    if (!ReadStockBaseTemplate(BaseLevel, T, Error))
        return false;
    Out = LT::ApplyTemplate(K, std::move(Out), T);
    return true;
}

// Places one of the recipe's actors with its values. A value that cannot be set is a problem, not a failure.
AActor* PlaceRecipeActor(ULevel* Level, const NL::Actor& Recipe, TArray<FString>& Problems)
{
    AActor* Actor = Place(Level, ClassAt(Wide(Recipe.Class)), FVector(Recipe.X, Recipe.Y, Recipe.Z), float(Recipe.Yaw));
    if (!Actor)
    {
        Problems.Add(TEXT("The ") + Wide(Recipe.Label) + TEXT(" could not be placed."));
        return nullptr;
    }
    if (ANavMeshBoundsVolume* Bounds = Cast<ANavMeshBoundsVolume>(Actor))
        BuildBoundsBrush(Bounds, FVector(4000.f, 4000.f, 2000.f));
    ApplyRecipeProperties(Actor, Recipe, false, Problems);
    return Actor;
}

// Place a continuous platform with the game's terrain collision and its top at the spawn's ground height.
bool PlaceFloor(ULevel* Level, float FloorSize, TArray<FString>& Problems)
{
    UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, P4TerrainCubePath);
    auto* Floor = Mesh ? Cast<AStaticMeshActor>(
        Place(Level, AStaticMeshActor::StaticClass(), FVector::ZeroVector, 0.f)) : nullptr;
    if (!Floor)
    {
        Problems.Add(TEXT("The starter floor could not be placed. Add your ground to the Ground sublevel."));
        return false;
    }
    const FBox Bounds = Mesh->GetBoundingBox();
    const FVector Size = Bounds.GetSize();
    const FVector Scale(FloorSize / Size.X, FloorSize / Size.Y, 100.f / Size.Z);
    const FVector Center = Bounds.GetCenter();
    Floor->SetActorScale3D(Scale);
    Floor->SetActorLocation(FVector(-Center.X, -Center.Y, -Bounds.Max.Z) * Scale);
    Floor->SetActorLabel(TEXT("Starter Floor"));
    Floor->GetStaticMeshComponent()->SetStaticMesh(Mesh);
    FString Error;
    if (!P4SetCreatorGroundType(Floor, {TEXT("Soil"), P4SoilGroundTag}, Error))
    {
        Problems.Add(TEXT("The starter floor could not get terrain collision. ") + Error);
        Floor->GetWorld()->EditorDestroyActor(Floor, true);
        return false;
    }
    return true;
}

// The level of World named Base_Part, or the persistent level for an empty Part or a sublevel that is not loaded.
ULevel* LevelFor(UWorld* World, const FString& Base, const std::string& Part, bool& Found)
{
    Found = Part.empty();
    if (Part.empty())
        return World->PersistentLevel;
    const FString Wanted = Base + TEXT("_") + Wide(Part);
    for (ULevelStreaming* Streaming : World->GetStreamingLevels())
        if (Streaming && FPackageName::GetShortName(Streaming->GetWorldAssetPackageName()) == Wanted && Streaming->GetLoadedLevel())
        {
            Found = true;
            return Streaming->GetLoadedLevel();
        }
    return World->PersistentLevel;
}

using FValues = std::vector<std::pair<std::string, std::string>>;

// The recipe's world settings the level has left as the class has them.
FValues UnsetWorldSettings(UWorld* World, const NL::Recipe& Recipe)
{
    FValues Unset;
    const AWorldSettings* Settings = World->GetWorldSettings();
    for (const auto& Value : Recipe.WorldSettings)
    {
        const FProperty* Property = Settings ? FindFProperty<FProperty>(Settings->GetClass(), *Wide(Value.first)) : nullptr;
        if (!Property || Property->Identical_InContainer(Settings, Settings->GetClass()->GetDefaultObject()))
            Unset.push_back(Value);
    }
    return Unset;
}

void SetWorldSettings(UWorld* World, const FValues& Values, TArray<FString>& Added, TArray<FString>& Problems)
{
    AWorldSettings* Settings = World->GetWorldSettings();
    if (!Settings || Settings->GetClass()->GetName() != TEXT("MyWorldSettings"))
    {
        Problems.Add(TEXT("The level's World Settings are not the game's. Set up the project from Kadan's Import page first."));
        return;
    }
    for (const auto& Value : Values)
    {
        FString Why;
        if (SetText(Settings, Value.first, Value.second, Why))
            Added.Add(TEXT("World Settings: ") + Wide(Value.first));
        else
            Problems.Add(TEXT("Kadan could not set ") + Why + TEXT("."));
    }
    Settings->PostEditChange();
}

// Wires BP_EnvController's CarrotSkySphere reference to the persistent level's BP_CarrotSkySphere actor, matching
// every stock map (134/134) so runtime environment transitions drive the sky sphere as well as lights and fog.
void LinkSkySphereToEnvController(UWorld* World, TArray<FString>& Added, TArray<FString>& Problems)
{
    if (!World || !World->PersistentLevel)
        return;
    UClass* EnvClass = ClassAt(Wide(NL::kEnv));
    UClass* SkyClass = ClassAt(Wide(NL::kSky));
    if (!EnvClass || !SkyClass)
        return;
    AActor* EnvActor = nullptr;
    AActor* SkyActor = nullptr;
    for (AActor* Actor : World->PersistentLevel->Actors)
    {
        if (!IsValid(Actor))
            continue;
        if (!EnvActor && Actor->IsA(EnvClass))
            EnvActor = Actor;
        else if (!SkyActor && Actor->IsA(SkyClass))
            SkyActor = Actor;
    }
    if (!EnvActor || !SkyActor)
        return;
    FObjectProperty* Prop = FindFProperty<FObjectProperty>(EnvActor->GetClass(), TEXT("CarrotSkySphere"));
    if (!Prop)
        return;
    if (Prop->GetObjectPropertyValue_InContainer(EnvActor) == SkyActor)
        return;
    if (!Prop->PropertyClass || !SkyActor->IsA(Prop->PropertyClass))
    {
        Problems.Add(TEXT("Kadan could not link CarrotSkySphere on BP_EnvController: incompatible class."));
        return;
    }
    EnvActor->Modify();
    Prop->SetObjectPropertyValue_InContainer(EnvActor, SkyActor);
    EnvActor->PostEditChange();
    Added.Add(TEXT("BP_EnvController: CarrotSkySphere"));
}

// The Lightmass settings the game builds its own levels with, which the creator's own Build Lighting then uses: its
// environment's, with ambient occlusion and its material mask, which the game's terrain materials read. Settings the
// creator changed stay, with ambient occlusion and its mask turned on, unless Force is set (updating environment).
void SetGameLightmass(UWorld* World, TArray<FString>& Added, bool Force = false)
{
    AWorldSettings* Settings = World->GetWorldSettings();
    const FProperty* Property = Settings ? FindFProperty<FProperty>(AWorldSettings::StaticClass(), TEXT("LightmassSettings")) : nullptr;
    if (!Property)
        return;
    const AWorldSettings* Defaults = Settings->GetClass()->GetDefaultObject<AWorldSettings>();
    FLightmassWorldInfoSettings Lightmass = Force && Defaults ? Defaults->LightmassSettings : Settings->LightmassSettings;
    FString From;
    if (Force || Property->Identical_InContainer(Settings, Defaults))
        P4GameLightmassSettings(World, Lightmass, From);
    else if (Lightmass.bUseAmbientOcclusion && Lightmass.bGenerateAmbientOcclusionMaterialMask)
        return;
    else
        P4UseGameAmbientOcclusion(Lightmass);
    Settings->Modify();
    Settings->LightmassSettings = Lightmass;
    Settings->PostEditChange();
    Added.Add(From.IsEmpty() ? FString(TEXT("World Settings: Lightmass ambient occlusion and its material mask"))
                             : TEXT("World Settings: the game's Lightmass settings from ") + FPackageName::GetShortName(
                                   FPackageName::ObjectPathToPackageName(From)) +
            TEXT(", with ambient occlusion and its material mask"));
}

void BuildNavigation(UWorld* World, TArray<FString>& Added, TArray<FString>& Problems)
{
    // The game's three navigation meshes, built in the level under the game's own navigation system. The game
    // discards a mesh the engine's system builds (docs/internals/navigation.md).
    TArray<FString> Built;
    FString Error;
    if (P4BuildGameNavigation(World, Built, Error))
        Added.Add(TEXT("the level's navigation (") + FString::Join(Built, TEXT(", ")) + TEXT(")"));
    else
        Problems.Add(TEXT("The navigation was not built: ") + Error);
}

// The area numbers the mod's other areas are built for: their forms' levels, and the area levels in any of the mod's
// folders, the old shared Maps folder too, that no form names yet.
std::vector<unsigned> TakenNumbers(const FString& PackageRoot)
{
    std::vector<unsigned> Taken;
    const auto Take = [&](const FString& Leaf)
    {
        if (const unsigned Area = NL::AreaOf(Utf8(Leaf)))
            Taken.push_back(Area);
    };
    IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    TArray<FAssetData> Assets;
    Registry.GetAssetsByPath(FName(*PackageRoot), Assets, true);
    for (const FAssetData& Data : Assets)
        if (Data.AssetClass == UWorld::StaticClass()->GetFName())
            Take(Data.AssetName.ToString());
        else if (Data.AssetClass == UP4NewArea::StaticClass()->GetFName())
            if (const UP4NewArea* Form = Cast<UP4NewArea>(Data.GetAsset()))
                Take(FPackageName::GetShortName(Form->Level.ToSoftObjectPath().GetLongPackageName()));
    return Taken;
}

// Saves levels' packages, without asking. PromptForCheckoutAndSave, the editor's own, saves nothing in an editor that
// runs unattended, as scripts and tests do: it returns as if someone had cancelled.
bool SaveLevels(const TArray<UPackage*>& Packages)
{
    return UEditorLoadingAndSavingUtils::SavePackages(Packages, false);
}

bool SaveAsset(UObject* Asset, FString& Error)
{
    UPackage* Package = Asset->GetOutermost();
    const FString File = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetAssetPackageExtension());
    if (!UPackage::SavePackage(Package, Asset, RF_Public | RF_Standalone, *File, GError, nullptr, false, true, SAVE_NoError))
    {
        Error = TEXT("Kadan could not save ") + Package->GetName() + TEXT(".");
        return false;
    }
    return true;
}

// Levels are the form's: one, or a cave's floors in order.
UObject* MakeForm(EP4LevelKind Kind, const FString& Package, const FString& Id, const TArray<FString>& Levels,
    const FP4NewLevelOptions& Options, FString& Error)
{
    const auto LevelAt = [&](int32 Index)
    {
        return TSoftObjectPtr<UWorld>(
            FSoftObjectPath(Levels[Index] + TEXT(".") + FPackageName::GetShortName(Levels[Index])));
    };
    UPackage* Made = CreatePackage(*Package);
    const FName Name(*FPackageName::GetShortName(Package));
    const FString Display = Wide(NL::Capital(Utf8(Id)));
    UObject* Form = nullptr;
    if (Kind == EP4LevelKind::Cave)
    {
        UP4NewCave* Cave = NewObject<UP4NewCave>(Made, Name, RF_Public | RF_Standalone | RF_Transactional);
        Cave->ShortName = Id;
        Cave->DisplayName = Display;
        for (int32 Index = 0; Index < Levels.Num(); ++Index)
            Cave->Floors.Add(LevelAt(Index));
        Cave->PikminShown = {EP4AreaPikmin::Red};
        Form = Cave;
    }
    else if (Kind == EP4LevelKind::Area || Kind == EP4LevelKind::NightArea)
    {
        UP4NewArea* Area = NewObject<UP4NewArea>(Made, Name, RF_Public | RF_Standalone | RF_Transactional);
        Area->ShortName = Id;
        Area->DisplayName = Display;
        Area->Level = LevelAt(0);
        Area->Pikmin = {EP4AreaPikmin::Red};
        Area->bExplore = Options.bExplore;
        Area->bOlimar = Options.bOlimar;
        if (Kind == EP4LevelKind::NightArea)
            Area->Nights.AddDefaulted();
        Form = Area;
    }
    else
    {
        UP4DandoriStage* Stage = NewObject<UP4DandoriStage>(Made, Name, RF_Public | RF_Standalone | RF_Transactional);
        Stage->ShortName = Id;
        Stage->DisplayName = Display;
        Stage->Level = LevelAt(0);
        Stage->Menu = Kind == EP4LevelKind::Challenge ? EP4DandoriMenu::Challenge
            : Kind == EP4LevelKind::HubBattle        ? EP4DandoriMenu::HubBattle
                                                     : EP4DandoriMenu::TitleBattle;
        Form = Stage;
    }
    FAssetRegistryModule::AssetCreated(Form);
    return SaveAsset(Form, Error) ? Form : nullptr;
}
} // namespace

FText P4LevelKindName(EP4LevelKind Kind)
{
    switch (Kind)
    {
    case EP4LevelKind::Area: return FText::FromString(TEXT("New area"));
    case EP4LevelKind::Challenge: return FText::FromString(TEXT("Dandori Challenge"));
    case EP4LevelKind::HubBattle: return FText::FromString(TEXT("Dandori Battle"));
    case EP4LevelKind::NightArea: return FText::FromString(TEXT("New area with a Night Expedition"));
    case EP4LevelKind::Cave: return FText::FromString(TEXT("New cave"));
    case EP4LevelKind::CaveLastFloor: return FText::FromString(TEXT("Cave: last floor"));
    default: return FText::FromString(TEXT("Title screen Dandori Battle"));
    }
}

FText P4LevelKindTip(EP4LevelKind Kind)
{
    switch (Kind)
    {
    case EP4LevelKind::Area: return FText::FromString(TEXT("Story area (day)."));
    case EP4LevelKind::NightArea:
        return FText::FromString(TEXT("Story area with a Night Expedition (Lumiknoll and glow sources)."));
    case EP4LevelKind::Cave: return FText::FromString(TEXT("Multi-floor cave."));
    case EP4LevelKind::CaveLastFloor: return FText::FromString(TEXT("Final cave floor with exit."));
    case EP4LevelKind::Challenge:
        return FText::FromString(TEXT("Timed single-player Dandori Challenge (hub list)."));
    case EP4LevelKind::HubBattle:
        return FText::FromString(TEXT("Dandori Battle vs CPU (hub list)."));
    default: return FText::FromString(TEXT("Dandori Battle (title screen list)."));
    }
}

namespace
{
// One level New level makes: its recipe and names.
struct FPlannedLevel
{
    NL::Recipe Recipe;
    NL::Names Names;
};

// Makes and saves one planned level and its sublevels, and leaves it open. False, with Error, when it or one of its
// sublevels could not be made, or when Another level is to take its place and it could not be saved.
bool MakeLevel(const FPlannedLevel& Planned, bool Navigation, bool Another, FP4NewLevelResult& Out, FString& Error)
{
    P4Kadan::FSuppressBlueprintEditTracking SuppressBpEdits;
    const NL::Recipe& Recipe = Planned.Recipe;
    const FString Package = Wide(Planned.Names.World);
    UWorld* World = GEditor->NewMap();
    if (!World || !FEditorFileUtils::SaveMap(World, FPackageName::LongPackageNameToFilename(Package, FPackageName::GetMapPackageExtension())))
    {
        Error = TEXT("Kadan could not make the level ") + Package + TEXT(".");
        return false;
    }
    World = GEditor->GetEditorWorldContext().World();
    for (size_t i = 0; i < Planned.Names.Sublevels.size(); ++i)
    {
        const FString Sublevel = Wide(Planned.Names.Sublevels[i]);
        const std::string& Part = i < Recipe.Sublevels.size() ? Recipe.Sublevels[i] : std::string();
        UClass* StreamingClass = NL::IsDynamicSublevelPart(Part)
            ? static_cast<UClass*>(ULevelStreamingDynamic::StaticClass())
            : static_cast<UClass*>(ULevelStreamingAlwaysLoaded::StaticClass());
        ULevelStreaming* Streaming = UEditorLevelUtils::CreateNewStreamingLevelForWorld(*World, StreamingClass,
            FPackageName::LongPackageNameToFilename(Sublevel, FPackageName::GetMapPackageExtension()), false, nullptr);
        if (!Streaming || !Streaming->GetLoadedLevel())
        {
            Error = TEXT("Kadan could not make the sublevel ") + Sublevel + TEXT(".");
            return false;
        }
        Streaming->SetShouldBeVisibleInEditor(true);
        Out.Sublevels.Add(Sublevel);
    }
    World->SetCurrentLevel(World->PersistentLevel);
    const FString Base = Wide(Planned.Names.Base);
    TArray<FString> Added;
    for (const NL::Actor& Actor : Recipe.Actors)
    {
        bool Found = false;
        if (PlaceRecipeActor(LevelFor(World, Base, Actor.Sublevel, Found), Actor, Out.Problems))
            Added.AddUnique(TEXT("the ") + Wide(Actor.Label));
    }
    LinkSkySphereToEnvController(World, Added, Out.Problems);
    bool Found = false;
    if (PlaceFloor(LevelFor(World, Base, "Ground", Found), float(Recipe.FloorSize), Out.Problems))
        Added.Add(TEXT("a starter floor"));
    if (!Recipe.WorldSettings.empty())
        SetWorldSettings(World, Recipe.WorldSettings, Added, Out.Problems);
    SetGameLightmass(World, Added);
    if (Navigation)
        BuildNavigation(World, Added, Out.Problems);
    for (const FString& One : Added)
        Out.Added.AddUnique(One);
    // The new level's own packages, and nothing else the editor holds.
    TArray<UPackage*> Own{World->GetOutermost()};
    for (ULevelStreaming* Streaming : World->GetStreamingLevels())
        if (Streaming && Streaming->GetLoadedLevel())
            Own.AddUnique(Streaming->GetLoadedLevel()->GetOutermost());
    if (!SaveLevels(Own))
    {
        if (Another)
        {
            Error = Package + TEXT(" could not be saved, so Kadan stopped before making the next floor. Check that its folder can be written to, then delete the cave's new levels and make it again.");
            return false;
        }
        Out.Problems.Add(TEXT("Some of the new level's packages were not saved. Save them from File > Save All."));
    }
    return true;
}
} // namespace

namespace
{
// What New level would make for the ID: each level's recipe and names, and the worlds in order. False, with what to
// change in Error, when the ID or the number of floors cannot be used, or one of the packages is there already or
// would have a path too long to save. Nothing is made or imported.
bool PlanLevels(EP4LevelKind Kind, const FP4ModDescriptor& Mod, const FString& Id, const FP4NewLevelOptions& Options,
    std::vector<FPlannedLevel>& Planned, TArray<FString>& Worlds, FString& Error,
    const LT::Template* PreloadedTemplate = nullptr, LT::Template* OutTemplate = nullptr)
{
    Error.Reset();
    FP4ModNames Names;
    if (!IsInGameThread() || !GEditor || !P4ModDerivedNames(Mod, Names, Error))
    {
        if (Error.IsEmpty())
            Error = TEXT("New level runs in the editor, for a saved mod.");
        return false;
    }
    if (Kind == EP4LevelKind::CaveLastFloor)
    {
        Error = TEXT("Choose New cave, which makes all of a cave's floors.");
        return false;
    }
    const bool Cave = Kind == EP4LevelKind::Cave;
    const int32 Floors = Cave ? Options.Floors : 1;
    if (Floors < 1 || Floors > int32(NL::kMostFloors))
    {
        Error = TEXT("A cave has from 1 to 16 floors.");
        return false;
    }
    const std::vector<unsigned> Taken = TakenNumbers(Names.PackageRoot);
    Planned.clear();
    Worlds.Reset();
    TArray<FString> Packages;
    TArray<NL::Kind> FloorKinds;
    for (int32 Floor = 0; Floor < Floors; ++Floor)
    {
        const NL::Kind K = Cave && Floor + 1 == Floors ? NL::Kind::CaveLastFloor : CoreKind(Kind);
        FPlannedLevel One;
        unsigned Number = 0;
        NL::Refusal Why;
        if (!NL::Plan(K, Utf8(Names.PackageRoot), Utf8(Id), Taken, One.Names, Number, Why, unsigned(Floor)))
        {
            Error = Wide(Why.Message);
            return false;
        }
        Worlds.Add(Wide(One.Names.World));
        Packages.Add(Wide(One.Names.World));
        Packages.AddUnique(Wide(One.Names.Form));
        for (const std::string& Sublevel : One.Names.Sublevels)
            Packages.Add(Wide(Sublevel));
        FloorKinds.Add(K);
        Planned.push_back(std::move(One));
    }
    for (const FString& Package : Packages)
    {
        if (FPackageName::DoesPackageExist(Package) || FindPackage(nullptr, *Package))
        {
            Error = Package + TEXT(" already exists. Choose another ID.");
            return false;
        }
        // Each level is in folders of its own, as the game's are, so its files' paths are longer than its name. The
        // longest is a level's lighting build data, which its first lighting build saves beside it.
        const FString File = FPaths::ConvertRelativePathToFull(FPackageName::LongPackageNameToFilename(
            Package + TEXT("_BuiltData"), FPackageName::GetAssetPackageExtension()));
        if (File.Len() >= FPlatformMisc::GetMaxPathLength())
        {
            Error = FString::Printf(TEXT("A file of %s would have a path of %d characters, longer than Windows takes. Choose a shorter ID."),
                *FPackageName::GetShortName(Package), File.Len());
            return false;
        }
    }
    LT::Template LoadedTemplate;
    const LT::Template* ActiveTemplate = nullptr;
    const bool HasBaseLevel = !Options.BaseLevel.TrimStartAndEnd().IsEmpty();
    if (HasBaseLevel)
    {
        if (PreloadedTemplate)
        {
            ActiveTemplate = PreloadedTemplate;
        }
        else
        {
            if (!ReadStockBaseTemplate(Options.BaseLevel, LoadedTemplate, Error))
                return false;
            ActiveTemplate = &LoadedTemplate;
        }
        if (OutTemplate)
            *OutTemplate = *ActiveTemplate;
    }
    for (int32 Floor = 0; Floor < Floors; ++Floor)
    {
        const NL::Kind K = FloorKinds[Floor];
        Planned[Floor].Recipe =
            ActiveTemplate ? LT::ApplyTemplate(K, NL::RecipeFor(K), *ActiveTemplate) : NL::RecipeFor(K);
    }
    return true;
}

bool MakeNewLevelWithTemplate(EP4LevelKind Kind, const FP4ModDescriptor& Mod, const FString& Id,
    const FP4NewLevelOptions& Options, const LT::Template* PreloadedTemplate, FP4NewLevelResult& Out, FString& Error)
{
    Out = FP4NewLevelResult();
    std::vector<FPlannedLevel> Planned;
    TArray<FString> Worlds;
    if (!PlanLevels(Kind, Mod, Id, Options, Planned, Worlds, Error, PreloadedTemplate))
        return false;
    const bool Cave = Kind == EP4LevelKind::Cave;
    const int32 Floors = Cave ? Options.Floors : 1;
    for (const FPlannedLevel& One : Planned)
    {
        TArray<FString> Missing, Told;
        if (!HaveGameObjects(RecipePaths(One.Recipe), Options.ImportClasses, Missing, &Told))
        {
            Error = TEXT("Missing required game assets: ") + FString::Join(Missing, TEXT(", ")) +
                TEXT(". Import them in Kadan Import first.") +
                (Told.Num() ? TEXT(" Import log: ") + FString::Join(Told, TEXT(" ")) : FString());
            return false;
        }
    }
    // The creator's open levels are saved or kept as they choose before the new one replaces them.
    if (Options.AskToSave && !FEditorFileUtils::SaveDirtyPackages(true, true, true))
    {
        Error = TEXT("New level was cancelled.");
        return false;
    }
    // From a cave's last floor to its first, which is left open.
    for (int32 Floor = Floors - 1; Floor >= 0; --Floor)
        if (!MakeLevel(Planned[Floor], Options.Open, Floor > 0, Out, Error))
            return false;
    Out.World = Worlds[0];
    if (Cave)
        Out.Floors = Worlds;
    if (UObject* Form = MakeForm(Kind, Wide(Planned[0].Names.Form), Id, Worlds, Options, Error))
        Out.Form = Form->GetOutermost()->GetName();
    else
        Out.Problems.Add(Error);
    Error.Reset();
    return true;
}
} // namespace

bool P4AddFloorToCave(UP4NewCave* Cave, FP4NewLevelResult& Out, FString& Error)
{
    Out = FP4NewLevelResult();
    Error.Reset();
    if (!IsInGameThread() || !GEditor || !IsValid(Cave))
    {
        Error = TEXT("Open a saved New cave asset first.");
        return false;
    }
    const int32 NewIndex = Cave->Floors.Num();
    if (NewIndex >= int32(NL::kMostFloors))
    {
        Error = TEXT("A cave can have at most 16 floors.");
        return false;
    }
    const FString CavePackage = Cave->GetOutermost()->GetName();
    TArray<FP4ModDescriptor> Mods;
    P4ListModDescriptors(FPaths::ProjectDir(), Mods, Error);
    FString PackageRoot;
    for (const FP4ModDescriptor& Mod : Mods)
    {
        FP4ModNames ModNames;
        FString Ignored;
        if (P4ModDerivedNames(Mod, ModNames, Ignored) &&
            CavePackage.StartsWith(ModNames.PackageRoot + TEXT("/"), ESearchCase::IgnoreCase))
        {
            PackageRoot = ModNames.PackageRoot;
            break;
        }
    }
    if (PackageRoot.IsEmpty())
    {
        const int32 MapsAt = CavePackage.Find(TEXT("/Maps/"), ESearchCase::IgnoreCase);
        PackageRoot = MapsAt != INDEX_NONE ? CavePackage.Left(MapsAt) : FPackageName::GetLongPackagePath(CavePackage);
    }
    const FString Id = Cave->ShortName.TrimStartAndEnd();
    if (Id.IsEmpty())
    {
        Error = TEXT("Set Short Name on this cave asset before adding a floor.");
        return false;
    }
    FPlannedLevel Planned;
    unsigned Number = 0;
    NL::Refusal Why;
    const std::vector<unsigned> Taken = TakenNumbers(PackageRoot);
    if (!NL::Plan(NL::Kind::CaveLastFloor, Utf8(PackageRoot), Utf8(Id), Taken, Planned.Names, Number, Why,
            unsigned(NewIndex)))
    {
        Error = Wide(Why.Message);
        return false;
    }
    TArray<FString> Packages{Wide(Planned.Names.World)};
    for (const std::string& Sublevel : Planned.Names.Sublevels)
        Packages.Add(Wide(Sublevel));
    for (const FString& Package : Packages)
        if (FPackageName::DoesPackageExist(Package) || FindPackage(nullptr, *Package))
        {
            Error = Package + TEXT(" already exists.");
            return false;
        }
    Planned.Recipe = NL::RecipeFor(NL::Kind::CaveLastFloor);
    TArray<FString> Missing, Told;
    if (!HaveGameObjects(RecipePaths(Planned.Recipe), true, Missing, &Told))
    {
        Error = TEXT("Missing required game assets: ") + FString::Join(Missing, TEXT(", ")) +
            TEXT(". Import them in Kadan Import first.");
        return false;
    }
    if (!FEditorFileUtils::SaveDirtyPackages(true, true, true))
    {
        Error = TEXT("Adding a floor was cancelled.");
        return false;
    }
    if (!MakeLevel(Planned, true, false, Out, Error))
        return false;
    const FString NewWorld = Wide(Planned.Names.World);
    Out.World = NewWorld;
    Out.Form = CavePackage;
    Cave->Modify();
    Cave->Floors.Add(TSoftObjectPtr<UWorld>(FSoftObjectPath(NewWorld + TEXT(".") + FPackageName::GetShortName(NewWorld))));
    if (!SaveAsset(Cave, Error))
        Out.Problems.Add(Error);
    Error.Reset();
    return true;
}

bool P4CheckNewLevel(EP4LevelKind Kind, const FP4ModDescriptor& Mod, const FString& Id, const FP4NewLevelOptions& Options,
    FString& Error)
{
    std::vector<FPlannedLevel> Planned;
    TArray<FString> Worlds;
    return PlanLevels(Kind, Mod, Id, Options, Planned, Worlds, Error);
}

bool P4MakeNewLevel(EP4LevelKind Kind, const FP4ModDescriptor& Mod, const FString& Id, const FP4NewLevelOptions& Options,
    FP4NewLevelResult& Out, FString& Error)
{
    return MakeNewLevelWithTemplate(Kind, Mod, Id, Options, nullptr, Out, Error);
}

bool P4ListBaseLevels(EP4LevelKind Kind, bool IncludeAll, TArray<FP4BaseLevelEntry>& Out, FString& Error)
{
    Out.Reset();
    Error.Reset();
    const NL::Kind K = CoreKind(Kind);
    Out.Add({FString(), TEXT("Default — ") + Wide(LT::DisplayLabel(LT::DefaultBasePackage(K))), true});
    const FP4KadanImportSettings Settings = SavedImportSettings();
    TArray<FString> FoundPackages;
    if (!Settings.GamePaks.IsEmpty() && !Settings.Retoc.IsEmpty())
    {
        FP4KadanContainerIndex Index;
        TArray<FP4KadanContainerPackage> Packages;
        if (!P4KadanReadContainerIndex(Settings, Index, Error) || !Index.Enumerate(Packages, Error))
            return false;
        for (const FP4KadanContainerPackage& Pkg : Packages)
            if (Pkg.IsMap)
                FoundPackages.Add(Pkg.Package);
    }
    else if (!Settings.GameFolder.IsEmpty() && IFileManager::Get().DirectoryExists(*Settings.GameFolder))
    {
        TArray<FString> Files;
        IFileManager::Get().FindFilesRecursive(Files, *Settings.GameFolder, TEXT("*_P.umap"), true, false);
        for (const FString& File : Files)
        {
            FString Norm = File;
            FPaths::NormalizeFilename(Norm);
            const int32 At = Norm.Find(TEXT("/Carrot4/Maps/"), ESearchCase::IgnoreCase);
            if (At == INDEX_NONE)
                continue;
            FString Pkg = TEXT("/Game") + FPaths::ChangeExtension(Norm.Mid(At), TEXT(""));
            FoundPackages.AddUnique(Pkg);
        }
    }
    else
    {
        Error = TEXT("Set the game Paks folder and retoc in Kadan Import to choose another stock level.");
        return false;
    }
    TArray<FP4BaseLevelEntry> Matching, Other;
    for (const FString& Package : FoundPackages)
    {
        const std::string Utf = Utf8(Package);
        if (!LT::IsPersistentStockMap(Utf))
            continue;
        const bool Match = LT::MatchesKind(K, Utf);
        if (!Match && !IncludeAll)
            continue;
        FP4BaseLevelEntry Entry{Package, Wide(LT::DisplayLabel(Utf)), Match};
        (Match ? Matching : Other).Add(MoveTemp(Entry));
    }
    const auto ByPackage = [](const FP4BaseLevelEntry& A, const FP4BaseLevelEntry& B) { return A.Package < B.Package; };
    Matching.Sort(ByPackage);
    Other.Sort(ByPackage);
    Out.Append(MoveTemp(Matching));
    Out.Append(MoveTemp(Other));
    return true;
}

bool P4SetUpLevel(UWorld* World, EP4LevelKind Kind, bool BuildNav, FP4NewLevelResult& Out, FString& Error)
{
    FP4SetUpLevelOptions Options;
    Options.BuildNavigation = BuildNav;
    return P4SetUpLevel(World, Kind, Options, Out, Error);
}

bool P4SetUpLevel(
    UWorld* World, EP4LevelKind Kind, const FP4SetUpLevelOptions& Options, FP4NewLevelResult& Out, FString& Error)
{
    P4Kadan::FSuppressBlueprintEditTracking SuppressBpEdits;
    Out = FP4NewLevelResult();
    Error.Reset();
    if (!IsInGameThread() || !IsValid(World) || !World->PersistentLevel)
    {
        Error = TEXT("Open the level to set up first.");
        return false;
    }
    NL::Recipe Recipe;
    if (!ResolveRecipe(CoreKind(Kind), Options.BaseLevel, Recipe, Error))
        return false;
    TArray<FString> Missing;
    if (!HaveGameObjects(ClassPaths(Recipe), true, Missing))
    {
        Error = TEXT("Missing required game assets: ") + FString::Join(Missing, TEXT(", ")) +
            TEXT(". Import them in Kadan Import first.");
        return false;
    }
    Out.World = World->GetOutermost()->GetName();
    FString Base = FPackageName::GetShortName(Out.World);
    Base.RemoveFromEnd(TEXT("_P"));
    // What the level and its loaded sublevels hold, by the recipe's classes.
    TArray<AActor*> Actors;
    for (ULevel* Level : World->GetLevels())
        if (Level)
            for (AActor* Actor : Level->Actors)
                if (IsValid(Actor))
                    Actors.Add(Actor);
    TMap<FString, int32> Have, Placed;
    for (const NL::Actor& Entry : Recipe.Actors)
    {
        const FString Path = Wide(Entry.Class);
        if (Have.Contains(Path))
            continue;
        UClass* Class = ClassAt(Path);
        // Stock camps have sibling Blueprint variants (e.g. GPodCampCave01_C alongside GPodCampSimple_C, or
        // GOnyonCamp01_C alongside GOnyonCampSimple_C) under GPodCampBase_C / GOnyonCampBase_C. Count any sibling
        // camp variant so Set up level does not spawn a duplicate starter camp on top of a stock camp.
        UClass* MatchClass = Class;
        if (Class && (Entry.Class == NL::kShipCamp || Entry.Class == NL::kOnionCamp))
        {
            UClass* Super = Class->GetSuperClass();
            const FString ExpectedBase =
                Entry.Class == NL::kShipCamp ? TEXT("GPodCampBase_C") : TEXT("GOnyonCampBase_C");
            if (Super && Super->GetName() == ExpectedBase)
                MatchClass = Super;
        }
        int32 Count = 0;
        for (AActor* Actor : Actors)
            Count += MatchClass && Actor->IsA(MatchClass);
        Have.Add(Path, Count);
    }
    TArray<const NL::Actor*> Lacked;
    for (const NL::Actor& Entry : Recipe.Actors)
    {
        const FString Path = Wide(Entry.Class);
        if (Placed.FindOrAdd(Path)++ >= Have[Path])
            Lacked.Add(&Entry);
    }
    // The game's objects named by what Set up adds (or updates) are imported as the classes were, before anything is
    // placed or changed. SetText tells of one that is still missing.
    const FValues Settings = UnsetWorldSettings(World, Recipe);
    TArray<FString> Named, StillMissing;
    for (const NL::Actor* Entry : Lacked)
        for (const auto& Value : Entry->Properties)
            if (NL::NamesObject(Value.second))
                Named.AddUnique(Wide(Value.second));
    if (Options.UpdateExistingEnvironment)
        for (const NL::Actor& Entry : Recipe.Actors)
            if (Entry.Class == NL::kEnv || Entry.Class == NL::kSky)
                for (const auto& Value : Entry.Properties)
                    if (NL::NamesObject(Value.second))
                        Named.AddUnique(Wide(Value.second));
    for (const auto& Value : Settings)
        if (NL::NamesObject(Value.second))
            Named.AddUnique(Wide(Value.second));
    HaveGameObjects(Named, true, StillMissing);
    for (const NL::Actor* Each : Lacked)
    {
        const NL::Actor& Entry = *Each;
        bool Found = false;
        ULevel* Level = LevelFor(World, Base, Entry.Sublevel, Found);
        if (!Found && Entry.Sublevel == NL::kNightPart)
        {
            // Anywhere else it would be there by day too.
            const FString Sublevel = FPackageName::GetLongPackagePath(Out.World) / TEXT("Sublevels") /
                (Base + TEXT("_") + Wide(Entry.Sublevel));
            ULevelStreaming* Made = nullptr;
            if (FPackageName::DoesPackageExist(Out.World) && !FPackageName::DoesPackageExist(Sublevel) &&
                !FindPackage(nullptr, *Sublevel))
            {
                ULevel* Current = World->GetCurrentLevel();
                UClass* StreamingClass = NL::IsDynamicSublevelPart(Entry.Sublevel)
                    ? static_cast<UClass*>(ULevelStreamingDynamic::StaticClass())
                    : static_cast<UClass*>(ULevelStreamingAlwaysLoaded::StaticClass());
                Made = UEditorLevelUtils::CreateNewStreamingLevelForWorld(*World, StreamingClass,
                    FPackageName::LongPackageNameToFilename(Sublevel, FPackageName::GetMapPackageExtension()), false,
                    nullptr);
                if (Made)
                    Made->SetShouldBeVisibleInEditor(true);
                World->SetCurrentLevel(Current);
            }
            if (!Made || !Made->GetLoadedLevel())
            {
                Out.Problems.AddUnique(TEXT("Save the level and add a sublevel named ") + FPackageName::GetShortName(Sublevel) +
                    TEXT(" to it, then set it up again. The night's objects go there."));
                continue;
            }
            Out.Sublevels.Add(Sublevel);
            Out.Added.Add(TEXT("the sublevel ") + FPackageName::GetShortName(Sublevel));
            Level = Made->GetLoadedLevel();
            Found = true;
        }
        if (PlaceRecipeActor(Level, Entry, Out.Problems))
            Out.Added.Add(TEXT("the ") + Wide(Entry.Label) +
                (Found ? FString() : TEXT(" (in the level itself: it has no ") + Base + TEXT("_") + Wide(Entry.Sublevel) + TEXT(" sublevel)")));
    }
    bool UpdatedEnvironment = false;
    {
        // Wrap updating existing environment, sky and Lightmass settings in a transaction so Ctrl+Z restores them.
        TUniquePtr<FScopedTransaction> EnvTransaction;
        if (Options.UpdateExistingEnvironment)
        {
            EnvTransaction = MakeUnique<FScopedTransaction>(
                FText::FromString(TEXT("Set up level: update existing lighting & sky")));
            // Suspend native previews so real saved properties (including SkyLight.SourceType) are updated cleanly.
            {
                FP4SuspendNativePreviews Suspended;
                for (const NL::Actor& Entry : Recipe.Actors)
                {
                    if (Entry.Class != NL::kEnv && Entry.Class != NL::kSky)
                        continue;
                    UClass* Class = ClassAt(Wide(Entry.Class));
                    if (!Class)
                        continue;
                    for (AActor* Actor : Actors)
                        if (IsValid(Actor) && Actor->IsA(Class))
                        {
                            if (UpdateExistingActorFromRecipe(Actor, Entry, Out.Problems))
                            {
                                UpdatedEnvironment = true;
                                Out.Added.AddUnique(TEXT("updated ") + Wide(Entry.Label));
                            }
                        }
                }
            }
        }
        if (!Settings.empty())
            SetWorldSettings(World, Settings, Out.Added, Out.Problems);
        LinkSkySphereToEnvController(World, Out.Added, Out.Problems);
        SetGameLightmass(World, Out.Added, Options.UpdateExistingEnvironment && UpdatedEnvironment);
        if (EnvTransaction && !UpdatedEnvironment)
            EnvTransaction->Cancel();
    }
    if (UpdatedEnvironment)
        P4RefreshNativeEnvironmentPreviews(World);
    // The controller Set up added lights the level as the game does, with its own sun, sky light and fog. Lights the
    // level already had shine too, so the level is lit twice and looks washed out.
    if (Lacked.ContainsByPredicate([](const NL::Actor* Entry) { return Entry->Class == NL::kEnv; }))
    {
        TArray<FString> Own;
        for (AActor* Actor : Actors)
            if (IsValid(Actor) && (Actor->IsA(ADirectionalLight::StaticClass()) || Actor->IsA(ASkyLight::StaticClass())))
                Own.Add(Actor->GetActorLabel());
        if (Own.Num())
            Out.Problems.Add(TEXT("Level has its own directional/sky light (") + FString::Join(Own, TEXT(", ")) +
                TEXT(") while BP_EnvController also lights the scene, so it is lit twice. Remove the extra lights or change EnvParamSceneDay on BP_EnvController."));
    }
    if (Kind == EP4LevelKind::NightArea)
        Out.Problems.Add(TEXT("Add the night under Nights in the area's New area form, if it is not there."));
    // Sublevels the game would hide.
    for (ULevelStreaming* Streaming : World->GetStreamingLevels())
        if (Streaming && !FPackageName::GetShortName(Streaming->GetWorldAssetPackageName()).Contains(Base))
            Out.Problems.Add(TEXT("Rename the sublevel ") + FPackageName::GetShortName(Streaming->GetWorldAssetPackageName()) +
                TEXT(" so its name contains ") + Base + TEXT(". The game hides a sublevel whose name does not."));
    if (Options.BuildNavigation)
        BuildNavigation(World, Out.Added, Out.Problems);
    return true;
}

AActor* P4PlaceNavigationBounds(ULevel* Level, const FVector& Size)
{
    ANavMeshBoundsVolume* Bounds = IsInGameThread()
        ? Cast<ANavMeshBoundsVolume>(Place(Level, ANavMeshBoundsVolume::StaticClass(), FVector::ZeroVector, 0.f))
        : nullptr;
    if (Bounds)
        BuildBoundsBrush(Bounds, Size);
    return Bounds;
}

AActor* P4PlaceInLevel(UWorld* World, const FString& ClassPath, const FString& Part, const FVector& Location, float Yaw)
{
    if (!IsInGameThread() || !IsValid(World) || !World->PersistentLevel)
        return nullptr;
    FString Base = FPackageName::GetShortName(World->GetOutermost()->GetName());
    Base.RemoveFromEnd(TEXT("_P"));
    bool Found = false;
    ULevel* Level = LevelFor(World, Base, Utf8(Part), Found);
    AActor* Actor = Found ? Place(Level, ClassAt(ClassPath), Location, Yaw) : nullptr;
    if (Actor)
        SaveLevels({Level->GetOutermost()});
    return Actor;
}

namespace
{
// What the New level dialog calls the ID of a level of the kind.
FString IdLabel(EP4LevelKind Kind)
{
    return NL::IsArea(CoreKind(Kind)) ? TEXT("Area ID") : Kind == EP4LevelKind::Cave ? TEXT("Cave ID") : TEXT("Stage ID");
}

// Shared stock base-level picker for New level and Set up level dialogs: matching kind by default,
// with a "Show all game levels" toggle and a filter box when the list has many entries.
class SBaseLevelPicker : public SCompoundWidget
{
public:
    DECLARE_DELEGATE_OneParam(FOnBaseChanged, const FString&);

    SLATE_BEGIN_ARGS(SBaseLevelPicker) {}
    SLATE_ARGUMENT(EP4LevelKind, Kind)
    SLATE_EVENT(FOnBaseChanged, OnChanged)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args)
    {
        Kind = Args._Kind;
        OnChanged = Args._OnChanged;
        // Start with only the built-in default entry so opening the dialog does not block on retoc;
        // stock maps from the game's containers are loaded lazily when the dropdown opens.
        ResetToDefault();
        ChildSlot
        [
            SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight().Padding(0, 2)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)
                [
                    SNew(SBox).MinDesiredWidth(72)
                    [
                        SNew(STextBlock).Text(FText::FromString(TEXT("Base on")))
                    ]
                ]
                + SHorizontalBox::Slot().FillWidth(1.f)
                [
                    SAssignNew(Combo, SComboBox<TSharedPtr<FP4BaseLevelEntry>>)
                    .OptionsSource(&VisibleEntries)
                    .InitiallySelectedItem(Selected)
                    .OnComboBoxOpening_Lambda([this] { EnsureLoaded(); })
                    .ToolTipText_Lambda([this] {
                        return FText::FromString(Hint.IsEmpty()
                            ? FString(TEXT("Stock game level whose lighting, sky and theme settings to copy."))
                            : Hint);
                    })
                    .OnSelectionChanged_Lambda([this](TSharedPtr<FP4BaseLevelEntry> Item, ESelectInfo::Type) {
                        if (Item.IsValid())
                        {
                            Selected = Item;
                            OnChanged.ExecuteIfBound(Selected->Package);
                        }
                    })
                    .OnGenerateWidget_Lambda([](TSharedPtr<FP4BaseLevelEntry> Item) {
                        return SNew(STextBlock).Text(FText::FromString(Item.IsValid() ? Item->Label : FString()));
                    })
                    [
                        SNew(STextBlock).Text_Lambda([this] {
                            return FText::FromString(Selected.IsValid() ? Selected->Label : FString(TEXT("Default")));
                        })
                    ]
                ]
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(80, 2, 0, 2)
            [
                SNew(SEditableTextBox)
                .Visibility_Lambda([this] { return AllEntries.Num() > 12 ? EVisibility::Visible : EVisibility::Collapsed; })
                .HintText(FText::FromString(TEXT("Filter stock levels...")))
                .OnTextChanged_Lambda([this](const FText& Text) {
                    Filter = Text.ToString().TrimStartAndEnd();
                    ApplyFilter();
                })
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(80, 2, 0, 0)
            [
                SNew(SCheckBox)
                .IsChecked_Lambda([this] { return IncludeAll ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
                .OnCheckStateChanged_Lambda([this](ECheckBoxState State) {
                    IncludeAll = (State == ECheckBoxState::Checked);
                    Reload();
                })
                [
                    SNew(STextBlock).Text(FText::FromString(TEXT("Show all game levels")))
                ]
            ]
        ];
    }

    void SetKind(EP4LevelKind NewKind)
    {
        if (Kind == NewKind)
            return;
        Kind = NewKind;
        if (bLoaded)
            Reload();
        else
            ResetToDefault();
    }

    FString SelectedPackage() const { return Selected.IsValid() ? Selected->Package : FString(); }

private:
    void ResetToDefault()
    {
        const NL::Kind K = CoreKind(Kind);
        Selected = MakeShared<FP4BaseLevelEntry>(
            FP4BaseLevelEntry{FString(), TEXT("Default — ") + Wide(LT::DisplayLabel(LT::DefaultBasePackage(K))), true});
        AllEntries.Reset();
        VisibleEntries.Reset();
        AllEntries.Add(Selected);
        VisibleEntries.Add(Selected);
        if (Combo.IsValid())
        {
            Combo->RefreshOptions();
            Combo->SetSelectedItem(Selected);
        }
    }

    void EnsureLoaded()
    {
        if (!bLoaded)
            Reload();
    }

    void Reload()
    {
        bLoaded = true;
        const FString Previous = SelectedPackage();
        TArray<FP4BaseLevelEntry> Listed;
        Hint.Reset();
        P4ListBaseLevels(Kind, IncludeAll, Listed, Hint);
        AllEntries.Reset();
        for (const FP4BaseLevelEntry& Entry : Listed)
            AllEntries.Add(MakeShared<FP4BaseLevelEntry>(Entry));
        ApplyFilter(Previous);
    }

    void ApplyFilter(const FString& PreferPackage = FString())
    {
        const FString Wanted = PreferPackage.IsEmpty() ? SelectedPackage() : PreferPackage;
        VisibleEntries.Reset();
        for (const TSharedPtr<FP4BaseLevelEntry>& Entry : AllEntries)
            if (Filter.IsEmpty() || Entry->Package.IsEmpty() || Entry->Label.Contains(Filter) ||
                Entry->Package.Contains(Filter))
                VisibleEntries.Add(Entry);
        Selected = nullptr;
        for (const TSharedPtr<FP4BaseLevelEntry>& Entry : VisibleEntries)
            if (Entry->Package == Wanted)
            {
                Selected = Entry;
                break;
            }
        if (!Selected.IsValid() && VisibleEntries.Num())
            Selected = VisibleEntries[0];
        if (Combo.IsValid())
        {
            Combo->RefreshOptions();
            if (Selected.IsValid())
                Combo->SetSelectedItem(Selected);
        }
    }

    EP4LevelKind Kind = EP4LevelKind::Area;
    bool IncludeAll = false;
    bool bLoaded = false;
    FString Filter, Hint;
    TArray<TSharedPtr<FP4BaseLevelEntry>> AllEntries, VisibleEntries;
    TSharedPtr<FP4BaseLevelEntry> Selected;
    TSharedPtr<SComboBox<TSharedPtr<FP4BaseLevelEntry>>> Combo;
    FOnBaseChanged OnChanged;
};

// Suggests a lowercase mod ID from a human-readable mod name.
FString SuggestModId(const FString& Name)
{
    FString Out;
    bool LastDash = true;
    for (TCHAR Ch : Name)
    {
        if ((Ch >= TCHAR('a') && Ch <= TCHAR('z')) || (Ch >= TCHAR('0') && Ch <= TCHAR('9')))
        {
            Out.AppendChar(Ch);
            LastDash = false;
        }
        else if (Ch >= TCHAR('A') && Ch <= TCHAR('Z'))
        {
            Out.AppendChar(FChar::ToLower(Ch));
            LastDash = false;
        }
        else if (!LastDash && (Ch == TCHAR(' ') || Ch == TCHAR('-') || Ch == TCHAR('_') || Ch == TCHAR('.')))
        {
            Out.AppendChar(TCHAR('-'));
            LastDash = true;
        }
    }
    while (Out.EndsWith(TEXT("-")))
        Out.LeftChopInline(1, false);
    return Out;
}

// Small modal dialog to create a mod directly from New level.
bool OpenQuickNewModDialog(const TSharedPtr<SWindow>& Parent, FP4ModDescriptor& OutMod)
{
    bool Created = false;
    FString Name, Id, Version = TEXT("1.0.0"), Error;
    bool IdEditedManually = false;
    TSharedPtr<SEditableTextBox> IdInput;
    TSharedRef<SWindow> Modal = SNew(SWindow)
        .Title(FText::FromString(TEXT("New mod")))
        .SizingRule(ESizingRule::Autosized)
        .SupportsMinimize(false)
        .SupportsMaximize(false);
    const TWeakPtr<SWindow> WeakModal = Modal;
    Modal->SetContent(
        SNew(SBox).Padding(12).MinDesiredWidth(380)
        [
            SNew(SVerticalBox)
            + SVerticalBox::Slot().AutoHeight().Padding(0, 3)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)
                [
                    SNew(SBox).MinDesiredWidth(64)[SNew(STextBlock).Text(FText::FromString(TEXT("Name")))]
                ]
                + SHorizontalBox::Slot().FillWidth(1.f)
                [
                    SNew(SEditableTextBox)
                    .HintText(FText::FromString(TEXT("My Pikmin 4 Mod")))
                    .OnTextChanged_Lambda([&](const FText& Text) {
                        Name = Text.ToString().TrimStartAndEnd();
                        Error.Reset();
                        if (!IdEditedManually)
                        {
                            Id = SuggestModId(Name);
                            if (IdInput.IsValid())
                                IdInput->SetText(FText::FromString(Id));
                        }
                    })
                ]
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(0, 3)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)
                [
                    SNew(SBox).MinDesiredWidth(64)[SNew(STextBlock).Text(FText::FromString(TEXT("ID")))]
                ]
                + SHorizontalBox::Slot().FillWidth(1.f)
                [
                    SAssignNew(IdInput, SEditableTextBox)
                    .HintText(FText::FromString(TEXT("Lowercase ID, e.g. my-mod")))
                    .ToolTipText(FText::FromString(TEXT("Permanent mod ID (used for folder and pak names; cannot be changed later).")))
                    .OnTextChanged_Lambda([&](const FText& Text) {
                        const FString NewId = Text.ToString().TrimStartAndEnd();
                        if (NewId != Id)
                            IdEditedManually = !NewId.IsEmpty();
                        Id = NewId;
                        Error.Reset();
                    })
                ]
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(0, 3)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)
                [
                    SNew(SBox).MinDesiredWidth(64)[SNew(STextBlock).Text(FText::FromString(TEXT("Version")))]
                ]
                + SHorizontalBox::Slot().FillWidth(1.f)
                [
                    SNew(SEditableTextBox)
                    .Text(FText::FromString(Version))
                    .OnTextChanged_Lambda([&](const FText& Text) {
                        Version = Text.ToString().TrimStartAndEnd();
                        Error.Reset();
                    })
                ]
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(0, 4)
            [
                SNew(STextBlock)
                .AutoWrapText(true)
                .ColorAndOpacity(FSlateColor(FLinearColor(1.f, 0.35f, 0.3f)))
                .Visibility_Lambda([&] { return Error.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
                .Text_Lambda([&] { return FText::FromString(Error); })
            ]
            + SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 0).HAlign(HAlign_Right)
            [
                SNew(SHorizontalBox)
                + SHorizontalBox::Slot().AutoWidth().Padding(4, 0)
                [
                    SNew(SButton)
                    .Text(FText::FromString(TEXT("Create mod")))
                    .OnClicked_Lambda([&]() {
                        FP4ModDescriptor Draft;
                        Draft.Name = Name;
                        Draft.Id = Id;
                        Draft.Version = Version.IsEmpty() ? TEXT("1.0.0") : Version;
                        if (!P4ValidateModDescriptor(Draft, Error) ||
                            !P4WriteModDescriptor(FPaths::ProjectDir(), Draft, nullptr, Error))
                            return FReply::Handled();
                        OutMod = Draft;
                        Created = true;
                        if (const auto Open = WeakModal.Pin())
                            Open->RequestDestroyWindow();
                        return FReply::Handled();
                    })
                ]
                + SHorizontalBox::Slot().AutoWidth().Padding(4, 0)
                [
                    SNew(SButton)
                    .Text(FText::FromString(TEXT("Cancel")))
                    .OnClicked_Lambda([WeakModal]() {
                        if (const auto Open = WeakModal.Pin())
                            Open->RequestDestroyWindow();
                        return FReply::Handled();
                    })
                ]
            ]
        ]);
    FSlateApplication::Get().AddModalWindow(Modal, Parent);
    return Created;
}

enum class ENewLevelType : uint8
{
    Area,
    Cave,
    Challenge,
    Battle,
};

FString NewLevelTypeLabel(ENewLevelType Type)
{
    switch (Type)
    {
    case ENewLevelType::Area: return TEXT("Area");
    case ENewLevelType::Cave: return TEXT("Cave");
    case ENewLevelType::Challenge: return TEXT("Dandori Challenge");
    default: return TEXT("Dandori Battle");
    }
}

FString SetUpKindLabel(EP4LevelKind Kind)
{
    switch (Kind)
    {
    case EP4LevelKind::Area: return TEXT("Area");
    case EP4LevelKind::NightArea: return TEXT("Area (with Night Expedition)");
    case EP4LevelKind::Cave: return TEXT("Cave floor (with hole down)");
    case EP4LevelKind::CaveLastFloor: return TEXT("Cave last floor (with exit)");
    case EP4LevelKind::Challenge: return TEXT("Dandori Challenge");
    case EP4LevelKind::HubBattle: return TEXT("Dandori Battle (Story / Corgwin)");
    default: return TEXT("Dandori Battle (Title Screen 2P)");
    }
}

// Infers the most likely level kind from the open world's form (if declared), package name, game rule, sublevels and portals.
EP4LevelKind DetectOpenLevelKind(UWorld* World)
{
    if (!IsValid(World))
        return EP4LevelKind::Area;
    const FString Package = World->GetOutermost()->GetName();
    const FString Short = FPackageName::GetShortName(Package);
    bool HasNightSublevel = false;
    for (ULevelStreaming* Stream : World->GetStreamingLevels())
        if (Stream && FPackageName::GetShortName(Stream->GetWorldAssetPackageName()).Contains(TEXT("Night")))
            HasNightSublevel = true;
    if (UObject* Form = P4FindLevelSettingsForm(World))
    {
        if (const UP4DandoriStage* Stage = Cast<UP4DandoriStage>(Form))
        {
            if (Stage->Menu == EP4DandoriMenu::Challenge)
                return EP4LevelKind::Challenge;
            return Stage->Menu == EP4DandoriMenu::TitleBattle ? EP4LevelKind::TitleBattle : EP4LevelKind::HubBattle;
        }
        if (const UP4NewCave* Cave = Cast<UP4NewCave>(Form))
        {
            for (int32 Index = 0; Index < Cave->Floors.Num(); ++Index)
            {
                if (Cave->Floors[Index].ToSoftObjectPath().GetLongPackageName() == Package)
                    return (Index + 1 == Cave->Floors.Num()) ? EP4LevelKind::CaveLastFloor : EP4LevelKind::Cave;
            }
            return EP4LevelKind::Cave;
        }
        if (const UP4NewArea* Area = Cast<UP4NewArea>(Form))
            return HasNightSublevel ? EP4LevelKind::NightArea : EP4LevelKind::Area;
    }
    bool HasDownPortal = false;
    bool HasDungeonExit = false;
    bool IsChallengeRule = false;
    bool IsBattleRule = false;
    for (ULevel* Level : World->GetLevels())
    {
        if (!Level)
            continue;
        for (AActor* Actor : Level->Actors)
        {
            if (!IsValid(Actor))
                continue;
            const FString ClassName = Actor->GetClass()->GetName();
            if (ClassName.Contains(TEXT("GameRuleStoryCaveOtakaraCollect")) ||
                ClassName.Contains(TEXT("GameRuleDandori")))
                IsChallengeRule = true;
            else if (ClassName.Contains(TEXT("GameRuleVs")) || ClassName.Contains(TEXT("GameRuleBattle")))
                IsBattleRule = true;
            else if (ClassName.Contains(TEXT("GDownPortal")))
                HasDownPortal = true;
            else if (ClassName.Contains(TEXT("GDungeonExit")))
                HasDungeonExit = true;
        }
    }
    if (IsBattleRule || Package.Contains(TEXT("/Ddb/")) || Package.Contains(TEXT("/VS/")) ||
        Short.StartsWith(TEXT("DDB_")))
        return EP4LevelKind::HubBattle;
    if (IsChallengeRule || Package.Contains(TEXT("/Challenge/")) || Short.StartsWith(TEXT("DDC_")))
        return EP4LevelKind::Challenge;
    if (Package.Contains(TEXT("/Cave/")) || Short.Contains(TEXT("_F0")) || Short.Contains(TEXT("_F1")) ||
        HasDownPortal || HasDungeonExit)
        return (HasDungeonExit && !HasDownPortal) ? EP4LevelKind::CaveLastFloor : EP4LevelKind::Cave;
    return HasNightSublevel ? EP4LevelKind::NightArea : EP4LevelKind::Area;
}

// The unified New level dialog: 4 level types (Area, Cave, Dandori Challenge, Dandori Battle), inline New Mod,
// level ID, mode/floor options, and optional stock base level.
class SNewLevelDialog : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SNewLevelDialog) {}
    SLATE_ARGUMENT(EP4LevelKind, Kind)
    SLATE_ARGUMENT(TWeakPtr<SWindow>, Window)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args)
    {
        Window = Args._Window;
        InitFromKind(Args._Kind);
        Types = {MakeShared<ENewLevelType>(ENewLevelType::Area), MakeShared<ENewLevelType>(ENewLevelType::Cave),
            MakeShared<ENewLevelType>(ENewLevelType::Challenge), MakeShared<ENewLevelType>(ENewLevelType::Battle)};
        for (const auto& Entry : Types)
            if (*Entry == Type)
                ChosenType = Entry;
        BattleModes = {MakeShared<EP4LevelKind>(EP4LevelKind::HubBattle),
            MakeShared<EP4LevelKind>(EP4LevelKind::TitleBattle)};
        ChosenBattleMode = (BattleKind == EP4LevelKind::TitleBattle) ? BattleModes[1] : BattleModes[0];
        ReloadMods();

        ChildSlot
        [
            SNew(SBox).Padding(12).MinDesiredWidth(460)
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight().Padding(0, 4)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)
                    [
                        SNew(SBox).MinDesiredWidth(72)
                        [
                            SNew(STextBlock).Text(FText::FromString(TEXT("Type")))
                        ]
                    ]
                    + SHorizontalBox::Slot().FillWidth(1.f)
                    [
                        SNew(SComboBox<TSharedPtr<ENewLevelType>>)
                        .OptionsSource(&Types)
                        .InitiallySelectedItem(ChosenType)
                        .OnSelectionChanged_Lambda([this](TSharedPtr<ENewLevelType> Item, ESelectInfo::Type) {
                            if (Item.IsValid())
                            {
                                Type = *Item;
                                ChosenType = Item;
                                Problem.Reset();
                                SyncBasePickerKind();
                            }
                        })
                        .OnGenerateWidget_Lambda([](TSharedPtr<ENewLevelType> Item) {
                            return SNew(STextBlock).Text(FText::FromString(Item.IsValid() ? NewLevelTypeLabel(*Item) : FString()));
                        })
                        [
                            SNew(STextBlock).Text_Lambda([this] { return FText::FromString(NewLevelTypeLabel(Type)); })
                        ]
                    ]
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0, 4)
                [
                    SNew(SHorizontalBox)
                    .Visibility_Lambda([this] { return Type == ENewLevelType::Area ? EVisibility::Visible : EVisibility::Collapsed; })
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Top).Padding(0, 2, 8, 0)
                    [
                        SNew(SBox).MinDesiredWidth(72)
                        [
                            SNew(STextBlock).Text(FText::FromString(TEXT("Modes")))
                        ]
                    ]
                    + SHorizontalBox::Slot().FillWidth(1.f)
                    [
                        SNew(SVerticalBox)
                        + SVerticalBox::Slot().AutoHeight().Padding(0, 1)
                        [
                            SNew(SCheckBox)
                            .IsChecked_Lambda([this] { return bAreaExplore ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
                            .OnCheckStateChanged_Lambda([this](ECheckBoxState State) {
                                bAreaExplore = (State == ECheckBoxState::Checked);
                                Problem.Reset();
                            })
                            [
                                SNew(STextBlock).Text(FText::FromString(TEXT("Daytime Explore")))
                            ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0, 1)
                        [
                            SNew(SCheckBox)
                            .IsChecked_Lambda([this] { return bAreaNight ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
                            .OnCheckStateChanged_Lambda([this](ECheckBoxState State) {
                                bAreaNight = (State == ECheckBoxState::Checked);
                                Problem.Reset();
                                SyncBasePickerKind();
                            })
                            [
                                SNew(STextBlock).Text(FText::FromString(TEXT("Night Expedition")))
                            ]
                        ]
                        + SVerticalBox::Slot().AutoHeight().Padding(0, 1)
                        [
                            SNew(SCheckBox)
                            .IsChecked_Lambda([this] { return bAreaOlimar ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
                            .OnCheckStateChanged_Lambda([this](ECheckBoxState State) {
                                bAreaOlimar = (State == ECheckBoxState::Checked);
                                Problem.Reset();
                            })
                            [
                                SNew(STextBlock).Text(FText::FromString(TEXT("Olimar's Shipwreck Tale")))
                            ]
                        ]
                    ]
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0, 4)
                [
                    SNew(SHorizontalBox)
                    .Visibility_Lambda([this] { return Type == ENewLevelType::Battle ? EVisibility::Visible : EVisibility::Collapsed; })
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)
                    [
                        SNew(SBox).MinDesiredWidth(72)
                        [
                            SNew(STextBlock).Text(FText::FromString(TEXT("Mode")))
                        ]
                    ]
                    + SHorizontalBox::Slot().FillWidth(1.f)
                    [
                        SNew(SComboBox<TSharedPtr<EP4LevelKind>>)
                        .OptionsSource(&BattleModes)
                        .InitiallySelectedItem(ChosenBattleMode)
                        .OnSelectionChanged_Lambda([this](TSharedPtr<EP4LevelKind> Item, ESelectInfo::Type) {
                            if (Item.IsValid())
                            {
                                BattleKind = *Item;
                                ChosenBattleMode = Item;
                                Problem.Reset();
                                SyncBasePickerKind();
                            }
                        })
                        .OnGenerateWidget_Lambda([](TSharedPtr<EP4LevelKind> Item) {
                            const bool IsHub = Item.IsValid() && *Item == EP4LevelKind::HubBattle;
                            return SNew(STextBlock).Text(FText::FromString(
                                IsHub ? TEXT("Story (Area portal / Corgwin)") : TEXT("Title Screen (2P Versus)")));
                        })
                        [
                            SNew(STextBlock).Text_Lambda([this] {
                                return FText::FromString(BattleKind == EP4LevelKind::HubBattle
                                    ? TEXT("Story (Area portal / Corgwin)")
                                    : TEXT("Title Screen (2P Versus)"));
                            })
                        ]
                    ]
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0, 4)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)
                    [
                        SNew(SBox).MinDesiredWidth(72)
                        [
                            SNew(STextBlock).Text(FText::FromString(TEXT("Mod")))
                        ]
                    ]
                    + SHorizontalBox::Slot().FillWidth(1.f).Padding(0, 0, 6, 0)
                    [
                        SAssignNew(ModCombo, SComboBox<TSharedPtr<FString>>)
                        .OptionsSource(&ModIds)
                        .InitiallySelectedItem(Chosen)
                        .ToolTipText(FText::FromString(TEXT("Target mod for this level.")))
                        .OnSelectionChanged_Lambda([this](TSharedPtr<FString> Item, ESelectInfo::Type) { Chosen = Item; })
                        .OnGenerateWidget_Lambda([](TSharedPtr<FString> Item) { return SNew(STextBlock).Text(FText::FromString(*Item)); })
                        [
                            SNew(STextBlock).Text_Lambda([this] { return FText::FromString(Chosen.IsValid() ? *Chosen : FString(TEXT("No mod"))); })
                        ]
                    ]
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
                    [
                        SNew(SButton)
                        .Text(FText::FromString(TEXT("New Mod…")))
                        .ToolTipText(FText::FromString(TEXT("Create a new mod right here without leaving this dialog.")))
                        .OnClicked(this, &SNewLevelDialog::CreateModInline)
                    ]
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0, 4)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)
                    [
                        SNew(SBox).MinDesiredWidth(72)
                        [
                            SNew(STextBlock).Text_Lambda([this] { return FText::FromString(IdLabel(EffectiveKind())); })
                        ]
                    ]
                    + SHorizontalBox::Slot().FillWidth(1.f)
                    [
                        SAssignNew(IdBox, SEditableTextBox)
                        .HintText_Lambda([this] {
                            const FString Example = Type == ENewLevelType::Area ? TEXT("course")
                                : Type == ENewLevelType::Cave                   ? TEXT("grotto")
                                                                                : TEXT("riverbank");
                            return FText::FromString(TEXT("Lowercase letters and digits, e.g. ") + Example);
                        })
                        .ToolTipText(FText::FromString(TEXT("Lowercase letters and digits; used for level and form asset names.")))
                        .OnTextChanged_Lambda([this](const FText&) { Problem.Reset(); })
                        .OnTextCommitted_Lambda([this](const FText&, ETextCommit::Type How) {
                            if (How == ETextCommit::OnEnter && Chosen.IsValid())
                                Make();
                        })
                    ]
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0, 4)
                [
                    SNew(SHorizontalBox)
                    .Visibility_Lambda([this] { return Type == ENewLevelType::Cave ? EVisibility::Visible : EVisibility::Collapsed; })
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)
                    [
                        SNew(SBox).MinDesiredWidth(72)
                        [
                            SNew(STextBlock).Text(FText::FromString(TEXT("Floors")))
                        ]
                    ]
                    + SHorizontalBox::Slot().FillWidth(1.f)
                    [
                        SNew(SSpinBox<int32>).MinValue(1).MaxValue(int32(NL::kMostFloors))
                        .Value_Lambda([this] { return Floors; })
                        .OnValueChanged_Lambda([this](int32 Value) { Floors = Value; })
                    ]
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0, 4)
                [
                    SAssignNew(BasePicker, SBaseLevelPicker)
                    .Kind(EffectiveKind())
                    .OnChanged_Lambda([this](const FString&) { Problem.Reset(); })
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0, 4)
                [
                    SNew(STextBlock).AutoWrapText(true)
                    .ColorAndOpacity(FSlateColor(FLinearColor(1.f, 0.35f, 0.3f)))
                    .Visibility_Lambda([this] { return Problem.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
                    .Text_Lambda([this] { return FText::FromString(Problem); })
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 0).HAlign(HAlign_Right)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth().Padding(4, 0)
                    [
                        SNew(SButton).Text(FText::FromString(TEXT("Make level"))).IsEnabled_Lambda([this] { return Chosen.IsValid(); })
                        .OnClicked(this, &SNewLevelDialog::Make)
                    ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(4, 0)
                    [
                        SNew(SButton).Text(FText::FromString(TEXT("Cancel"))).OnClicked(this, &SNewLevelDialog::Close)
                    ]
                ]
            ]
        ];
    }

private:
    void InitFromKind(EP4LevelKind InitialKind)
    {
        switch (InitialKind)
        {
        case EP4LevelKind::NightArea:
            Type = ENewLevelType::Area;
            bAreaExplore = true;
            bAreaNight = true;
            bAreaOlimar = false;
            break;
        case EP4LevelKind::Cave:
        case EP4LevelKind::CaveLastFloor:
            Type = ENewLevelType::Cave;
            break;
        case EP4LevelKind::Challenge:
            Type = ENewLevelType::Challenge;
            break;
        case EP4LevelKind::HubBattle:
        case EP4LevelKind::TitleBattle:
            Type = ENewLevelType::Battle;
            BattleKind = InitialKind;
            break;
        default:
            Type = ENewLevelType::Area;
            bAreaExplore = true;
            bAreaNight = false;
            bAreaOlimar = false;
            break;
        }
    }

    EP4LevelKind EffectiveKind() const
    {
        switch (Type)
        {
        case ENewLevelType::Area: return bAreaNight ? EP4LevelKind::NightArea : EP4LevelKind::Area;
        case ENewLevelType::Cave: return EP4LevelKind::Cave;
        case ENewLevelType::Challenge: return EP4LevelKind::Challenge;
        default: return BattleKind;
        }
    }

    void SyncBasePickerKind()
    {
        if (BasePicker.IsValid())
            BasePicker->SetKind(EffectiveKind());
    }

    void ReloadMods(const FString& PreferId = FString())
    {
        const FString Wanted = !PreferId.IsEmpty() ? PreferId : (Chosen.IsValid() ? *Chosen : FString());
        Mods.Reset();
        ModIds.Reset();
        FString Error;
        P4ListModDescriptors(FPaths::ProjectDir(), Mods, Error);
        Chosen.Reset();
        for (const FP4ModDescriptor& Mod : Mods)
        {
            auto Entry = MakeShared<FString>(Mod.Id);
            ModIds.Add(Entry);
            if (Mod.Id == Wanted)
                Chosen = Entry;
        }
        if (!Chosen.IsValid() && ModIds.Num())
            Chosen = ModIds[0];
        if (ModCombo.IsValid())
        {
            ModCombo->RefreshOptions();
            if (Chosen.IsValid())
                ModCombo->SetSelectedItem(Chosen);
        }
    }

    FReply CreateModInline()
    {
        FP4ModDescriptor Made;
        if (OpenQuickNewModDialog(Window.Pin(), Made))
        {
            ReloadMods(Made.Id);
            Problem.Reset();
        }
        return FReply::Handled();
    }

    FReply Close()
    {
        if (const auto Shown = Window.Pin())
            Shown->RequestDestroyWindow();
        return FReply::Handled();
    }
    FReply Make()
    {
        if (Type == ENewLevelType::Area && !bAreaExplore && !bAreaNight && !bAreaOlimar)
        {
            Problem = TEXT("Select at least one mode for the area.");
            return FReply::Handled();
        }
        const FP4ModDescriptor* Mod = Mods.FindByPredicate([this](const FP4ModDescriptor& M) { return Chosen.IsValid() && M.Id == *Chosen; });
        const FString Id = IdBox.IsValid() ? IdBox->GetText().ToString().TrimStartAndEnd() : FString();
        if (!Mod)
            return FReply::Handled();
        const EP4LevelKind Kind = EffectiveKind();
        FP4NewLevelResult Result;
        FP4NewLevelOptions Options;
        Options.Floors = Floors;
        Options.bExplore = bAreaExplore;
        Options.bOlimar = bAreaOlimar;
        Options.BaseLevel = BasePicker.IsValid() ? BasePicker->SelectedPackage() : FString();
        // An ID or base level that cannot be used is told here, and the dialog stays for another.
        // Read any stock base-level template once here and pass it into MakeNewLevelWithTemplate.
        std::vector<FPlannedLevel> Checked;
        TArray<FString> CheckedWorlds;
        LT::Template LoadedTemplate;
        const bool HasBaseLevel = !Options.BaseLevel.TrimStartAndEnd().IsEmpty();
        if (!PlanLevels(Kind, *Mod, Id, Options, Checked, CheckedWorlds, Problem, nullptr,
                HasBaseLevel ? &LoadedTemplate : nullptr))
            return FReply::Handled();
        // The dialog is out of the way while the level is made, and comes back with what stopped it.
        const TSharedPtr<SWindow> Shown = Window.Pin();
        if (Shown)
            Shown->HideWindow();
        if (!MakeNewLevelWithTemplate(
                Kind, *Mod, Id, Options, HasBaseLevel ? &LoadedTemplate : nullptr, Result, Problem))
        {
            if (Shown)
                Shown->ShowWindow();
            return FReply::Handled();
        }
        Close();
        FString Text = TEXT("Created ") + FPackageName::GetShortName(Result.World) +
            (Result.Floors.Num() > 1 ? TEXT(" to ") + FPackageName::GetShortName(Result.Floors.Last()) : FString()) +
            TEXT(" in ") + FPackageName::GetLongPackagePath(Result.Form.IsEmpty() ? Result.World : Result.Form) + TEXT(".");
        if (!Result.Form.IsEmpty())
            Text += TEXT(" Edit ") + FPackageName::GetShortName(Result.Form) + TEXT(" to configure level details, and add it to the mod in Kadan Mods to export.");
        if (Result.Problems.Num())
            Text += TEXT("\n\nNotes:\n- ") + FString::Join(Result.Problems, TEXT("\n- "));
        FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Text));
        return FReply::Handled();
    }

    ENewLevelType Type = ENewLevelType::Area;
    EP4LevelKind BattleKind = EP4LevelKind::HubBattle;
    bool bAreaExplore = true, bAreaNight = false, bAreaOlimar = false;
    int32 Floors = FP4NewLevelOptions().Floors;
    TWeakPtr<SWindow> Window;
    TArray<TSharedPtr<ENewLevelType>> Types;
    TSharedPtr<ENewLevelType> ChosenType;
    TArray<TSharedPtr<EP4LevelKind>> BattleModes;
    TSharedPtr<EP4LevelKind> ChosenBattleMode;
    TArray<FP4ModDescriptor> Mods;
    TArray<TSharedPtr<FString>> ModIds;
    TSharedPtr<FString> Chosen;
    TSharedPtr<SComboBox<TSharedPtr<FString>>> ModCombo;
    TSharedPtr<SEditableTextBox> IdBox;
    TSharedPtr<SBaseLevelPicker> BasePicker;
    // What stopped the last try, shown under the ID.
    FString Problem;
};

// The Set up level dialog: auto-detected level type with override, optional stock base level,
// and whether to update existing lighting & sky.
class SSetUpLevelDialog : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SSetUpLevelDialog) {}
    SLATE_ARGUMENT(EP4LevelKind, Kind)
    SLATE_ARGUMENT(TWeakPtr<SWindow>, Window)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args)
    {
        Kind = Args._Kind;
        Window = Args._Window;
        Kinds = {MakeShared<EP4LevelKind>(EP4LevelKind::Area), MakeShared<EP4LevelKind>(EP4LevelKind::NightArea),
            MakeShared<EP4LevelKind>(EP4LevelKind::Cave), MakeShared<EP4LevelKind>(EP4LevelKind::CaveLastFloor),
            MakeShared<EP4LevelKind>(EP4LevelKind::Challenge), MakeShared<EP4LevelKind>(EP4LevelKind::HubBattle),
            MakeShared<EP4LevelKind>(EP4LevelKind::TitleBattle)};
        for (const auto& Entry : Kinds)
            if (*Entry == Kind)
                ChosenKind = Entry;
        ChildSlot
        [
            SNew(SBox).Padding(12).MinDesiredWidth(460)
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)
                [
                    SNew(STextBlock).AutoWrapText(true).Text(FText::FromString(
                        TEXT("Adds missing game actors, settings, and navigation for the open level. Optionally copy lighting, sky and Lightmass settings from a stock game level.")))
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0, 4)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)
                    [
                        SNew(SBox).MinDesiredWidth(72)
                        [
                            SNew(STextBlock).Text(FText::FromString(TEXT("Type")))
                        ]
                    ]
                    + SHorizontalBox::Slot().FillWidth(1.f)
                    [
                        SNew(SComboBox<TSharedPtr<EP4LevelKind>>)
                        .OptionsSource(&Kinds)
                        .InitiallySelectedItem(ChosenKind)
                        .OnSelectionChanged_Lambda([this](TSharedPtr<EP4LevelKind> Item, ESelectInfo::Type) {
                            if (Item.IsValid())
                            {
                                Kind = *Item;
                                ChosenKind = Item;
                                Problem.Reset();
                                if (BasePicker.IsValid())
                                    BasePicker->SetKind(Kind);
                            }
                        })
                        .OnGenerateWidget_Lambda([](TSharedPtr<EP4LevelKind> Item) {
                            return SNew(STextBlock).Text(FText::FromString(Item.IsValid() ? SetUpKindLabel(*Item) : FString()));
                        })
                        [
                            SNew(STextBlock).Text_Lambda([this] { return FText::FromString(SetUpKindLabel(Kind)); })
                        ]
                    ]
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0, 4)
                [
                    SAssignNew(BasePicker, SBaseLevelPicker)
                    .Kind(Kind)
                    .OnChanged_Lambda([this](const FString& Package) {
                        Problem.Reset();
                        if (!Package.IsEmpty())
                            UpdateExisting = true;
                    })
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(80, 6, 0, 2)
                [
                    SNew(SCheckBox)
                    .ToolTipText(FText::FromString(TEXT("Replace the open level's existing BP_EnvController, BP_CarrotSkySphere and Lightmass settings with the chosen base level's.")))
                    .IsChecked_Lambda([this] { return UpdateExisting ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
                    .OnCheckStateChanged_Lambda([this](ECheckBoxState State) {
                        UpdateExisting = (State == ECheckBoxState::Checked);
                    })
                    [
                        SNew(STextBlock).Text(FText::FromString(TEXT("Update existing lighting & sky")))
                    ]
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0, 4)
                [
                    SNew(STextBlock).AutoWrapText(true)
                    .ColorAndOpacity(FSlateColor(FLinearColor(1.f, 0.35f, 0.3f)))
                    .Visibility_Lambda([this] { return Problem.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
                    .Text_Lambda([this] { return FText::FromString(Problem); })
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 0).HAlign(HAlign_Right)
                [
                    SNew(SHorizontalBox)
                    + SHorizontalBox::Slot().AutoWidth().Padding(4, 0)
                    [
                        SNew(SButton).Text(FText::FromString(TEXT("Set up level")))
                        .OnClicked(this, &SSetUpLevelDialog::Run)
                    ]
                    + SHorizontalBox::Slot().AutoWidth().Padding(4, 0)
                    [
                        SNew(SButton).Text(FText::FromString(TEXT("Cancel"))).OnClicked(this, &SSetUpLevelDialog::Close)
                    ]
                ]
            ]
        ];
    }

private:
    FReply Close()
    {
        if (const auto Shown = Window.Pin())
            Shown->RequestDestroyWindow();
        return FReply::Handled();
    }
    FReply Run()
    {
        UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
        FP4SetUpLevelOptions Options;
        Options.BuildNavigation = true;
        Options.BaseLevel = BasePicker.IsValid() ? BasePicker->SelectedPackage() : FString();
        Options.UpdateExistingEnvironment = UpdateExisting;
        const TSharedPtr<SWindow> Shown = Window.Pin();
        if (Shown)
            Shown->HideWindow();
        FP4NewLevelResult Result;
        if (!P4SetUpLevel(World, Kind, Options, Result, Problem))
        {
            if (Shown)
                Shown->ShowWindow();
            return FReply::Handled();
        }
        Close();
        FString Text = Result.Added.Num() ? TEXT("Added / updated: ") + FString::Join(Result.Added, TEXT(", ")) + TEXT(". Save the level to keep changes.")
                                          : FString(TEXT("Level already has all required actors and settings."));
        if (Result.Problems.Num())
            Text += TEXT("\n\nNotes:\n- ") + FString::Join(Result.Problems, TEXT("\n- "));
        FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Text));
        return FReply::Handled();
    }

    EP4LevelKind Kind = EP4LevelKind::Area;
    bool UpdateExisting = false;
    TWeakPtr<SWindow> Window;
    TArray<TSharedPtr<EP4LevelKind>> Kinds;
    TSharedPtr<EP4LevelKind> ChosenKind;
    TSharedPtr<SBaseLevelPicker> BasePicker;
    FString Problem;
};

void OpenNewLevel(EP4LevelKind Kind)
{
    FSlateApplication::Get().AddModalWindow(P4NewLevelWindow(Kind), nullptr);
}

void OpenSetUpLevel(EP4LevelKind Kind)
{
    FSlateApplication::Get().AddModalWindow(P4SetUpLevelWindow(Kind), nullptr);
}
} // namespace

TSharedRef<SWindow> P4NewLevelWindow(EP4LevelKind Kind)
{
    TSharedRef<SWindow> Window = SNew(SWindow)
        .Title(FText::FromString(TEXT("New level")))
        .SizingRule(ESizingRule::Autosized)
        .SupportsMinimize(false)
        .SupportsMaximize(false);
    Window->SetContent(SNew(SNewLevelDialog).Kind(Kind).Window(Window));
    return Window;
}

TSharedRef<SWindow> P4SetUpLevelWindow(EP4LevelKind Kind)
{
    TSharedRef<SWindow> Window = SNew(SWindow)
        .Title(FText::FromString(TEXT("Set up level")))
        .SizingRule(ESizingRule::Autosized)
        .SupportsMinimize(false)
        .SupportsMaximize(false);
    Window->SetContent(SNew(SSetUpLevelDialog).Kind(Kind).Window(Window));
    return Window;
}

void P4NewLevelMenu(FMenuBuilder& Menu)
{
    Menu.AddMenuEntry(FText::FromString(TEXT("New level…")),
        FText::FromString(TEXT("Create a new playable Area, Cave, Dandori Challenge, or Dandori Battle.")),
        FSlateIcon(),
        FUIAction(FExecuteAction::CreateLambda([] { OpenNewLevel(EP4LevelKind::Area); })));
    Menu.AddMenuEntry(FText::FromString(TEXT("Set up open level…")),
        FText::FromString(TEXT("Add missing game actors, lighting, and navigation to the currently open level.")),
        FSlateIcon(),
        FUIAction(FExecuteAction::CreateLambda([] {
            UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
            OpenSetUpLevel(DetectOpenLevelKind(World));
        })));
}
