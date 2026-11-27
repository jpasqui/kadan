// New level and Set up level: a creator's level of a kind, with what the game's own levels of the kind hold
// (core/new_level.h).
#include "P4NewLevel.h"
#include "P4DandoriStage.h"
#include "P4ExportNavigation.h"
#include "P4KadanImport.h"
#include "P4KadanPathDefaults.h"
#include "P4KadanSettings.h"
#include "P4ModDescriptor.h"
#include "P4NewArea.h"
#include "P4MapKitCore/new_level.h"
#include "BSPOps.h"
#include "Components/BrushComponent.h"
#include "Engine/Polys.h"
#include "Model.h"
#include "AssetRegistryModule.h"
#include "Builders/CubeBuilder.h"
#include "Editor.h"
#include "EditorLevelUtils.h"
#include "Engine/Level.h"
#include "Engine/LevelStreamingAlwaysLoaded.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "GameFramework/Actor.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/PlatformMisc.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/MessageDialog.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "UObject/Package.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
namespace NL = P4MapKit::NewLevel;

std::string Utf8(const FString& Text) { return TCHAR_TO_UTF8(*Text); }
FString Wide(const std::string& Text) { return UTF8_TO_TCHAR(Text.c_str()); }

NL::Kind CoreKind(EP4LevelKind Kind)
{
    switch (Kind)
    {
    case EP4LevelKind::Area: return NL::Kind::Area;
    case EP4LevelKind::Challenge: return NL::Kind::Challenge;
    case EP4LevelKind::HubBattle: return NL::Kind::HubBattle;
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

// Every class the recipe places is in the project, imported from the game's files when Import is set. The
// classes still missing are named in Missing.
bool HaveClasses(const NL::Recipe& Recipe, bool Import, TArray<FString>& Missing, TArray<FString>* Told = nullptr)
{
    TArray<FString> Paths;
    for (const NL::Actor& Actor : Recipe.Actors)
        Paths.AddUnique(Wide(Actor.Class));
    if (!Recipe.Floor.empty())
        Paths.AddUnique(Wide(Recipe.Floor));
    TArray<FString> Absent;
    for (const FString& Path : Paths)
        if (!ClassAt(Path))
            Absent.Add(Path);
    if (Absent.Num() && Import)
    {
        const FP4KadanImportSettings Settings = SavedImportSettings();
        for (const FString& Path : Absent)
        {
            const FP4KadanImportResult Result = P4KadanImportMap(Settings, FPackageName::ObjectPathToPackageName(Path), true);
            if (Told && !ClassAt(Path))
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
        if (!ClassAt(Path))
            Missing.Add(FPackageName::ObjectPathToPackageName(Path));
    return Missing.Num() == 0;
}

// Sets a property from Unreal's property text. Why names the property when it cannot.
bool SetText(UObject* Object, const std::string& Name, const std::string& Text, FString& Why)
{
    FProperty* Property = FindFProperty<FProperty>(Object->GetClass(), *Wide(Name));
    if (!Property ||
        !Property->ImportText(*Wide(Text), Property->ContainerPtrToValuePtr<void>(Object), PPF_None, Object))
    {
        Why = FString::Printf(TEXT("%s of %s"), *Wide(Name), *Object->GetClass()->GetName());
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
    {
        UCubeBuilder* Builder = NewObject<UCubeBuilder>();
        Builder->X = Builder->Y = 4000.f;
        Builder->Z = 2000.f;
        BuildVolumeBrush(Bounds, Builder);
    }
    for (const auto& Value : Recipe.Properties)
    {
        FString Why;
        if (!SetText(Actor, Value.first, Value.second, Why))
            Problems.Add(TEXT("Kadan could not set ") + Why + TEXT("."));
    }
    Actor->PostEditChange();
    Actor->RerunConstructionScripts();
    return Actor;
}

// The starter floor: the recipe's tile repeated to cover FloorSize square, its top at height 0.
int32 PlaceFloor(ULevel* Level, const NL::Recipe& Recipe, TArray<FString>& Problems)
{
    UClass* Tile = ClassAt(Wide(Recipe.Floor));
    AActor* First = Place(Level, Tile, FVector::ZeroVector, 0.f);
    if (!First)
    {
        Problems.Add(TEXT("The starter floor could not be placed. Add your ground to the Ground sublevel."));
        return 0;
    }
    FVector Origin, Extent;
    First->GetActorBounds(false, Origin, Extent);
    const float Size = FMath::Max(Extent.X, Extent.Y) * 2.f;
    const int32 Across = Size > 10.f ? FMath::Clamp(FMath::CeilToInt(float(Recipe.FloorSize) / Size), 1, 40) : 1;
    const FVector Lift(0.f, 0.f, -(Origin.Z + Extent.Z));
    const float Start = -0.5f * (Across - 1) * Size;
    int32 Made = 0;
    for (int32 X = 0; X < Across; ++X)
        for (int32 Y = 0; Y < Across; ++Y)
        {
            const FVector At = FVector(Start + X * Size, Start + Y * Size, 0.f) - (Origin - First->GetActorLocation()) * FVector(1, 1, 0) + Lift;
            AActor* Piece = Made == 0 ? First : Place(Level, Tile, At, 0.f);
            if (Piece)
            {
                Piece->SetActorLocation(At);
                ++Made;
            }
        }
    return Made;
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

void SetWorldSettings(UWorld* World, const NL::Recipe& Recipe, bool OnlyUnset, TArray<FString>& Added, TArray<FString>& Problems)
{
    AWorldSettings* Settings = World->GetWorldSettings();
    if (!Settings || Settings->GetClass()->GetName() != TEXT("MyWorldSettings"))
    {
        Problems.Add(TEXT("The level's World Settings are not the game's. Set up the project from Kadan's Import page first."));
        return;
    }
    const UObject* Defaults = Settings->GetClass()->GetDefaultObject();
    for (const auto& Value : Recipe.WorldSettings)
    {
        FProperty* Property = FindFProperty<FProperty>(Settings->GetClass(), *Wide(Value.first));
        if (OnlyUnset && Property && !Property->Identical_InContainer(Settings, Defaults))
            continue;
        FString Why;
        if (SetText(Settings, Value.first, Value.second, Why))
            Added.Add(TEXT("World Settings: ") + Wide(Value.first));
        else
            Problems.Add(TEXT("Kadan could not set ") + Why + TEXT("."));
    }
    Settings->PostEditChange();
}

void BuildNavigation(UWorld* World, TArray<FString>& Added, TArray<FString>& Problems)
{
    std::vector<P4MapKit::NavigationExport::BakedActor> Baked;
    FString Error;
    if (P4BakeWorldNavigation(World, false, Baked, Error))
        Added.Add(TEXT("the level's navigation"));
    else
        Problems.Add(TEXT("The navigation was not built: ") + Error);
}

// The area numbers the mod's other areas are built for.
std::vector<unsigned> TakenNumbers(const FString& PackageRoot)
{
    std::vector<unsigned> Taken;
    IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    TArray<FAssetData> Assets;
    Registry.GetAssetsByPath(FName(*PackageRoot), Assets, true);
    for (const FAssetData& Data : Assets)
        if (Data.AssetClass == UP4NewArea::StaticClass()->GetFName())
            if (const UP4NewArea* Form = Cast<UP4NewArea>(Data.GetAsset()))
            {
                const FString Leaf = FPackageName::GetShortName(Form->Level.ToSoftObjectPath().GetLongPackageName());
                if (Leaf.Len() == 9 && Leaf.StartsWith(TEXT("Area")) && Leaf.EndsWith(TEXT("_P")))
                    Taken.push_back(unsigned(FCString::Atoi(*Leaf.Mid(4, 3))));
            }
    return Taken;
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

UObject* MakeForm(EP4LevelKind Kind, const FString& Package, const FString& Id, UWorld* World, FString& Error)
{
    UPackage* Made = CreatePackage(*Package);
    const FName Name(*FPackageName::GetShortName(Package));
    const FString Display = Wide(NL::Capital(Utf8(Id)));
    UObject* Form = nullptr;
    if (Kind == EP4LevelKind::Area)
    {
        UP4NewArea* Area = NewObject<UP4NewArea>(Made, Name, RF_Public | RF_Standalone | RF_Transactional);
        Area->ShortName = Id;
        Area->DisplayName = Display;
        Area->Level = World;
        Area->Pikmin = {EP4AreaPikmin::Red};
        Form = Area;
    }
    else
    {
        UP4DandoriStage* Stage = NewObject<UP4DandoriStage>(Made, Name, RF_Public | RF_Standalone | RF_Transactional);
        Stage->ShortName = Id;
        Stage->DisplayName = Display;
        Stage->Level = World;
        Stage->Menu = Kind == EP4LevelKind::Challenge ? EP4DandoriMenu::Challenge
            : Kind == EP4LevelKind::HubBattle        ? EP4DandoriMenu::HubBattle
                                                     : EP4DandoriMenu::TitleBattle;
        Stage->From = Kind == EP4LevelKind::Challenge ? TEXT("CaveSP000")
            : Kind == EP4LevelKind::HubBattle        ? TEXT("CaveVS001")
                                                     : TEXT("CaveLVS000");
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
    case EP4LevelKind::Challenge: return FText::FromString(TEXT("Jin's Dandori Challenge"));
    case EP4LevelKind::HubBattle: return FText::FromString(TEXT("Corgwin's Dandori Battle"));
    default: return FText::FromString(TEXT("Title screen Dandori Battle"));
    }
}

bool P4MakeNewLevel(EP4LevelKind Kind, const FP4ModDescriptor& Mod, const FString& Id, const FP4NewLevelOptions& Options,
    FP4NewLevelResult& Out, FString& Error)
{
    Out = FP4NewLevelResult();
    Error.Reset();
    FP4ModNames Names;
    if (!IsInGameThread() || !GEditor || !P4ModDerivedNames(Mod, Names, Error))
    {
        if (Error.IsEmpty())
            Error = TEXT("New level runs in the editor, for a saved mod.");
        return false;
    }
    const NL::Kind K = CoreKind(Kind);
    const FString Folder = Names.PackageRoot / (Kind == EP4LevelKind::Area ? TEXT("Maps") : TEXT("Stages"));
    NL::Names Planned;
    unsigned Number = 0;
    NL::Refusal Why;
    if (!NL::Plan(K, Utf8(Folder), Utf8(Id), TakenNumbers(Names.PackageRoot), Planned, Number, Why))
    {
        Error = Wide(Why.Message);
        return false;
    }
    TArray<FString> Packages{Wide(Planned.World), Wide(Planned.Form)};
    for (const std::string& Sublevel : Planned.Sublevels)
        Packages.Add(Wide(Sublevel));
    for (const FString& Package : Packages)
        if (FPackageName::DoesPackageExist(Package) || FindPackage(nullptr, *Package))
        {
            Error = Package + TEXT(" already exists. Choose another ID.");
            return false;
        }
    const NL::Recipe Recipe = NL::RecipeFor(K);
    TArray<FString> Missing, Told;
    if (!HaveClasses(Recipe, Options.ImportClasses, Missing, &Told))
    {
        Error = TEXT("The project lacks the game's ") + FString::Join(Missing, TEXT(", ")) +
            TEXT(". Import them from Kadan's Import page, then make the level again.") +
            (Told.Num() ? TEXT(" The import said: ") + FString::Join(Told, TEXT(" ")) : FString());
        return false;
    }
    // The creator's open levels are saved or kept as they choose before the new one replaces them.
    if (!FEditorFileUtils::SaveDirtyPackages(true, true, true))
    {
        Error = TEXT("New level was cancelled.");
        return false;
    }
    UWorld* World = GEditor->NewMap();
    if (!World || !FEditorFileUtils::SaveMap(World, FPackageName::LongPackageNameToFilename(Wide(Planned.World), FPackageName::GetMapPackageExtension())))
    {
        Error = TEXT("Kadan could not make the level ") + Wide(Planned.World) + TEXT(".");
        return false;
    }
    World = GEditor->GetEditorWorldContext().World();
    Out.World = Wide(Planned.World);
    for (const std::string& Sublevel : Planned.Sublevels)
    {
        const FString Package = Wide(Sublevel);
        ULevelStreaming* Streaming = UEditorLevelUtils::CreateNewStreamingLevelForWorld(*World,
            ULevelStreamingAlwaysLoaded::StaticClass(),
            FPackageName::LongPackageNameToFilename(Package, FPackageName::GetMapPackageExtension()), false, nullptr);
        if (!Streaming || !Streaming->GetLoadedLevel())
        {
            Error = TEXT("Kadan could not make the sublevel ") + Package + TEXT(".");
            return false;
        }
        Out.Sublevels.Add(Package);
    }
    World->SetCurrentLevel(World->PersistentLevel);
    const FString Base = Wide(Planned.Base);
    for (const NL::Actor& Actor : Recipe.Actors)
    {
        bool Found = false;
        if (PlaceRecipeActor(LevelFor(World, Base, Actor.Sublevel, Found), Actor, Out.Problems))
            Out.Added.Add(TEXT("the ") + Wide(Actor.Label));
    }
    bool Found = false;
    if (const int32 Tiles = PlaceFloor(LevelFor(World, Base, "Ground", Found), Recipe, Out.Problems))
        Out.Added.Add(FString::Printf(TEXT("a starter floor of %d tiles"), Tiles));
    SetWorldSettings(World, Recipe, false, Out.Added, Out.Problems);
    if (Options.Open)
        BuildNavigation(World, Out.Added, Out.Problems);
    // The new level's own packages, and nothing else the editor holds.
    TArray<UPackage*> Own{World->GetOutermost()};
    for (ULevelStreaming* Streaming : World->GetStreamingLevels())
        if (Streaming && Streaming->GetLoadedLevel())
            Own.AddUnique(Streaming->GetLoadedLevel()->GetOutermost());
    if (FEditorFileUtils::PromptForCheckoutAndSave(Own, false, false) != FEditorFileUtils::PR_Success)
        Out.Problems.Add(TEXT("Some of the new level's packages were not saved. Save them from File > Save All."));
    if (UObject* Form = MakeForm(Kind, Wide(Planned.Form), Id, World, Error))
        Out.Form = Form->GetOutermost()->GetName();
    else
        Out.Problems.Add(Error);
    Error.Reset();
    return true;
}

bool P4SetUpLevel(UWorld* World, EP4LevelKind Kind, bool BuildNav, FP4NewLevelResult& Out, FString& Error)
{
    Out = FP4NewLevelResult();
    Error.Reset();
    if (!IsInGameThread() || !IsValid(World) || !World->PersistentLevel)
    {
        Error = TEXT("Open the level to set up first.");
        return false;
    }
    const NL::Recipe Recipe = NL::RecipeFor(CoreKind(Kind));
    TArray<FString> Missing;
    if (!HaveClasses(Recipe, true, Missing))
    {
        Error = TEXT("The project lacks the game's ") + FString::Join(Missing, TEXT(", ")) +
            TEXT(". Import them from Kadan's Import page first.");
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
        int32 Count = 0;
        for (AActor* Actor : Actors)
            Count += Class && Actor->IsA(Class);
        Have.Add(Path, Count);
    }
    for (const NL::Actor& Entry : Recipe.Actors)
    {
        const FString Path = Wide(Entry.Class);
        int32& Used = Placed.FindOrAdd(Path);
        if (Used++ < Have[Path])
            continue;
        bool Found = false;
        ULevel* Level = LevelFor(World, Base, Entry.Sublevel, Found);
        if (PlaceRecipeActor(Level, Entry, Out.Problems))
            Out.Added.Add(TEXT("the ") + Wide(Entry.Label) +
                (Found ? FString() : TEXT(" (in the level itself: it has no ") + Base + TEXT("_") + Wide(Entry.Sublevel) + TEXT(" sublevel)")));
    }
    SetWorldSettings(World, Recipe, true, Out.Added, Out.Problems);
    // Sublevels the game would hide.
    for (ULevelStreaming* Streaming : World->GetStreamingLevels())
        if (Streaming && !FPackageName::GetShortName(Streaming->GetWorldAssetPackageName()).Contains(Base))
            Out.Problems.Add(TEXT("Rename the sublevel ") + FPackageName::GetShortName(Streaming->GetWorldAssetPackageName()) +
                TEXT(" so its name contains ") + Base + TEXT(". The game hides a sublevel whose name does not."));
    if (BuildNav)
        BuildNavigation(World, Out.Added, Out.Problems);
    return true;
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
        FEditorFileUtils::PromptForCheckoutAndSave({Level->GetOutermost()}, false, false);
    return Actor;
}

namespace
{
// The New level dialog: the mod and the level's ID.
class SNewLevelDialog : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SNewLevelDialog) {}
    SLATE_ARGUMENT(EP4LevelKind, Kind)
    SLATE_ARGUMENT(TWeakPtr<SWindow>, Window)
    SLATE_END_ARGS()

    void Construct(const FArguments& Args)
    {
        Kind = Args._Kind;
        Window = Args._Window;
        FString Error;
        P4ListModDescriptors(FPaths::ProjectDir(), Mods, Error);
        for (const FP4ModDescriptor& Mod : Mods)
            ModIds.Add(MakeShared<FString>(Mod.Id));
        Chosen = ModIds.Num() ? ModIds[0] : nullptr;
        const FString Hint = Kind == EP4LevelKind::Area ? TEXT("course") : TEXT("riverbank");
        ChildSlot
        [
            SNew(SBox).Padding(12).MinDesiredWidth(420)
            [
                SNew(SVerticalBox)
                + SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)
                [
                    SNew(STextBlock).AutoWrapText(true).Text(FText::FromString(
                        ModIds.Num() ? TEXT("Kadan makes the level and its sublevels in the mod's folder, with the game's rule, base, captain, lighting, a starter floor and navigation, and the form that declares it.")
                                     : TEXT("Make a mod first, from Kadan > Mods and export.")))
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0, 4)
                [
                    SNew(SComboBox<TSharedPtr<FString>>)
                    .OptionsSource(&ModIds)
                    .InitiallySelectedItem(Chosen)
                    .OnSelectionChanged_Lambda([this](TSharedPtr<FString> Item, ESelectInfo::Type) { Chosen = Item; })
                    .OnGenerateWidget_Lambda([](TSharedPtr<FString> Item) { return SNew(STextBlock).Text(FText::FromString(*Item)); })
                    [
                        SNew(STextBlock).Text_Lambda([this] { return FText::FromString(Chosen.IsValid() ? *Chosen : FString(TEXT("No mod"))); })
                    ]
                ]
                + SVerticalBox::Slot().AutoHeight().Padding(0, 4)
                [
                    SAssignNew(IdBox, SEditableTextBox).HintText(FText::FromString(TEXT("Short ID, such as ") + Hint))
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
    FReply Close()
    {
        if (const auto Shown = Window.Pin())
            Shown->RequestDestroyWindow();
        return FReply::Handled();
    }
    FReply Make()
    {
        const FP4ModDescriptor* Mod = Mods.FindByPredicate([this](const FP4ModDescriptor& M) { return Chosen.IsValid() && M.Id == *Chosen; });
        const FString Id = IdBox.IsValid() ? IdBox->GetText().ToString().TrimStartAndEnd() : FString();
        Close();
        if (!Mod)
            return FReply::Handled();
        FP4NewLevelResult Result;
        FString Error;
        if (!P4MakeNewLevel(Kind, *Mod, Id, FP4NewLevelOptions(), Result, Error))
        {
            FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Error));
            return FReply::Handled();
        }
        FString Text = TEXT("Made ") + FPackageName::GetShortName(Result.World) + TEXT(" with ") +
            FString::Join(Result.Added, TEXT(", ")) + TEXT(".");
        if (!Result.Form.IsEmpty())
            Text += TEXT("\n\nIts form is ") + FPackageName::GetShortName(Result.Form) +
                TEXT(". Add the form to the mod's selection to export the level.");
        if (Result.Problems.Num())
            Text += TEXT("\n\nTo look at:\n- ") + FString::Join(Result.Problems, TEXT("\n- "));
        FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Text));
        return FReply::Handled();
    }

    EP4LevelKind Kind = EP4LevelKind::Area;
    TWeakPtr<SWindow> Window;
    TArray<FP4ModDescriptor> Mods;
    TArray<TSharedPtr<FString>> ModIds;
    TSharedPtr<FString> Chosen;
    TSharedPtr<SEditableTextBox> IdBox;
};

void OpenNewLevel(EP4LevelKind Kind)
{
    TSharedRef<SWindow> Window = SNew(SWindow)
        .Title(FText::FromString(TEXT("New level: ") + P4LevelKindName(Kind).ToString()))
        .SizingRule(ESizingRule::Autosized)
        .SupportsMinimize(false)
        .SupportsMaximize(false);
    Window->SetContent(SNew(SNewLevelDialog).Kind(Kind).Window(Window));
    FSlateApplication::Get().AddModalWindow(Window, nullptr);
}

void SetUpCurrent(EP4LevelKind Kind)
{
    UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
    FP4NewLevelResult Result;
    FString Error;
    if (!P4SetUpLevel(World, Kind, true, Result, Error))
    {
        FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Error));
        return;
    }
    FString Text = Result.Added.Num() ? TEXT("Added ") + FString::Join(Result.Added, TEXT(", ")) + TEXT(". Save the level to keep them.")
                                      : FString(TEXT("The level already has what a level of this kind needs."));
    if (Result.Problems.Num())
        Text += TEXT("\n\nTo look at:\n- ") + FString::Join(Result.Problems, TEXT("\n- "));
    FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Text));
}
} // namespace

void P4NewLevelMenu(FMenuBuilder& Menu)
{
    const EP4LevelKind Kinds[] = {EP4LevelKind::Area, EP4LevelKind::Challenge, EP4LevelKind::HubBattle, EP4LevelKind::TitleBattle};
    Menu.AddSubMenu(FText::FromString(TEXT("New level")),
        FText::FromString(TEXT("Make a level that is ready to play: the game's rule, base, captain and lighting, a starter floor, navigation and its form.")),
        FNewMenuDelegate::CreateLambda([Kinds](FMenuBuilder& Sub) {
            for (EP4LevelKind Kind : Kinds)
                Sub.AddMenuEntry(P4LevelKindName(Kind), FText::GetEmpty(), FSlateIcon(),
                    FUIAction(FExecuteAction::CreateLambda([Kind] { OpenNewLevel(Kind); })));
        }));
    Menu.AddSubMenu(FText::FromString(TEXT("Set up level")),
        FText::FromString(TEXT("Add what the open level lacks for its kind, and build its navigation.")),
        FNewMenuDelegate::CreateLambda([Kinds](FMenuBuilder& Sub) {
            for (EP4LevelKind Kind : Kinds)
                Sub.AddMenuEntry(P4LevelKindName(Kind), FText::GetEmpty(), FSlateIcon(),
                    FUIAction(FExecuteAction::CreateLambda([Kind] { SetUpCurrent(Kind); })));
        }));
}
