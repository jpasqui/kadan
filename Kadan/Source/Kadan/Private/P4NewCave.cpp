#include "P4NewCave.h"
#include "P4NewCaveAssets.h"
#include "P4AuthoringRows.h"
#include "P4DandoriStageAssets.h"
#include "P4GamePaths.h"
#include "P4KadanEditor.h"
#include "P4ModDescriptor.h"
#include "P4NewArea.h"
#include "P4MapKitCore/new_cave.h"
#include "P4MapKitCore/cave_info.h"
#include "AssetRegistryModule.h"
#include "AssetTypeCategories.h"
#include "Components/ActorComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/DataTable.h"
#include "Engine/LevelStreaming.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Misc/PackageName.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/EnumProperty.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

namespace
{
namespace Cave = P4MapKit::NewCave;

std::string Utf8(const FString& Text)
{
    return std::string(TCHAR_TO_UTF8(*Text));
}
FString Wide(const std::string& Text)
{
    return FString(UTF8_TO_TCHAR(Text.c_str()));
}
bool Fail(FString& Error, const FString& Why)
{
    Error = Why;
    return false;
}
} // namespace

FString P4NewCaveStockParentPath()
{
    return Wide(Cave::kStockParent);
}

UP4NewCaveFactory::UP4NewCaveFactory()
{
    SupportedClass = UP4NewCave::StaticClass();
    bCreateNew = true;
    bEditAfterNew = true;
}
FText UP4NewCaveFactory::GetDisplayName() const
{
    return FText::FromString(TEXT("New cave"));
}
uint32 UP4NewCaveFactory::GetMenuCategories() const
{
    return EAssetTypeCategories::Misc;
}
UObject* UP4NewCaveFactory::FactoryCreateNew(
    UClass* Class, UObject* Parent, FName Name, EObjectFlags Flags, UObject*, FFeedbackContext*)
{
    FString Root, Error;
    if (!IsInGameThread() || Class != SupportedClass || !Parent || !P4KadanActiveCreatorRoot(Root, Error) ||
        !P4IsModContentPath(Root, Parent->GetName()) || FindObjectFast<UObject>(Parent, Name) ||
        FPackageName::DoesPackageExist(Parent->GetName()))
        return nullptr;
    return NewObject<UP4NewCave>(Parent, Class, Name, Flags);
}

bool P4PlanNewCave(const UP4NewCave* Form, const FP4ModDescriptor& Mod, FP4NewCavePlan& Out, FString& Error)
{
    Error.Reset();
    FP4ModNames Names;
    if (!IsInGameThread() || !IsValid(Form) || !P4ModDerivedNames(Mod, Names, Error))
        return Fail(Error, Error.IsEmpty() ? TEXT("A new cave needs the editor and a saved mod.") : Error);
    if (!P4IsModContentPath(Names.PackageRoot, Form->GetOutermost()->GetName()))
        return Fail(Error, TEXT("The cave is in another mod's folder. Give this mod its own outside that folder."));

    Cave::Input In;
    In.ModId = Utf8(Mod.Id);
    In.Id = Utf8(Form->ShortName);
    In.Name = Utf8(Form->DisplayName);
    In.PackageRoot = Utf8(Names.PackageRoot);
    TArray<TArray<FString>> Streamed;
    for (const TSoftObjectPtr<UWorld>& Level : Form->Floors)
    {
        const FSoftObjectPath Path = Level.ToSoftObjectPath();
        if (Path.IsNull() || !Path.GetSubPathString().IsEmpty())
            return Fail(Error, TEXT("Assign a level for each cave floor."));
        if (!P4IsModContentPath(Names.PackageRoot, Path.GetLongPackageName()))
            return Fail(Error, TEXT("Cave floors must be custom levels."));
        UWorld* World = Level.LoadSynchronous();
        if (!World || !World->PersistentLevel)
            return Fail(Error, TEXT("Save the floor level ") + FPackageName::GetShortName(Path.GetLongPackageName()) +
                    TEXT(" before exporting."));
        TArray<FString> Sublevels;
        for (const ULevelStreaming* Streaming : World->GetStreamingLevels())
            if (Streaming)
                Sublevels.Add(Streaming->GetWorldAssetPackageName());
        Streamed.Add(MoveTemp(Sublevels));
        In.Floors.push_back(Utf8(Path.GetLongPackageName()));
    }
    if (!Form->Area.ToSoftObjectPath().IsNull())
    {
        const UP4NewArea* Area = Form->Area.LoadSynchronous();
        if (!Area || !P4IsModContentPath(Names.PackageRoot, Area->GetOutermost()->GetName()))
            return Fail(Error, TEXT("Choose a New area of this mod's own to hold the cave, or leave Area empty."));
        In.Area = Utf8(Mod.Id + TEXT(":") + Area->ShortName);
    }
    for (const TSoftObjectPtr<UTexture2D>& Picture : Form->Pictures)
    {
        const FSoftObjectPath Path = Picture.ToSoftObjectPath();
        if (Path.IsNull())
            continue;
        if (!Path.GetSubPathString().IsEmpty() || !P4IsModContentPath(Names.PackageRoot, Path.GetLongPackageName()))
            return Fail(Error, TEXT("Choose textures of this mod's own for the cave's pictures."));
        In.Pictures.push_back(Utf8(Path.ToString()));
    }

    Cave::Names N;
    Cave::Refusal Why;
    if (!Cave::Plan(In, N, Why))
        return Fail(Error, Wide(Why.Message));
    FP4NewCavePlan Plan;
    Plan.Id = Form->ShortName;
    Plan.Key = Wide(N.Key);
    Plan.ScenePackage = Wide(N.ScenePackage);
    Plan.MenuPackage = Wide(N.MenuPackage);
    Plan.MenuRow = Wide(N.MenuRow);
    Plan.Shown = P4AreaPikminMask(Form->PikminShown);
    Plan.Found = P4AreaPikminMask(Form->PikminFound);
    Plan.bDark = Form->bDark;
    Plan.Entry = Wide(Cave::Entry(In, N));
    for (int32 Index = 0; Index < int32(N.Floors.size()); ++Index)
    {
        const Cave::Floor& F = N.Floors[Index];
        FP4NewCaveFloor Floor;
        Floor.World = Wide(F.World);
        Floor.Sublevels = Streamed[Index];
        Floor.Key = Wide(F.Key);
        Floor.ScenePackage = Wide(F.ScenePackage);
        Floor.CountsPackage = Wide(F.CountsPackage);
        Floor.ListsPackage = Wide(F.ListsPackage);
        Floor.ListFolder = Wide(F.ListFolder);
        Plan.Floors.Add(MoveTemp(Floor));
    }
    for (const FString& Package : {Plan.ScenePackage, Plan.MenuPackage})
        if (FPackageName::DoesPackageExist(Package))
            return Fail(Error, Package + TEXT(" is where export puts the cave's generated assets. Move that asset elsewhere."));
    for (const FP4NewCaveFloor& Floor : Plan.Floors)
        for (const FString& Package : {Floor.ScenePackage, Floor.CountsPackage, Floor.ListsPackage})
            if (FPackageName::DoesPackageExist(Package))
                return Fail(Error, Package + TEXT(" is where export puts the cave's generated assets. Move that asset elsewhere."));
    Out = MoveTemp(Plan);
    return true;
}

bool P4NewCaveSection(const TArray<const UP4NewCave*>& Caves, const FP4ModDescriptor& Mod, FString& Json,
    TArray<FP4NewCavePlan>& Plans, FString& Error)
{
    // Each form is checked on its own first, for the reasons that name its fields; the section's rules (an ID each,
    // a level for each floor, seven caves to an area) are core/new_cave.h's.
    TArray<FP4NewCavePlan> All;
    for (const UP4NewCave* Form : Caves)
    {
        FP4NewCavePlan Plan;
        if (!P4PlanNewCave(Form, Mod, Plan, Error))
            return false;
        All.Add(MoveTemp(Plan));
    }
    TSet<FString> Ids, Worlds;
    TMap<FString, int32> InArea;
    FString Section = TEXT("{");
    for (int32 Index = 0; Index < All.Num(); ++Index)
    {
        const FP4NewCavePlan& Plan = All[Index];
        if (Ids.Contains(Plan.Id))
            return Fail(Error, TEXT("Duplicate cave ID: ") + Plan.Id + TEXT("."));
        Ids.Add(Plan.Id);
        for (const FP4NewCaveFloor& Floor : Plan.Floors)
        {
            if (Worlds.Contains(Floor.World.ToLower()))
                return Fail(Error, TEXT("Multiple caves use the same level: ") + Floor.World + TEXT("."));
            Worlds.Add(Floor.World.ToLower());
        }
        const TSoftObjectPtr<UP4NewArea>& Area = Caves[Index]->Area;
        if (!Area.ToSoftObjectPath().IsNull() && ++InArea.FindOrAdd(Area.ToSoftObjectPath().ToString()) > int32(Cave::kCavesPerArea))
            return Fail(Error, TEXT("Area has more than 7 caves (Pikmin 4 displays at most 7 per area)."));
        Section += (Index ? TEXT(",\"") : TEXT("\"")) + Plan.Id + TEXT("\":") + Plan.Entry;
    }
    if (!All.Num())
        return Fail(Error, TEXT("There is no cave to declare."));
    Json = Section + TEXT("}");
    Plans = MoveTemp(All);
    Error.Reset();
    return true;
}

bool P4IsNewCaveLevel(const UWorld* World, const FString& PackageRoot)
{
    if (!IsInGameThread() || !World || PackageRoot.IsEmpty())
        return false;
    const FString Package = World->GetOutermost()->GetName();
    auto Holds = [&](const UP4NewCave* Form)
    {
        if (!IsValid(Form) || !Form->GetOutermost()->GetName().StartsWith(PackageRoot + TEXT("/")))
            return false;
        for (const TSoftObjectPtr<UWorld>& Level : Form->Floors)
        {
            const FSoftObjectPath Path = Level.ToSoftObjectPath();
            if (Path.IsNull())
                continue;
            if (Path.GetLongPackageName() == Package)
                return true;
            const UWorld* Floor = Level.Get() ? Level.Get() : Level.LoadSynchronous();
            if (Floor)
                for (const ULevelStreaming* Streaming : Floor->GetStreamingLevels())
                    if (Streaming && Streaming->GetWorldAssetPackageName() == Package)
                        return true;
        }
        return false;
    };
    for (TObjectIterator<UP4NewCave> It; It; ++It)
        if (Holds(*It))
            return true;
    IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    TArray<FAssetData> Assets;
    Registry.GetAssetsByPath(FName(*PackageRoot), Assets, true);
    for (const FAssetData& Data : Assets)
        if (Data.AssetClass == UP4NewCave::StaticClass()->GetFName())
            if (Holds(Cast<UP4NewCave>(Data.GetAsset())))
                return true;
    return false;
}

bool FP4NewCaveAssets::Create(const FP4NewCavePlan& Plan, uint64 CountsVersion, FString& Error)
{
    Error.Reset();
    if (!IsInGameThread() || !Generated.IsEmpty())
    {
        Error = TEXT("The cave's assets are made once, on the editor thread.");
        return false;
    }
    UClass* SceneClass = P4GameClassNamed(TEXT("GameSceneData"));
    UClass* CountsClass = P4GameClassNamed(TEXT("ActorPlacedNumAsset"));
    UClass* ListsClass = P4GameClassNamed(TEXT("ActorPlacementInfoListAsset"));
    UScriptStruct* MenuRow = P4GameStructNamed(TEXT("UICaveInfoTable"));
    if (!SceneClass || !CountsClass || !ListsClass || !MenuRow)
    {
        Error = TEXT("This project lacks the game's scene, counts, placement list or table types. Import a map first.");
        return false;
    }
    auto Fail = [&](const FString& Why)
    {
        if (!Why.IsEmpty())
            Error = Why;
        Release();
        return false;
    };
    // The parent inherits from the game's SD_Cave. Each floor names the parent, opens its level by a fixed selection
    // and names its counts, which export fills from the floor's placement list.
    UObject* Stock = Generated.Game(P4NewCaveStockParentPath(), SceneClass, Error);
    UObject* Scene = Stock ? Generated.Make(Plan.ScenePackage, SceneClass, Error) : nullptr;
    if (!Scene || !P4WriteGameScene(Scene, Stock, FString(), nullptr, Error))
        return Fail(FString());
    for (const FP4NewCaveFloor& Floor : Plan.Floors)
    {
        UObject* FloorScene = Generated.Make(Floor.ScenePackage, SceneClass, Error);
        UObject* Counts = FloorScene ? Generated.Make(Floor.CountsPackage, CountsClass, Error) : nullptr;
        // The floor's own list of placement lists, as made: it holds none.
        UObject* Lists = Counts ? Generated.Make(Floor.ListsPackage, ListsClass, Error) : nullptr;
        if (!Lists || !P4WriteEmptyCounts(Counts, CountsVersion, Error) ||
            !P4WriteGameScene(FloorScene, Scene, Floor.World, Counts, Error))
            return Fail(FString());
        FloorCounts.Add(Counts);
    }

    // The cave's screen entry, which WriteScreenEntry fills once the floors' placement lists are counted.
    Menu = Generated.MakeTable(Plan.MenuPackage, MenuRow, Error);
    if (!Menu)
        return Fail(FString());
    return true;
}

bool FP4NewCaveAssets::WriteScreenEntry(
    const FP4NewCavePlan& Plan, const TArray<int32>& Treasures, const TArray<int32>& Castaways, FString& Error)
{
    // The row is the cave's own, written whole (core/cave_info.h): the screen looks it up by the cave's key through
    // the floor scene's parent (Tsuchi's DESIGN.md, "Added caves").
    P4MapKit::CaveInfo::Input Row;
    Row.Row = TCHAR_TO_UTF8(*Plan.MenuRow);
    Row.Shown = Plan.Shown;
    Row.Found = Plan.Found;
    Row.Dark = Plan.bDark;
    Row.Treasures.assign(Treasures.GetData(), Treasures.GetData() + Treasures.Num());
    Row.Castaways.assign(Castaways.GetData(), Castaways.GetData() + Castaways.Num());
    return P4WriteCaveInfoRow(Menu, UTF8_TO_TCHAR(P4MapKit::CaveInfo::Row(Row).c_str()), Error);
}

UActorComponent* P4PortalTrigger(AActor* Actor)
{
    if (!IsValid(Actor))
        return nullptr;
    for (UActorComponent* Component : Actor->GetComponents())
        if (Component && FindFProperty<FNameProperty>(Component->GetClass(), TEXT("ToLevelName")))
            return Component;
    return nullptr;
}

bool P4IsDownPortal(AActor* Actor)
{
    UActorComponent* Trigger = P4PortalTrigger(Actor);
    FProperty* Type = Trigger ? Trigger->GetClass()->FindPropertyByName(TEXT("PortalType")) : nullptr;
    const void* Value = Type ? Type->ContainerPtrToValuePtr<void>(Trigger) : nullptr;
    // The game's EPortalType: DownPortal is 4 (docs/internals/game-levels.md, Caves).
    if (const FEnumProperty* Enum = CastField<FEnumProperty>(Type))
        return Enum->GetUnderlyingProperty()->GetSignedIntPropertyValue(Value) == 4;
    if (const FNumericProperty* Number = CastField<FNumericProperty>(Type))
        return Number->GetSignedIntPropertyValue(Value) == 4;
    return false;
}

bool FP4PointPortals::Point(AActor* Actor, FName To)
{
    UActorComponent* Trigger = P4PortalTrigger(Actor);
    FNameProperty* Field = Trigger ? FindFProperty<FNameProperty>(Trigger->GetClass(), TEXT("ToLevelName")) : nullptr;
    if (!Field)
        return false;
    FName* Value = Field->ContainerPtrToValuePtr<FName>(Trigger);
    Before.Add({Trigger, Field, *Value});
    *Value = To;
    return true;
}

bool FP4PointPortals::PointIfUnset(AActor* Actor, FName To)
{
    UActorComponent* Trigger = P4PortalTrigger(Actor);
    FNameProperty* Field = Trigger ? FindFProperty<FNameProperty>(Trigger->GetClass(), TEXT("ToLevelName")) : nullptr;
    if (!Field)
        return false;
    const FName Current = *Field->ContainerPtrToValuePtr<FName>(Trigger);
    if (!Current.IsNone())
        return true;
    return Point(Actor, To);
}

FP4PointPortals::~FP4PointPortals()
{
    for (int32 Index = Before.Num() - 1; Index >= 0; --Index)
        if (UObject* Component = Before[Index].Component.Get())
            *Before[Index].Field->ContainerPtrToValuePtr<FName>(Component) = Before[Index].Was;
}
