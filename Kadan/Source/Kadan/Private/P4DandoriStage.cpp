#include "P4DandoriStage.h"
#include "P4GamePaths.h"
#include "P4KadanEditor.h"
#include "P4ModDescriptor.h"
#include "P4MapKitCore/dandori_stage.h"
#include "AssetRegistryModule.h"
#include "AssetTypeCategories.h"
#include "Engine/LevelStreaming.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

namespace
{
namespace Stage = P4MapKit::DandoriStage;

std::string Utf8(const FString& Text)
{
    return std::string(TCHAR_TO_UTF8(*Text));
}
FString Wide(const std::string& Text)
{
    return FString(UTF8_TO_TCHAR(Text.c_str()));
}
Stage::Menu MenuOf(EP4DandoriMenu Menu)
{
    return Menu == EP4DandoriMenu::TitleBattle ? Stage::Menu::TitleBattle
        : Menu == EP4DandoriMenu::HubBattle    ? Stage::Menu::HubBattle
                                               : Stage::Menu::Challenge;
}
// The game's own stages are named by their menu: CaveSP for challenges, CaveVS for Corgwin's battles and CaveLVS
// for the title screen's, followed by letters and digits.
bool StockStage(EP4DandoriMenu Menu, const FString& Name)
{
    const TCHAR* Prefix = Menu == EP4DandoriMenu::TitleBattle ? TEXT("CaveLVS")
        : Menu == EP4DandoriMenu::HubBattle                   ? TEXT("CaveVS")
                                                              : TEXT("CaveSP");
    if (!Name.StartsWith(Prefix, ESearchCase::CaseSensitive) || Name.Len() == FCString::Strlen(Prefix) || Name.Len() > 63)
        return false;
    for (int32 At = FCString::Strlen(Prefix); At < Name.Len(); ++At)
        if (!FChar::IsAlnum(Name[At]))
            return false;
    return true;
}
bool Pikmin(const FP4StagePikmin& Counts)
{
    for (int32 Count : {Counts.Red, Counts.Blue, Counts.Yellow, Counts.Rock, Counts.Winged, Counts.Purple,
             Counts.White, Counts.Ice, Counts.Glow})
        if (Count < 0 || Count > 100)
            return false;
    return Counts.Total() <= 100;
}
bool Fail(FString& Error, const FString& Why)
{
    Error = Why;
    return false;
}
} // namespace

UP4DandoriStageFactory::UP4DandoriStageFactory()
{
    SupportedClass = UP4DandoriStage::StaticClass();
    bCreateNew = true;
    bEditAfterNew = true;
}
FText UP4DandoriStageFactory::GetDisplayName() const
{
    return FText::FromString(TEXT("Dandori stage"));
}
uint32 UP4DandoriStageFactory::GetMenuCategories() const
{
    return EAssetTypeCategories::Misc;
}
UObject* UP4DandoriStageFactory::FactoryCreateNew(
    UClass* Class, UObject* Parent, FName Name, EObjectFlags Flags, UObject*, FFeedbackContext*)
{
    FString Root, Error;
    if (!IsInGameThread() || Class != SupportedClass || !Parent || !P4KadanActiveCreatorRoot(Root, Error) ||
        !P4IsModContentPath(Root, Parent->GetName()) || FindObjectFast<UObject>(Parent, Name) ||
        FPackageName::DoesPackageExist(Parent->GetName()))
        return nullptr;
    return NewObject<UP4DandoriStage>(Parent, Class, Name, Flags);
}

bool P4PlanDandoriStage(
    const UP4DandoriStage* Form, const FP4ModDescriptor& Mod, FP4DandoriStagePlan& Out, FString& Error)
{
    Error.Reset();
    FP4ModNames Names;
    if (!IsInGameThread() || !IsValid(Form) || !P4ModDerivedNames(Mod, Names, Error))
        return Fail(Error, Error.IsEmpty() ? TEXT("A Dandori stage needs the editor and a saved mod.") : Error);
    if (!P4IsModContentPath(Names.PackageRoot, Form->GetOutermost()->GetName()))
        return Fail(Error, TEXT("The Dandori stage is in another mod's folder. Give this mod its own outside that folder."));
    if (Form->From.IsNone() || !StockStage(Form->Menu, Form->From.ToString()))
        return Fail(Error, Form->Menu == EP4DandoriMenu::Challenge
                ? TEXT("Name the game's challenge stage this one starts from, such as CaveSP003.")
                : Form->Menu == EP4DandoriMenu::HubBattle
                ? TEXT("Name the game's Corgwin battle stage this one starts from, such as CaveVS001.")
                : TEXT("Name the game's title-screen battle stage this one starts from, such as CaveLVS000."));
    if (!Pikmin(Form->StartingPikmin) ||
        (Form->bOpponentDiffers && Form->Menu != EP4DandoriMenu::Challenge && !Pikmin(Form->OpponentStartingPikmin)))
        return Fail(Error, TEXT("A player starts with at most 100 Pikmin."));
    if (Form->RecommendedPikmin < 0 || Form->RecommendedPikmin > 100)
        return Fail(Error, TEXT("Recommend from 1 to 100 Pikmin, or 0 to keep the stage you start from."));

    Stage::Input In;
    In.Kind = MenuOf(Form->Menu);
    In.ModId = Utf8(Mod.Id);
    In.Id = Utf8(Form->ShortName);
    In.Name = Utf8(Form->DisplayName);
    In.PackageRoot = Utf8(Names.PackageRoot);
    In.Unlocked = Form->bUnlocked;
    if (Form->Menu != EP4DandoriMenu::Challenge)
        In.Description = Utf8(Form->Description.Replace(TEXT("\r"), TEXT("")));
    for (const TSoftObjectPtr<UTexture2D>& Picture : Form->Pictures)
    {
        const FSoftObjectPath Path = Picture.ToSoftObjectPath();
        if (Path.IsNull())
            continue;
        if (!Path.GetSubPathString().IsEmpty() || !P4IsModContentPath(Names.PackageRoot, Path.GetLongPackageName()))
            return Fail(Error, TEXT("Choose textures of this mod's own for the stage's pictures."));
        In.Pictures.push_back(Utf8(Path.ToString()));
    }
    if (Form->Menu != EP4DandoriMenu::TitleBattle)
        In.Difficulty = Form->Difficulty;
    if (Form->Menu == EP4DandoriMenu::Challenge)
    {
        In.Bronze = Form->BronzeScore;
        In.Silver = Form->SilverScore;
        In.Gold = Form->GoldScore;
    }
    const FSoftObjectPath LevelPath = Form->Level.ToSoftObjectPath();
    if (LevelPath.IsNull() || !LevelPath.GetSubPathString().IsEmpty())
        return Fail(Error, TEXT("Choose the stage's level."));
    const FString WorldPackage = LevelPath.GetLongPackageName();
    In.World = Utf8(WorldPackage);
    UWorld* World = Form->Level.LoadSynchronous();
    if (!World || !World->PersistentLevel)
        return Fail(Error, TEXT("Save the stage's level, then choose it again."));
    TArray<FString> Sublevels;
    for (const ULevelStreaming* Streaming : World->GetStreamingLevels())
        if (Streaming)
        {
            const FString Package = Streaming->GetWorldAssetPackageName();
            Sublevels.Add(Package);
            In.Sublevels.push_back(Utf8(Package));
        }

    Stage::Names Planned;
    Stage::Refusal Why;
    if (!Stage::Plan(In, Planned, Why))
        return Fail(Error, Wide(Why.Message));
    FP4DandoriStagePlan Plan;
    Plan.Id = Form->ShortName;
    Plan.Key = Wide(Planned.Key);
    Plan.World = WorldPackage;
    Plan.Sublevels = MoveTemp(Sublevels);
    Plan.ScenePackage = Wide(Planned.ScenePackage);
    Plan.Scene = Wide(Planned.Scene);
    Plan.FloorPackage = Wide(Planned.FloorPackage);
    Plan.Floor = Wide(Planned.Floor);
    Plan.CountsPackage = Wide(Planned.CountsPackage);
    Plan.Counts = Wide(Planned.Counts);
    Plan.PresetPackage = Wide(Planned.PresetPackage);
    Plan.Preset = Wide(Planned.Preset);
    Plan.PresetRow = Wide(Planned.PresetRow);
    Plan.MenuPackage = Wide(Planned.MenuPackage);
    Plan.MenuTable = Wide(Planned.MenuTable);
    Plan.MenuRow = Wide(Planned.MenuRow);
    Plan.MedalsPackage = Wide(Planned.MedalsPackage);
    Plan.Medals = Wide(Planned.Medals);
    Plan.MedalsRow = Wide(Planned.MedalsRow);
    Plan.StockParent = Wide(Stage::StockParent(In.Kind));
    Plan.Entry = Wide(Stage::Entry(In, Planned));
    // Every generated package is new. A creator's asset at one of these paths would be replaced in the game.
    for (const FString& Package : {Plan.ScenePackage, Plan.FloorPackage, Plan.CountsPackage, Plan.PresetPackage,
             Plan.MenuPackage, Plan.MedalsPackage})
        if (!Package.IsEmpty() && FPackageName::DoesPackageExist(Package))
            return Fail(Error, Package + TEXT(" is where export puts the stage's generated assets. Move that asset elsewhere."));
    Out = MoveTemp(Plan);
    return true;
}

bool P4DandoriStageSection(const TArray<const UP4DandoriStage*>& Stages, const FP4ModDescriptor& Mod, FString& Json,
    TArray<FP4DandoriStagePlan>& Plans, FString& Error)
{
    TArray<FP4DandoriStagePlan> All;
    TSet<FString> Ids, Worlds;
    FString Section = TEXT("{");
    for (const UP4DandoriStage* Form : Stages)
    {
        FP4DandoriStagePlan Plan;
        if (!P4PlanDandoriStage(Form, Mod, Plan, Error))
            return false;
        if (Ids.Contains(Plan.Id))
            return Fail(Error, TEXT("Two Dandori stages use the ID ") + Plan.Id + TEXT(". Give each its own."));
        if (Worlds.Contains(Plan.World.ToLower()))
            return Fail(Error, TEXT("Two Dandori stages use the level ") + FPackageName::GetShortName(Plan.World) +
                    TEXT(". Give each stage a level of its own."));
        Ids.Add(Plan.Id);
        Worlds.Add(Plan.World.ToLower());
        if (All.Num())
            Section += TEXT(",");
        Section += TEXT("\"") + Plan.Id + TEXT("\":") + Plan.Entry;
        All.Add(MoveTemp(Plan));
    }
    if (!All.Num())
        return Fail(Error, TEXT("There is no Dandori stage to declare."));
    Json = Section + TEXT("}");
    Plans = MoveTemp(All);
    Error.Reset();
    return true;
}

bool P4IsDandoriStageLevel(const UWorld* World, const FString& PackageRoot)
{
    if (!IsInGameThread() || !World || PackageRoot.IsEmpty())
        return false;
    const FString Package = World->GetOutermost()->GetName();
    auto Holds = [&](const UP4DandoriStage* Form)
    {
        if (!IsValid(Form) || !Form->GetOutermost()->GetName().StartsWith(PackageRoot + TEXT("/")))
            return false;
        const FSoftObjectPath Level = Form->Level.ToSoftObjectPath();
        if (Level.IsNull())
            return false;
        if (Level.GetLongPackageName() == Package)
            return true;
        const UWorld* Stage = Form->Level.Get();
        if (!Stage)
            Stage = Form->Level.LoadSynchronous();
        if (Stage)
            for (const ULevelStreaming* Streaming : Stage->GetStreamingLevels())
                if (Streaming && Streaming->GetWorldAssetPackageName() == Package)
                    return true;
        return false;
    };
    // The forms in memory, then the saved ones of the mod's folder.
    for (TObjectIterator<UP4DandoriStage> It; It; ++It)
        if (Holds(*It))
            return true;
    IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    TArray<FAssetData> Assets;
    Registry.GetAssetsByPath(FName(*PackageRoot), Assets, true);
    for (const FAssetData& Data : Assets)
        if (Data.AssetClass == UP4DandoriStage::StaticClass()->GetFName())
            if (Holds(Cast<UP4DandoriStage>(Data.GetAsset())))
                return true;
    return false;
}

