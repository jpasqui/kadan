#include "P4GeneratedScene.h"
#include "P4AuthoringRows.h"
#include "P4GameNames.h"
#include "P4GamePreviewWorld.h"
#include "Dom/JsonObject.h"
#include "Engine/DataTable.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/PackageName.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

namespace
{
FString Serialize(const TSharedRef<FJsonObject>& Object)
{
    FString Text;
    FJsonSerializer::Serialize(Object, TJsonWriterFactory<>::Create(&Text));
    return Text;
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
    Package->Rename(*(TEXT("/Temp/KadanGeneratedReleased/") + FGuid::NewGuid().ToString(EGuidFormats::Digits)), nullptr,
        REN_DontCreateRedirectors | REN_DoNotDirty | REN_NonTransactional | REN_ForceNoResetLoaders);
    Package->MarkPendingKill();
}
} // namespace

UClass* P4GameClassNamed(const TCHAR* Name)
{
    return FindObject<UClass>(nullptr, *(FString(TEXT(P4_GAME_SCRIPT_PACKAGE ".")) + Name));
}
UScriptStruct* P4GameStructNamed(const TCHAR* Name)
{
    return FindObject<UScriptStruct>(nullptr, *(FString(TEXT(P4_GAME_SCRIPT_PACKAGE ".")) + Name));
}

UObject* FP4GeneratedPackages::Make(const FString& Package, UClass* Class, FString& Error)
{
    if (!Class || FindPackage(nullptr, *Package) || FPackageName::DoesPackageExist(Package))
    {
        Error = Package + TEXT(" is where export puts a generated asset, and something is already there.");
        return nullptr;
    }
    UPackage* Created = CreatePackage(*Package);
    Owned.Emplace(Created);
    UObject* Object =
        NewObject<UObject>(Created, Class, FName(*FPackageName::GetShortName(Package)), RF_Public | RF_Standalone);
    if (Object)
        Made.Emplace(Object);
    return Object;
}

UDataTable* FP4GeneratedPackages::MakeTable(const FString& Package, UScriptStruct* Row, FString& Error)
{
    if (!Row)
    {
        Error = TEXT("The game's row type for ") + Package + TEXT(" is unavailable.");
        return nullptr;
    }
    UDataTable* Table = Cast<UDataTable>(Make(Package, UDataTable::StaticClass(), Error));
    if (Table)
        Table->RowStruct = Row;
    return Table;
}

UObject* FP4GeneratedPackages::Game(const FString& ObjectPath, UClass* Class, FString& Error)
{
    const FString PackageName = FPackageName::ObjectPathToPackageName(ObjectPath);
    UObject* Found = FindObject<UObject>(nullptr, *ObjectPath);
    if (!Found && FPackageName::DoesPackageExist(PackageName))
        Found = LoadObject<UObject>(nullptr, *ObjectPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
    if (!Found)
    {
        UPackage* Package = FindPackage(nullptr, *PackageName);
        if (!Package)
        {
            Package = CreatePackage(*PackageName);
            StandInPackages.Emplace(Package);
        }
        Found = NewObject<UObject>(
            Package, Class, FName(*FPackageName::ObjectPathToObjectName(ObjectPath)), RF_Public | RF_Standalone);
        StandIns.Emplace(Found);
    }
    if (!Found || Found->GetClass() != Class)
    {
        Error = TEXT("The game's ") + FPackageName::ObjectPathToObjectName(ObjectPath) +
            TEXT(" in this project is not of the game's type ") + (Class ? Class->GetName() : FString()) + TEXT(".");
        return nullptr;
    }
    return Found;
}

void FP4GeneratedPackages::Release()
{
    for (const TStrongObjectPtr<UObject>& Object : Made)
        Discard(Object.Get());
    Made.Reset();
    for (const TStrongObjectPtr<UPackage>& Package : Owned)
        Discard(Package.Get());
    Owned.Reset();
    // A stand-in must not keep the game's path taken after the export.
    for (const TStrongObjectPtr<UObject>& StandIn : StandIns)
        if (UObject* Object = StandIn.Get())
        {
            if (!StandInPackages.ContainsByPredicate(
                    [&](const TStrongObjectPtr<UPackage>& Package) { return Package.Get() == Object->GetOutermost(); }))
                Object->Rename(
                    nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_DoNotDirty | REN_NonTransactional);
            Discard(Object);
        }
    StandIns.Reset();
    for (const TStrongObjectPtr<UPackage>& Package : StandInPackages)
        Discard(Package.Get());
    StandInPackages.Reset();
}

TArray<UObject*> FP4GeneratedPackages::Objects() const
{
    TArray<UObject*> Out;
    for (const TStrongObjectPtr<UObject>& Object : Made)
        Out.Add(Object.Get());
    return Out;
}

TArray<FString> FP4GeneratedPackages::Packages() const
{
    TArray<FString> Out;
    for (const TStrongObjectPtr<UPackage>& Package : Owned)
        Out.Add(Package->GetName());
    return Out;
}

bool P4WriteGameScene(UObject* Scene, UObject* Parent, const FString& WorldPackage, UObject* Counts, FString& Error)
{
    UClass* Proc = P4GameClassNamed(TEXT("SPDefault"));
    if (!IsValid(Scene) || !IsValid(Parent) || !Proc)
    {
        Error = TEXT("The game's scene types are unavailable.");
        return false;
    }
    auto Values = MakeShared<FJsonObject>();
    Values->SetStringField(TEXT("ParentScene"), Parent->GetPathName());
    if (!WorldPackage.IsEmpty())
    {
        Values->SetStringField(TEXT("OpenLevel"), WorldPackage + TEXT(".") + FPackageName::GetShortName(WorldPackage));
        auto Info = MakeShared<FJsonObject>();
        Info->SetStringField(TEXT("ActorPlacedNumAsset"), Counts ? Counts->GetPathName() : FString());
        Values->SetObjectField(TEXT("GameSceneInfo"), Info);
    }
    if (!UP4AuthoringTools::NativeApplyAssetValues(Scene, Serialize(Values)))
    {
        Error = TEXT("The scene ") + Scene->GetName() + TEXT(" could not be written.");
        return false;
    }
    FClassProperty* ProcField = FindFProperty<FClassProperty>(Scene->GetClass(), TEXT("SceneProc"));
    FBoolProperty* Variable = FindFProperty<FBoolProperty>(Scene->GetClass(), TEXT("bVariableOpenLevel"));
    if (!ProcField || !Variable || !Proc->IsChildOf(ProcField->MetaClass))
    {
        Error = TEXT("The game's scene has no scene procedure or level selection field.");
        return false;
    }
    ProcField->SetObjectPropertyValue_InContainer(Scene, Proc);
    Variable->SetPropertyValue_InContainer(Scene, false);
    return true;
}

bool P4WriteEmptyCounts(UObject* Counts, uint64 Version, FString& Error)
{
    return P4WriteCounts(Counts, Version, TMap<FString, int32>(), Error);
}

bool P4WriteCounts(UObject* Counts, uint64 Version, const TMap<FString, int32>& Of, FString& Error)
{
    FStructProperty* CountInfo =
        IsValid(Counts) ? FindFProperty<FStructProperty>(Counts->GetClass(), TEXT("ActorPlacedNumInfo")) : nullptr;
    FMapProperty* CountMap =
        CountInfo ? FindFProperty<FMapProperty>(CountInfo->Struct, TEXT("ExploreRateActorNum")) : nullptr;
    FEnumProperty* EnumKey = CountMap ? CastField<FEnumProperty>(CountMap->KeyProp) : nullptr;
    FByteProperty* ByteKey = CountMap ? CastField<FByteProperty>(CountMap->KeyProp) : nullptr;
    const UEnum* CountEnum = EnumKey ? EnumKey->GetEnum() : ByteKey ? ByteKey->Enum : nullptr;
    const TArray<FString> Categories = P4GamePreviewExploreCategories(CountEnum);
    if (!CountMap || Categories.Num() == 0 || Version == 0 || Version > (uint64(1) << 53))
    {
        Error = TEXT("The game's placement counts format is unavailable.");
        return false;
    }
    for (const TPair<FString, int32>& Count : Of)
        if (!Categories.Contains(Count.Key) || Count.Value < 0)
        {
            Error = TEXT("The game's placement counts have no category ") + Count.Key + TEXT(".");
            return false;
        }
    TArray<TSharedPtr<FJsonValue>> Entries;
    for (const FString& Category : Categories)
    {
        const int32* Count = Of.Find(Category);
        Entries.Add(MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{
            MakeShared<FJsonValueString>(Category), MakeShared<FJsonValueNumber>(Count ? *Count : 0)}));
    }
    auto Info = MakeShared<FJsonObject>();
    Info->SetNumberField(TEXT("AssetVersion"), double(Version));
    Info->SetArrayField(TEXT("ExploreRateActorNum"), Entries);
    auto Values = MakeShared<FJsonObject>();
    Values->SetObjectField(TEXT("ActorPlacedNumInfo"), Info);
    if (!UP4AuthoringTools::NativeApplyAssetValues(Counts, Serialize(Values)))
    {
        Error = TEXT("The placement counts ") + Counts->GetName() + TEXT(" could not be written.");
        return false;
    }
    return true;
}

namespace
{
// Where a level's World Settings name the map's lists of placement lists, or null for settings that are not the game's.
FArrayProperty* OwnPlacementListsField(const UObject* Settings)
{
    FArrayProperty* Field =
        Settings ? FindFProperty<FArrayProperty>(Settings->GetClass(), TEXT("ActorPlacementInfoListAssets")) : nullptr;
    return Field && CastField<FSoftObjectProperty>(Field->Inner) ? Field : nullptr;
}
} // namespace

FP4NameOwnPlacementLists::FP4NameOwnPlacementLists(UWorld* World, UObject* Lists)
{
    AWorldSettings* Found = World && World->PersistentLevel ? World->PersistentLevel->GetWorldSettings(false) : nullptr;
    FArrayProperty* Field = OwnPlacementListsField(Found);
    if (!Lists || !Field)
        return;
    bNamed = true;
    FScriptArrayHelper Array(Field, Field->ContainerPtrToValuePtr<void>(Found));
    if (Array.Num())
        return;
    Array.Resize(1);
    CastFieldChecked<FSoftObjectProperty>(Field->Inner)->SetPropertyValue(Array.GetRawPtr(0), FSoftObjectPtr(Lists));
    Settings = Found;
    bAdded = true;
}

FP4NameOwnPlacementLists::~FP4NameOwnPlacementLists()
{
    FArrayProperty* Field = bAdded ? OwnPlacementListsField(Settings.Get()) : nullptr;
    if (Field)
        FScriptArrayHelper(Field, Field->ContainerPtrToValuePtr<void>(Settings.Get())).Resize(0);
}
