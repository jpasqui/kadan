#include "P4DandoriStageAssets.h"
#include "P4AuthoringRows.h"
#include "P4GamePaths.h"
#include "P4MapKitCore/dandori_stage.h"
#include "P4MapKitCore/cave_info.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Dom/JsonObject.h"
#include "Engine/DataTable.h"
#include "Misc/Crc.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
FString Serialize(const TSharedRef<FJsonValue>& Value)
{
    FString Text;
    FJsonSerializer::Serialize(Value, FString(), TJsonWriterFactory<>::Create(&Text));
    return Text;
}
// A player's Pikmin as the game's starting Pikmin map holds them: every one of the ten colors a key, each with
// its leaf, bud and flower counts.
TArray<TSharedPtr<FJsonValue>> Colors(const FP4StagePikmin& Pikmin)
{
    const int32 Bloom = Pikmin.Bloom == EP4PikminBloom::Flower ? 2 : Pikmin.Bloom == EP4PikminBloom::Bud ? 1 : 0;
    struct FColor
    {
        const TCHAR* Name;
        int32 Count;
    };
    const FColor Keys[] = {{TEXT("Red"), Pikmin.Red}, {TEXT("Blue"), Pikmin.Blue}, {TEXT("Yellow"), Pikmin.Yellow},
        {TEXT("Rock"), Pikmin.Rock}, {TEXT("Wing"), Pikmin.Winged}, {TEXT("Purple"), Pikmin.Purple},
        {TEXT("White"), Pikmin.White}, {TEXT("Ice"), Pikmin.Ice}, {TEXT("Bean"), 0}, {TEXT("Photon"), Pikmin.Glow}};
    TArray<TSharedPtr<FJsonValue>> Out;
    for (const FColor& Key : Keys)
    {
        TArray<TSharedPtr<FJsonValue>> Num{MakeShared<FJsonValueNumber>(0), MakeShared<FJsonValueNumber>(0),
            MakeShared<FJsonValueNumber>(0)};
        Num[Bloom] = MakeShared<FJsonValueNumber>(Key.Count);
        auto Leaves = MakeShared<FJsonObject>();
        Leaves->SetArrayField(TEXT("Num"), Num);
        Out.Add(MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{
            MakeShared<FJsonValueString>(FString(TEXT("EPikminColor::")) + Key.Name), MakeShared<FJsonValueObject>(Leaves)}));
    }
    return Out;
}
} // namespace

FString P4DandoriStockParentPath(EP4DandoriMenu Menu)
{
    return Menu == EP4DandoriMenu::TitleBattle ? TEXT("/Game/Carrot4/GameScene/Game/Cave/SD_CaveLVS.SD_CaveLVS")
                                               : TEXT("/Game/Carrot4/GameScene/Game/SD_Cave.SD_Cave");
}

int32 P4DandoriStageFixedNum(const FString& Key)
{
    // From 1000000 up, past the game's cave numbers.
    return 1000000 + int32(FCrc::StrCrc32(*Key) % 1000000000u);
}

bool P4WriteStartingPikmin(UDataTable* Table, const FString& Row, const FP4StagePikmin& First,
    const FP4StagePikmin& Second, int32 Camp, int32 Points, FString& Error)
{
    TArray<FP4StartingPikminRow> Rows;
    Rows.Add({Row, First, Second, Camp, Points});
    return P4WriteStartingPikminRows(Table, Rows, Error);
}

bool P4WriteStartingPikminRows(UDataTable* Table, const TArray<FP4StartingPikminRow>& Rows, FString& Error)
{
    UScriptStruct* RowStruct = P4GameStructNamed(TEXT("PresetPikminDataTable"));
    if (!Table || !RowStruct)
    {
        Error = TEXT("The game's starting Pikmin table type is unavailable.");
        return false;
    }
    Table->RowStruct = RowStruct;
    TArray<TSharedPtr<FJsonValue>> Json;
    for (const FP4StartingPikminRow& Row : Rows)
    {
        auto Start = MakeShared<FJsonObject>();
        Start->SetStringField(TEXT("Name"), Row.Row);
        Start->SetNumberField(TEXT("NightStartCampId"), Row.Camp);
        Start->SetNumberField(TEXT("MaxNightPoint"), Row.Points);
        Start->SetArrayField(TEXT("FollowPikminNum1p"), Colors(Row.First));
        Start->SetArrayField(TEXT("FollowPikminNum2p"), Colors(Row.Second));
        Json.Add(MakeShared<FJsonValueObject>(Start));
    }
    if (!UP4AuthoringTools::ImportTableJson(Table, Serialize(MakeShared<FJsonValueArray>(Json))))
    {
        Error = TEXT("The starting Pikmin table ") + Table->GetName() + TEXT(" could not be written.");
        return false;
    }
    return true;
}

AActor* P4DandoriStageGameRule(const FString& World, const TArray<FString>& Sublevels)
{
    UClass* RuleClass = P4GameClassNamed(TEXT("CarrotGameRule"));
    if (!RuleClass)
        return nullptr;
    TArray<FString> Levels{World};
    Levels.Append(Sublevels);
    for (const FString& Package : Levels)
    {
        const UWorld* Level = LoadObject<UWorld>(nullptr, *P4ObjectPathOf(Package), nullptr, LOAD_NoWarn | LOAD_Quiet);
        if (Level && Level->PersistentLevel)
            for (AActor* Actor : Level->PersistentLevel->Actors)
                if (IsValid(Actor) && Actor->IsA(RuleClass))
                    return Actor;
    }
    return nullptr;
}

int32 P4DandoriStageMenuSeconds(const AActor* Rule)
{
    const FStructProperty* Settings = Rule ? FindFProperty<FStructProperty>(Rule->GetClass(), TEXT("GameSettings")) : nullptr;
    const FFloatProperty* Minutes = Settings ? FindFProperty<FFloatProperty>(Settings->Struct, TEXT("Minutes")) : nullptr;
    const FFloatProperty* Seconds = Settings ? FindFProperty<FFloatProperty>(Settings->Struct, TEXT("Seconds")) : nullptr;
    const FBoolProperty* Off = Settings ? FindFProperty<FBoolProperty>(Settings->Struct, TEXT("bDisableTimer")) : nullptr;
    if (!Minutes || !Seconds || !Off)
        return -1;
    const void* Data = Settings->ContainerPtrToValuePtr<void>(Rule);
    return int32(P4MapKit::DandoriStage::MenuSeconds(Minutes->GetPropertyValue_InContainer(Data),
        Seconds->GetPropertyValue_InContainer(Data), Off->GetPropertyValue_InContainer(Data)));
}

FObjectPropertyBase* P4GameRuleMedalField(const AActor* Rule)
{
    return Rule ? FindFProperty<FObjectPropertyBase>(Rule->GetClass(), TEXT("CaveOtakaraCollectRankTable")) : nullptr;
}

// The Pikmin types a player starts with, one bit each in the game's order (core/cave_info.h), and in that order.
static uint32 StartingTypes(const FP4StagePikmin& Pikmin)
{
    const int32 Counts[8] = {Pikmin.Red, Pikmin.Blue, Pikmin.Yellow, Pikmin.Rock, Pikmin.Winged, Pikmin.Purple,
        Pikmin.White, Pikmin.Ice};
    uint32 Mask = 0;
    for (uint32 Type = 0; Type < 8; ++Type)
        if (Counts[Type] > 0)
            Mask |= P4MapKit::CaveInfo::Bit(Type);
    return Mask;
}

uint32 P4AreaPikminMask(const TArray<EP4AreaPikmin>& Types)
{
    uint32 Mask = 0;
    for (EP4AreaPikmin Type : Types)
        Mask |= P4MapKit::CaveInfo::Bit(uint32(Type));
    return Mask;
}

bool P4WriteCaveInfoRow(UDataTable* Table, const FString& Json, FString& Error)
{
    UScriptStruct* RowStruct = P4GameStructNamed(TEXT("UICaveInfoTable"));
    if (!Table || !RowStruct)
    {
        Error = TEXT("The game's cave screen table type is unavailable.");
        return false;
    }
    Table->RowStruct = RowStruct;
    if (!UP4AuthoringTools::ImportTableJson(Table, Json))
    {
        Error = TEXT("The screen entry ") + Table->GetName() + TEXT(" could not be written.");
        return false;
    }
    return true;
}

bool FP4DandoriStageAssets::Create(const UP4DandoriStage* Form, const FP4DandoriStagePlan& Plan, uint64 CountsVersion,
    FString& Error)
{
    Error.Reset();
    if (!IsInGameThread() || !IsValid(Form) || !Generated.IsEmpty())
    {
        Error = TEXT("The stage's assets are made once, on the editor thread.");
        return false;
    }
    UClass* SceneClass = P4GameClassNamed(TEXT("GameSceneData"));
    UClass* CountsClass = P4GameClassNamed(TEXT("ActorPlacedNumAsset"));
    UClass* ListsClass = P4GameClassNamed(TEXT("ActorPlacementInfoListAsset"));
    if (!SceneClass || !CountsClass || !ListsClass || !P4GameStructNamed(TEXT("UICaveInfoTable")) ||
        !P4GameStructNamed(TEXT("PresetPikminDataTable")))
    {
        Error = TEXT("This project lacks the game's scene, counts, placement list or table types. Import a map first.");
        return false;
    }
    const bool Hub = Form->Menu != EP4DandoriMenu::TitleBattle;
    auto Fail = [&](const FString& Why)
    {
        if (!Why.IsEmpty())
            Error = Why;
        Release();
        return false;
    };
    // The parent inherits from the game's scene, at its own path. The floor names the parent, opens the creator's
    // level by a fixed selection and names its counts, which export fills from the level's placement list.
    UObject* Stock = Generated.Game(P4DandoriStockParentPath(Form->Menu), SceneClass, Error);
    UObject* Scene = Stock ? Generated.Make(Plan.ScenePackage, SceneClass, Error) : nullptr;
    UObject* Floor = Scene ? Generated.Make(Plan.FloorPackage, SceneClass, Error) : nullptr;
    UObject* Counts = Floor ? Generated.Make(Plan.CountsPackage, CountsClass, Error) : nullptr;
    // The level's own list of placement lists, as made: it holds none.
    UObject* Lists = Counts ? Generated.Make(Plan.ListsPackage, ListsClass, Error) : nullptr;
    UDataTable* Preset =
        Lists ? Generated.MakeTable(Plan.PresetPackage, P4GameStructNamed(TEXT("PresetPikminDataTable")), Error) : nullptr;
    UDataTable* MenuTable =
        Preset && Hub ? Generated.MakeTable(Plan.MenuPackage, P4GameStructNamed(TEXT("UICaveInfoTable")), Error) : nullptr;
    if (!Preset || (Hub && !MenuTable) || !P4WriteEmptyCounts(Counts, CountsVersion, Error) ||
        !P4WriteGameScene(Scene, Stock, FString(), nullptr, Error) ||
        !P4WriteGameScene(Floor, Scene, Plan.World, Counts, Error))
        return Fail(FString());
    FloorCounts = Counts;

    // The starting Pikmin. A challenge has one player, whose second map is empty. In a battle the second player
    // starts with the same Pikmin unless the form gives them others.
    FP4StagePikmin Second = Form->bOpponentDiffers ? Form->OpponentStartingPikmin : Form->StartingPikmin;
    if (Form->Menu == EP4DandoriMenu::Challenge)
    {
        Second = FP4StagePikmin();
        Second.Red = 0;
    }
    if (!P4WriteStartingPikmin(Preset, Plan.PresetRow, Form->StartingPikmin, Second, -1, 0, Error))
        return Fail(FString());

    // A hub stage's menu row, written whole from the form: the types it starts with are shown, marked found and
    // suggested, with the form's other types shown beside them, and the time is the level's clock. The game's stage
    // rows leave the time and difficulty at 0 and keep them in a row named after the stage's level; Tsuchi gives this
    // one row for both names.
    if (Hub)
    {
        const int32 Time = P4DandoriStageMenuSeconds(P4DandoriStageGameRule(Plan.World, Plan.Sublevels));
        if (Time <= 0)
            return Fail(TEXT("Put the game's game rule in the stage's level and give it a clock: Minutes and Seconds under Game Settings."));
        P4MapKit::CaveInfo::Input Row;
        Row.Row = TCHAR_TO_UTF8(*Plan.MenuRow);
        Row.Kind = Form->Menu == EP4DandoriMenu::Challenge ? P4MapKit::CaveInfo::Rule::Challenge : P4MapKit::CaveInfo::Rule::Battle;
        uint32 Starting = StartingTypes(Form->StartingPikmin);
        if (Form->bOpponentDiffers && Form->Menu != EP4DandoriMenu::Challenge)
            Starting |= StartingTypes(Form->OpponentStartingPikmin);
        Row.Found = Starting;
        Row.Shown = Starting | P4AreaPikminMask(Form->OtherPikmin);
        for (uint32 Type = 0; Type < 8; ++Type)
            if (Starting & P4MapKit::CaveInfo::Bit(Type))
                Row.Suggested.push_back(Type);
        Row.RecommendPikmin = Form->Menu == EP4DandoriMenu::Challenge ? FMath::Max(0, Form->RecommendedPikmin) : 0;
        Row.Difficulty = FMath::Clamp(Form->Difficulty, 1, 5);
        Row.Timer = Time;
        Row.FixedNum = P4DandoriStageFixedNum(Plan.Key);
        if (!P4WriteCaveInfoRow(MenuTable, UTF8_TO_TCHAR(P4MapKit::CaveInfo::Row(Row).c_str()), Error))
            return Fail(FString());
    }

    // A challenge's medal scores: a table of the mod's own with one row named after the level, which the level's
    // game rule names while export cooks the level. The game finds a level's medals by its name in that table.
    if (!Plan.MedalsPackage.IsEmpty())
    {
        AActor* Found = P4DandoriStageGameRule(Plan.World, Plan.Sublevels);
        UScriptStruct* RankRow = P4GameStructNamed(TEXT("CaveOtakaraCollectRank"));
        if (!Found || !P4GameRuleMedalField(Found))
            return Fail(TEXT("Put the game's game rule in the stage's level to give it medal scores. Import the stage you start from to copy its rule."));
        if (!RankRow)
            return Fail(TEXT("The game's medal table type is unavailable."));
        Medals = Generated.MakeTable(Plan.MedalsPackage, RankRow, Error);
        if (!Medals)
            return Fail(FString());
        auto Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("Name"), Plan.MedalsRow);
        Row->SetNumberField(TEXT("Gold"), Form->GoldScore);
        Row->SetNumberField(TEXT("Silver"), Form->SilverScore);
        Row->SetNumberField(TEXT("Copper"), Form->BronzeScore);
        if (!UP4AuthoringTools::ImportTableJson(
                Medals, Serialize(MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueObject>(Row)}))))
            return Fail(TEXT("The stage's medal table could not be written."));
        Rule = Found;
    }
    return true;
}
