#include "P4NewArea.h"
#include "P4NewAreaAssets.h"
#include "P4DandoriStageAssets.h"
#include "P4GamePaths.h"
#include "P4KadanEditor.h"
#include "P4ModDescriptor.h"
#include "P4MapKitCore/new_area.h"
#include "AssetRegistryModule.h"
#include "AssetTypeCategories.h"
#include "Engine/DataTable.h"
#include "Engine/LevelStreaming.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

namespace
{
namespace Area = P4MapKit::NewArea;

std::string Utf8(const FString& Text)
{
    return std::string(TCHAR_TO_UTF8(*Text));
}
FString Wide(const std::string& Text)
{
    return FString(UTF8_TO_TCHAR(Text.c_str()));
}
const char* PikminId(EP4AreaPikmin Kind)
{
    switch (Kind)
    {
        case EP4AreaPikmin::Red: return "red";
        case EP4AreaPikmin::Blue: return "blue";
        case EP4AreaPikmin::Yellow: return "yellow";
        case EP4AreaPikmin::Rock: return "rock";
        case EP4AreaPikmin::Winged: return "wing";
        case EP4AreaPikmin::Purple: return "purple";
        case EP4AreaPikmin::White: return "white";
        case EP4AreaPikmin::Ice: return "ice";
    }
    return "red";
}
bool Fail(FString& Error, const FString& Why)
{
    Error = Why;
    return false;
}
// A texture's object path for the manifest, or empty with Error when it is no texture of the mod's own.
bool Texture(const TSoftObjectPtr<UTexture2D>& Picture, const FString& Root, std::string& Out, const TCHAR* What,
    FString& Error)
{
    Out.clear();
    const FSoftObjectPath Path = Picture.ToSoftObjectPath();
    if (Path.IsNull())
        return true;
    if (!Path.GetSubPathString().IsEmpty() || !P4IsModContentPath(Root, Path.GetLongPackageName()))
        return Fail(Error, FString::Printf(TEXT("Choose a texture of this mod's own for the area's %s."), What));
    Out = Utf8(Path.ToString());
    return true;
}
} // namespace

FString P4NewAreaStockParentPath()
{
    return TEXT("/Game/Carrot4/GameScene/Game/SD_Area.SD_Area");
}

UP4NewAreaFactory::UP4NewAreaFactory()
{
    SupportedClass = UP4NewArea::StaticClass();
    bCreateNew = true;
    bEditAfterNew = true;
}
FText UP4NewAreaFactory::GetDisplayName() const
{
    return FText::FromString(TEXT("New area"));
}
uint32 UP4NewAreaFactory::GetMenuCategories() const
{
    return EAssetTypeCategories::Misc;
}
UObject* UP4NewAreaFactory::FactoryCreateNew(
    UClass* Class, UObject* Parent, FName Name, EObjectFlags Flags, UObject*, FFeedbackContext*)
{
    FString Root, Error;
    if (!IsInGameThread() || Class != SupportedClass || !Parent || !P4KadanActiveCreatorRoot(Root, Error) ||
        !P4IsModContentPath(Root, Parent->GetName()) || FindObjectFast<UObject>(Parent, Name) ||
        FPackageName::DoesPackageExist(Parent->GetName()))
        return nullptr;
    return NewObject<UP4NewArea>(Parent, Class, Name, Flags);
}

bool P4PlanNewArea(const UP4NewArea* Form, const FP4ModDescriptor& Mod, FP4NewAreaPlan& Out, FString& Error)
{
    Error.Reset();
    FP4ModNames Names;
    if (!IsInGameThread() || !IsValid(Form) || !P4ModDerivedNames(Mod, Names, Error))
        return Fail(Error, Error.IsEmpty() ? TEXT("A new area needs the editor and a saved mod.") : Error);
    if (!P4IsModContentPath(Names.PackageRoot, Form->GetOutermost()->GetName()))
        return Fail(Error, TEXT("The area is in another mod's folder. Give this mod its own outside that folder."));
    if (Form->OpensAfter.IsNone())
        return Fail(Error, TEXT("Name the game's quest that opens the area when it ends, such as Main_02_Kira_Child_01."));

    Area::Input In;
    In.ModId = Utf8(Mod.Id);
    In.Id = Utf8(Form->ShortName);
    In.Name = Utf8(Form->DisplayName);
    In.PackageRoot = Utf8(Names.PackageRoot);
    TArray<TArray<FString>> Streamed;
    {
        const TSoftObjectPtr<UWorld>& Level = Form->Level;
        const FSoftObjectPath Path = Level.ToSoftObjectPath();
        if (Path.IsNull() || !Path.GetSubPathString().IsEmpty())
            return Fail(Error, TEXT("Assign a level."));
        UWorld* World = Level.LoadSynchronous();
        if (!World || !World->PersistentLevel)
            return Fail(Error, TEXT("Save the area level ") + FPackageName::GetShortName(Path.GetLongPackageName()) +
                    TEXT(" before exporting."));
        Area::Level Build;
        Build.World = Utf8(Path.GetLongPackageName());
        TArray<FString> Sublevels;
        for (const ULevelStreaming* Streaming : World->GetStreamingLevels())
            if (Streaming)
            {
                Sublevels.Add(Streaming->GetWorldAssetPackageName());
                Build.Sublevels.push_back(Utf8(Sublevels.Last()));
            }
        Streamed.Add(MoveTemp(Sublevels));
        In.Builds.push_back(std::move(Build));
    }
    if (!Texture(Form->Preview, Names.PackageRoot, In.Preview, TEXT("preview"), Error) ||
        !Texture(Form->Radar, Names.PackageRoot, In.Map.Texture, TEXT("radar"), Error))
        return false;
    if (!In.Map.Texture.empty())
    {
        if (Form->RadarSize > 0.f)
            In.Map.Size = {true, double(Form->RadarSize)};
        if (Form->bPlaceRadar)
        {
            In.Map.Offset = {true, {{double(Form->RadarOffset.X), double(Form->RadarOffset.Y)}}};
            In.Map.Angle = {true, double(Form->RadarAngle)};
            In.Map.Scale = {true, double(Form->RadarScale)};
        }
    }
    for (EP4AreaPikmin Kind : Form->Pikmin)
        In.Pikmin.push_back(PikminId(Kind));
    const int32 Totals[] = {Form->Treasures, Form->Castaways, Form->Flarlic};
    Area::Maybe<long>* Into[] = {&In.Treasures, &In.Castaways, &In.Flarlic};
    for (int32 Index = 0; Index < 3; ++Index)
        if (Totals[Index] >= 0)
            *Into[Index] = {true, long(Totals[Index])};
    In.Explore = Form->bExplore;
    In.Olimar = Form->bOlimar;
    In.Unlocked = Form->bUnlocked;
    In.Message = Utf8(Form->Message.Replace(TEXT("\r"), TEXT("")));
    In.OpensAfter = Utf8(Form->OpensAfter.ToString());
    for (const FP4AreaNight& Night : Form->Nights)
    {
        if (!Night.StartingPikmin.Allowed() || !Night.StartingPikmin.Total())
            return Fail(Error, TEXT("Give each Night Expedition from 1 to 100 starting Pikmin."));
        Area::Night One;
        One.Difficulty = Night.Difficulty;
        One.Points = Night.MaxPoints;
        In.Nights.push_back(One);
    }
    In.CampName = Utf8(Form->CampName);
    In.NightMessage = Utf8(Form->NightMessage.Replace(TEXT("\r"), TEXT("")));

    std::vector<Area::Build> Builds;
    Area::Refusal Why;
    if (!Area::Plan(In, Builds, Why))
        return Fail(Error, Wide(Why.Message));
    std::vector<Area::Quest> Quests;
    if (!Area::Quests(In, Quests, Why))
        return Fail(Error, Wide(Why.Message));
    FP4NewAreaPlan Plan;
    Plan.Id = Form->ShortName;
    Plan.Entry = Wide(Area::Entry(In, Builds));
    Plan.Nights = Form->Nights;
    Plan.bOlimar = Form->bOlimar;
    for (const Area::Quest& Quest : Quests)
        Plan.Quests.Add({Wide(Quest.Row), Wide(Quest.Json)});
    for (const Area::Build& B : Builds)
    {
        FP4NewAreaBuild Build;
        Build.Area = int32(B.Area);
        Build.Token = Wide(B.Token);
        Build.World = Wide(B.WorldPackage);
        for (int32 Index = 0; Index < int32(In.Builds.size()); ++Index)
            if (In.Builds[Index].World == B.WorldPackage)
                Build.Sublevels = Streamed[Index];
        Build.ScenePackage = Wide(B.ScenePackage);
        Build.Scene = Wide(B.Scene);
        Build.CountsPackage = Wide(B.CountsPackage);
        Build.Counts = Wide(B.Counts);
        Build.ListsPackage = Wide(B.ListsPackage);
        Build.NightsPackage = Wide(B.NightsPackage);
        for (const FString& Package : {Build.ScenePackage, Build.CountsPackage, Build.ListsPackage, Build.NightsPackage})
            if (!Package.IsEmpty() && FPackageName::DoesPackageExist(Package))
                return Fail(Error, Package + TEXT(" is where export puts the area's generated assets. Move that asset elsewhere."));
        Plan.Builds.Add(MoveTemp(Build));
    }
    Out = MoveTemp(Plan);
    return true;
}

FString P4NewAreaQuestTablePath()
{
    return Wide(Area::kQuestTable);
}

bool P4NewAreaSection(const TArray<const UP4NewArea*>& Areas, const FP4ModDescriptor& Mod, FString& Json,
    TArray<FP4NewAreaPlan>& Plans, FString& Error)
{
    TArray<FP4NewAreaPlan> All;
    TSet<FString> Ids, Worlds;
    FString Section = TEXT("{");
    for (const UP4NewArea* Form : Areas)
    {
        FP4NewAreaPlan Plan;
        if (!P4PlanNewArea(Form, Mod, Plan, Error))
            return false;
        if (Ids.Contains(Plan.Id))
            return Fail(Error, TEXT("Duplicate area ID: ") + Plan.Id + TEXT("."));
        Ids.Add(Plan.Id);
        for (const FP4NewAreaBuild& Build : Plan.Builds)
        {
            if (Worlds.Contains(Build.World.ToLower()))
                return Fail(Error, TEXT("Multiple areas use the same level: ") + Build.World + TEXT("."));
            Worlds.Add(Build.World.ToLower());
        }
        if (All.Num())
            Section += TEXT(",");
        Section += TEXT("\"") + Plan.Id + TEXT("\":") + Plan.Entry;
        All.Add(MoveTemp(Plan));
    }
    if (!All.Num())
        return Fail(Error, TEXT("There is no area to declare."));
    Json = Section + TEXT("}");
    Plans = MoveTemp(All);
    Error.Reset();
    return true;
}

bool P4IsNewAreaLevel(const UWorld* World, const FString& PackageRoot)
{
    if (!IsInGameThread() || !World || PackageRoot.IsEmpty())
        return false;
    const FString Package = World->GetOutermost()->GetName();
    auto Holds = [&](const UP4NewArea* Form)
    {
        if (!IsValid(Form) || !Form->GetOutermost()->GetName().StartsWith(PackageRoot + TEXT("/")))
            return false;
        {
            const TSoftObjectPtr<UWorld>& Level = Form->Level;
            const FSoftObjectPath Path = Level.ToSoftObjectPath();
            if (Path.IsNull())
                return false;
            if (Path.GetLongPackageName() == Package)
                return true;
            const UWorld* Build = Level.Get() ? Level.Get() : Level.LoadSynchronous();
            if (Build)
                for (const ULevelStreaming* Streaming : Build->GetStreamingLevels())
                    if (Streaming && Streaming->GetWorldAssetPackageName() == Package)
                        return true;
        }
        return false;
    };
    for (TObjectIterator<UP4NewArea> It; It; ++It)
        if (Holds(*It))
            return true;
    IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    TArray<FAssetData> Assets;
    Registry.GetAssetsByPath(FName(*PackageRoot), Assets, true);
    for (const FAssetData& Data : Assets)
        if (Data.AssetClass == UP4NewArea::StaticClass()->GetFName())
            if (Holds(Cast<UP4NewArea>(Data.GetAsset())))
                return true;
    return false;
}

bool FP4NewAreaAssets::Create(const FP4NewAreaPlan& Plan, uint64 CountsVersion, FString& Error)
{
    Error.Reset();
    if (!IsInGameThread() || !Generated.IsEmpty())
    {
        Error = TEXT("The area's assets are made once, on the editor thread.");
        return false;
    }
    UClass* SceneClass = P4GameClassNamed(TEXT("GameSceneData"));
    UClass* CountsClass = P4GameClassNamed(TEXT("ActorPlacedNumAsset"));
    UClass* ListsClass = P4GameClassNamed(TEXT("ActorPlacementInfoListAsset"));
    if (!SceneClass || !CountsClass || !ListsClass)
    {
        Error = TEXT("This project lacks the game's scene, counts and placement list types. Import a map first.");
        return false;
    }
    UObject* Stock = Generated.Game(P4NewAreaStockParentPath(), SceneClass, Error);
    for (const FP4NewAreaBuild& Build : Plan.Builds)
    {
        UObject* Scene = Stock ? Generated.Make(Build.ScenePackage, SceneClass, Error) : nullptr;
        UObject* Counts = Scene ? Generated.Make(Build.CountsPackage, CountsClass, Error) : nullptr;
        // The level's own list of placement lists, as made: it holds none.
        UObject* Lists = Counts ? Generated.Make(Build.ListsPackage, ListsClass, Error) : nullptr;
        if (!Lists || !P4WriteEmptyCounts(Counts, CountsVersion, Error) ||
            !P4WriteGameScene(Scene, Stock, Build.World, Counts, Error))
        {
            Release();
            return false;
        }
        if (Build.NightsPackage.IsEmpty())
            continue;
        // The nights' starting Pikmin and points, a row each, with the base they start at (core/new_area.h). The second
        // player starts with none, as in each of the game's nights.
        FP4StagePikmin None;
        None.Red = 0;
        TArray<FP4StartingPikminRow> Rows;
        for (int32 Index = 0; Index < Plan.Nights.Num(); ++Index)
        {
            const FP4AreaNight& Night = Plan.Nights[Index];
            Rows.Add({Wide(Area::NightRow(Index)), Night.StartingPikmin, None, Area::kNightCamp, Night.MaxPoints});
        }
        UDataTable* Nights =
            Generated.MakeTable(Build.NightsPackage, P4GameStructNamed(TEXT("PresetPikminDataTable")), Error);
        if (!Nights || !P4WriteStartingPikminRows(Nights, Rows, Error))
        {
            Release();
            return false;
        }
    }
    return true;
}
