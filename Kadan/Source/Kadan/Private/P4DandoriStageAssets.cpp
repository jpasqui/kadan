#include "P4DandoriStageAssets.h"
#include "P4AuthoringRows.h"
#include "P4GameNames.h"
#include "P4GamePreviewWorld.h"
#include "Dom/JsonObject.h"
#include "Engine/DataTable.h"
#include "Misc/Crc.h"
#include "Misc/PackageName.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

namespace
{
UClass* GameClass(const TCHAR* Name)
{
    return FindObject<UClass>(nullptr, *(FString(TEXT(P4_GAME_SCRIPT_PACKAGE ".")) + Name));
}
UScriptStruct* GameStruct(const TCHAR* Name)
{
    return FindObject<UScriptStruct>(nullptr, *(FString(TEXT(P4_GAME_SCRIPT_PACKAGE ".")) + Name));
}
FString Serialize(const TSharedRef<FJsonValue>& Value)
{
    FString Text;
    FJsonSerializer::Serialize(Value, FString(), TJsonWriterFactory<>::Create(&Text));
    return Text;
}
FString Serialize(const TSharedRef<FJsonObject>& Object)
{
    FString Text;
    FJsonSerializer::Serialize(Object, TJsonWriterFactory<>::Create(&Text));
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
void Discard(UObject* Object)
{
    if (!Object)
        return;
    Object->ClearFlags(RF_Public | RF_Standalone);
    Object->SetFlags(RF_Transient);
    Object->MarkPendingKill();
}
void Discard(UPackage* Package)
{
    if (!Package || Package == GetTransientPackage())
        return;
    // Under another name, so the next export can make its assets at the same paths.
    Package->SetDirtyFlag(false);
    Package->Rename(*(TEXT("/Temp/KadanStageReleased/") + FGuid::NewGuid().ToString(EGuidFormats::Digits)), nullptr,
        REN_DontCreateRedirectors | REN_DoNotDirty | REN_NonTransactional | REN_ForceNoResetLoaders);
    Package->MarkPendingKill();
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

UObject* FP4DandoriStageAssets::Make(const FString& Package, UClass* Class, FString& Error)
{
    if (FindPackage(nullptr, *Package) || FPackageName::DoesPackageExist(Package))
    {
        Error = Package + TEXT(" is where export puts a generated asset of the stage, and something is already there.");
        return nullptr;
    }
    UPackage* Created = CreatePackage(*Package);
    Owned.Emplace(Created);
    UObject* Object = NewObject<UObject>(Created, Class, FName(*FPackageName::GetShortName(Package)), RF_Public | RF_Standalone);
    if (Object)
        Made.Emplace(Object);
    return Object;
}

bool FP4DandoriStageAssets::Create(const UP4DandoriStage* Form, const FP4DandoriStagePlan& Plan, uint64 CountsVersion,
    UDataTable* Menu, FString& Error)
{
    Error.Reset();
    if (!IsInGameThread() || !IsValid(Form) || Made.Num())
    {
        Error = TEXT("The stage's assets are made once, on the editor thread.");
        return false;
    }
    UClass* SceneClass = GameClass(TEXT("GameSceneData"));
    UClass* CountsClass = GameClass(TEXT("ActorPlacedNumAsset"));
    UClass* Proc = GameClass(TEXT("SPDefault"));
    UScriptStruct* PresetRow = GameStruct(TEXT("PresetPikminDataTable"));
    UScriptStruct* MenuRow = GameStruct(TEXT("UICaveInfoTable"));
    if (!SceneClass || !CountsClass || !Proc || !PresetRow || !MenuRow)
    {
        Error = TEXT("This project lacks the game's scene, counts or table types. Import a map first.");
        return false;
    }
    const bool Hub = Form->Menu != EP4DandoriMenu::TitleBattle;
    if (Hub && (!Menu || Menu->RowStruct != MenuRow))
    {
        Error = TEXT("Import the game's DT_UICaveInfo table, from which the stage's menu entry is copied.");
        return false;
    }

    // The game's scene the parent inherits from, at its own path.
    const FString StockPath = P4DandoriStockParentPath(Form->Menu);
    const FString StockPackageName = FPackageName::ObjectPathToPackageName(StockPath);
    UObject* StockScene = FindObject<UObject>(nullptr, *StockPath);
    if (!StockScene && FPackageName::DoesPackageExist(StockPackageName))
        StockScene = LoadObject<UObject>(nullptr, *StockPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
    if (!StockScene)
    {
        UPackage* Package = FindPackage(nullptr, *StockPackageName);
        if (!Package)
        {
            Package = CreatePackage(*StockPackageName);
            StockPackage.Reset(Package);
        }
        StockScene = NewObject<UObject>(
            Package, SceneClass, FName(*FPackageName::ObjectPathToObjectName(StockPath)), RF_Public | RF_Standalone);
        Stock.Reset(StockScene);
    }
    if (!StockScene || StockScene->GetClass() != SceneClass)
    {
        Error = TEXT("The game's ") + FPackageName::ObjectPathToObjectName(StockPath) +
            TEXT(" in this project is not one of the game's scenes.");
        return false;
    }

    UObject* Scene = Make(Plan.ScenePackage, SceneClass, Error);
    UObject* Floor = Scene ? Make(Plan.FloorPackage, SceneClass, Error) : nullptr;
    UObject* Counts = Floor ? Make(Plan.CountsPackage, CountsClass, Error) : nullptr;
    UDataTable* Preset = Counts ? Cast<UDataTable>(Make(Plan.PresetPackage, UDataTable::StaticClass(), Error)) : nullptr;
    UDataTable* MenuTable =
        Preset && Hub ? Cast<UDataTable>(Make(Plan.MenuPackage, UDataTable::StaticClass(), Error)) : nullptr;
    if (!Preset || (Hub && !MenuTable))
    {
        Release();
        return false;
    }
    auto Fail = [&](const FString& Why)
    {
        Error = Why;
        Release();
        return false;
    };

    // Placement counts: every explore category present, at zero. The game indexes each without checking it.
    FStructProperty* CountInfo = FindFProperty<FStructProperty>(CountsClass, TEXT("ActorPlacedNumInfo"));
    FMapProperty* CountMap = CountInfo ? FindFProperty<FMapProperty>(CountInfo->Struct, TEXT("ExploreRateActorNum")) : nullptr;
    FEnumProperty* EnumKey = CountMap ? CastField<FEnumProperty>(CountMap->KeyProp) : nullptr;
    FByteProperty* ByteKey = CountMap ? CastField<FByteProperty>(CountMap->KeyProp) : nullptr;
    const UEnum* CountEnum = EnumKey ? EnumKey->GetEnum() : ByteKey ? ByteKey->Enum : nullptr;
    const TArray<FString> Categories = P4GamePreviewExploreCategories(CountEnum);
    if (!CountMap || Categories.Num() == 0 || CountsVersion == 0 || CountsVersion > (uint64(1) << 53))
        return Fail(TEXT("The game's placement counts format is unavailable."));
    TArray<TSharedPtr<FJsonValue>> Entries;
    for (const FString& Category : Categories)
        Entries.Add(MakeShared<FJsonValueArray>(
            TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueString>(Category), MakeShared<FJsonValueNumber>(0)}));
    auto Info = MakeShared<FJsonObject>();
    Info->SetNumberField(TEXT("AssetVersion"), double(CountsVersion));
    Info->SetArrayField(TEXT("ExploreRateActorNum"), Entries);
    auto CountValues = MakeShared<FJsonObject>();
    CountValues->SetObjectField(TEXT("ActorPlacedNumInfo"), Info);
    if (!UP4AuthoringTools::NativeApplyAssetValues(Counts, Serialize(CountValues)))
        return Fail(TEXT("The stage's placement counts could not be written."));

    // The scenes. The parent names the game's scene; the floor names the parent, opens the creator's level by a
    // fixed selection and names the counts.
    auto ParentValues = MakeShared<FJsonObject>();
    ParentValues->SetStringField(TEXT("ParentScene"), StockScene->GetPathName());
    auto FloorValues = MakeShared<FJsonObject>();
    FloorValues->SetStringField(TEXT("ParentScene"), Scene->GetPathName());
    FloorValues->SetStringField(TEXT("OpenLevel"), Plan.World + TEXT(".") + FPackageName::GetShortName(Plan.World));
    auto SceneInfo = MakeShared<FJsonObject>();
    SceneInfo->SetStringField(TEXT("ActorPlacedNumAsset"), Counts->GetPathName());
    FloorValues->SetObjectField(TEXT("GameSceneInfo"), SceneInfo);
    if (!UP4AuthoringTools::NativeApplyAssetValues(Scene, Serialize(ParentValues)) ||
        !UP4AuthoringTools::NativeApplyAssetValues(Floor, Serialize(FloorValues)))
        return Fail(TEXT("The stage's scenes could not be written."));
    FClassProperty* ProcField = FindFProperty<FClassProperty>(SceneClass, TEXT("SceneProc"));
    FBoolProperty* Variable = FindFProperty<FBoolProperty>(SceneClass, TEXT("bVariableOpenLevel"));
    if (!ProcField || !Variable || !Proc->IsChildOf(ProcField->MetaClass))
        return Fail(TEXT("The game's scene has no scene procedure or level selection field."));
    for (UObject* Each : {Scene, Floor})
    {
        ProcField->SetObjectPropertyValue_InContainer(Each, Proc);
        Variable->SetPropertyValue_InContainer(Each, false);
    }

    // The starting Pikmin: both players' maps, with all ten colors.
    Preset->RowStruct = PresetRow;
    auto Start = MakeShared<FJsonObject>();
    Start->SetStringField(TEXT("Name"), Plan.PresetRow);
    Start->SetNumberField(TEXT("NightStartCampId"), -1);
    Start->SetNumberField(TEXT("MaxNightPoint"), 0);
    Start->SetArrayField(TEXT("FollowPikminNum1p"), Colors(Form->StartingPikmin));
    // A challenge has one player, whose second map is empty. In a battle the second player starts with the
    // same Pikmin unless the form gives them others.
    FP4StagePikmin Second = Form->bOpponentDiffers ? Form->OpponentStartingPikmin : Form->StartingPikmin;
    if (Form->Menu == EP4DandoriMenu::Challenge)
    {
        Second = FP4StagePikmin();
        Second.Red = 0;
    }
    Start->SetArrayField(TEXT("FollowPikminNum2p"), Colors(Second));
    if (!UP4AuthoringTools::ImportTableJson(
            Preset, Serialize(MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueObject>(Start)}))))
        return Fail(TEXT("The stage's starting Pikmin table could not be written."));

    // A hub stage's menu row: the chosen stock row with the stage's own name and FixedNum.
    if (Hub)
    {
        TArray<TSharedPtr<FJsonValue>> Rows;
        const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(UP4AuthoringTools::NativeTableRowsJson(Menu));
        if (!FJsonSerializer::Deserialize(Reader, Rows))
            return Fail(TEXT("The game's DT_UICaveInfo could not be read."));
        TSharedPtr<FJsonObject> Row;
        for (const TSharedPtr<FJsonValue>& Each : Rows)
            if (Each.IsValid() && Each->Type == EJson::Object &&
                Each->AsObject()->GetStringField(TEXT("Name")) == Form->From.ToString())
                Row = Each->AsObject();
        if (!Row.IsValid())
            return Fail(TEXT("The game's DT_UICaveInfo has no row ") + Form->From.ToString() +
                TEXT(". Choose one of the game's stages."));
        auto Copy = MakeShared<FJsonObject>(*Row);
        Copy->SetStringField(TEXT("Name"), Plan.MenuRow);
        Copy->SetNumberField(TEXT("FixedNum"), P4DandoriStageFixedNum(Plan.Key));
        Copy->SetBoolField(TEXT("bUnlock"), true);
        if (Form->RecommendedPikmin > 0)
            Copy->SetNumberField(TEXT("RecommendPikmin"), Form->RecommendedPikmin);
        MenuTable->RowStruct = MenuRow;
        if (!UP4AuthoringTools::ImportTableJson(MenuTable,
                Serialize(MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueObject>(Copy)}))))
            return Fail(TEXT("The stage's menu entry could not be written."));
    }
    return true;
}

void FP4DandoriStageAssets::Release()
{
    for (const TStrongObjectPtr<UObject>& Object : Made)
        Discard(Object.Get());
    Made.Reset();
    for (const TStrongObjectPtr<UPackage>& Package : Owned)
        Discard(Package.Get());
    Owned.Reset();
    // The stand-in must not keep the game's path taken after the export.
    if (Stock.IsValid())
    {
        UObject* StandIn = Stock.Get();
        if (StockPackage.IsValid())
            Discard(StockPackage.Get());
        else
            StandIn->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_DoNotDirty | REN_NonTransactional);
        Discard(StandIn);
    }
    Stock.Reset();
    StockPackage.Reset();
}

TArray<UObject*> FP4DandoriStageAssets::Objects() const
{
    TArray<UObject*> Out;
    for (const TStrongObjectPtr<UObject>& Object : Made)
        Out.Add(Object.Get());
    return Out;
}

TArray<FString> FP4DandoriStageAssets::Packages() const
{
    TArray<FString> Out;
    for (const TStrongObjectPtr<UPackage>& Package : Owned)
        Out.Add(Package->GetName());
    return Out;
}
