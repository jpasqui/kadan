#include "P4EnvParamTools.h"
#include "P4Common.h"
#include "P4GameLighting.h"
#include "P4GameNames.h"
#include "P4GamePaths.h"
#include "P4KadanEditor.h"
#include "P4NativeConstructionPreview.h"
#include "P4OriginalRecord.h"
#include "AssetRegistryModule.h"
#include "AssetTypeCategories.h"
#include "Components/ReflectionCaptureComponent.h"
#include "Editor.h"
#include "Engine/DataAsset.h"
#include "Engine/Level.h"
#include "Engine/MapBuildDataRegistry.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/FileManager.h"
#include "LightingBuildOptions.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "ScopedTransaction.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"

namespace
{
const TCHAR* const EnvControllerClassPath = TEXT(P4_GAME_SCRIPT_PACKAGE ".EnvController");
const TCHAR* const EnvParamSceneClassPath = TEXT(P4_GAME_SCRIPT_PACKAGE ".EnvParamScene");

const TCHAR* const GameProvenanceKeys[] = {
    TEXT("P4OriginalRecord"),
    TEXT("P4NativeTextureBaseline"),
    TEXT("P4NativeMeshBaseline"),
    TEXT("P4NativeObjectBaseline"),
    TEXT("P4NativeObjectValuesNotHeld"),
    TEXT("P4NativeLevelBaseline"),
    TEXT("P4NativeLevelImported"),
    TEXT("P4NativeLevelLighting"),
    TEXT("P4NativeLevelRunLines"),
    TEXT("P4GameRows"),
    TEXT("P4KadanCopiedGameAsset"),
    TEXT("P4KadanCopiedGameDataFailure"),
    TEXT("P4BlueprintStandIn"),
};

bool IsStockGameAsset(const UObject* Asset)
{
    if (!IsValid(Asset))
        return false;
    const FString Package = Asset->GetOutermost()->GetName();
    if (Package.StartsWith(TEXT("/Game/Carrot4/"), ESearchCase::IgnoreCase))
        return true;
    return P4QueryOriginalAsset(const_cast<UObject*>(Asset)).IsOriginal();
}

bool PackageInUse(const FString& PackagePath)
{
    return FindPackage(nullptr, *PackagePath) != nullptr || FPackageName::DoesPackageExist(PackagePath);
}

FString SanitizeLeafName(const FString& Raw, const TCHAR* Fallback)
{
    FString Out;
    Out.Reserve(Raw.Len());
    for (TCHAR C : Raw)
    {
        if (FChar::IsAlnum(C) || C == TEXT('_'))
            Out.AppendChar(C);
        else if (C == TEXT('-') || C == TEXT(' ') || C == TEXT('.'))
            Out.AppendChar(TEXT('_'));
    }
    while (Out.StartsWith(TEXT("_")))
        Out.RightChopInline(1);
    if (Out.IsEmpty() || FChar::IsDigit(Out[0]))
        Out = FString(Fallback) + (Out.IsEmpty() ? FString() : TEXT("_") + Out);
    return Out;
}

FString UniquePackagePath(const FString& Folder, const FString& BaseLeaf, TSet<FString>& Reserved)
{
    const FString CleanFolder = Folder.EndsWith(TEXT("/")) ? Folder.LeftChop(1) : Folder;
    const FString CleanLeaf = SanitizeLeafName(BaseLeaf, TEXT("EnvParam"));
    FString Candidate = CleanFolder + TEXT("/") + CleanLeaf;
    int32 Suffix = 2;
    while (Reserved.Contains(Candidate.ToLower()) || PackageInUse(Candidate))
    {
        Candidate = FString::Printf(TEXT("%s/%s_%d"), *CleanFolder, *CleanLeaf, Suffix++);
    }
    Reserved.Add(Candidate.ToLower());
    return Candidate;
}

bool SaveCreatedPackage(UPackage* Package, UObject* Asset, FString& Error)
{
    if (!Package || !Asset)
    {
        Error = TEXT("Cannot save an invalid environment asset.");
        return false;
    }
    const FString PackageName = Package->GetName();
    FString Filename;
    if (!FPackageName::TryConvertLongPackageNameToFilename(PackageName, Filename, FPackageName::GetAssetPackageExtension()))
    {
        Error = TEXT("Could not resolve file path for ") + PackageName + TEXT(".");
        return false;
    }
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(Filename), true);
    const bool Saved = UPackage::SavePackage(
        Package, Asset, RF_Public | RF_Standalone, *Filename, GError, nullptr, false, true, SAVE_NoError);
    if (!Saved)
    {
        Error = TEXT("Failed to save ") + PackageName + TEXT(".");
        return false;
    }
    return true;
}

void StripGameProvenance(UObject* Copy)
{
    if (!Copy)
        return;
    UPackage* Package = Copy->GetOutermost();
    if (!Package)
        return;
    if (UMetaData* Meta = Package->GetMetaData())
    {
        for (const TCHAR* Key : GameProvenanceKeys)
            Meta->RemoveValue(Copy, Key);
    }
}

void CollectStructObjectRefs(const UStruct* Struct, const void* Container, TArray<UObject*>& OutRefs, int32 Depth = 0,
    bool bLoadSoftRefs = true, TArray<FString>* OutUnloadedSoftPackages = nullptr)
{
    if (!Struct || !Container || Depth > 12)
        return;
    for (TFieldIterator<FProperty> It(Struct); It; ++It)
    {
        FProperty* Prop = *It;
        if (Prop->HasAnyPropertyFlags(CPF_Transient))
            continue;
        for (int32 Dim = 0; Dim < Prop->ArrayDim; ++Dim)
        {
            const void* ValuePtr = Prop->ContainerPtrToValuePtr<void>(Container, Dim);
            if (const FSoftObjectProperty* Soft = CastField<FSoftObjectProperty>(Prop))
            {
                const FSoftObjectPtr& Ptr = Soft->GetPropertyValue(ValuePtr);
                if (!Ptr.IsNull())
                {
                    if (UObject* Obj = bLoadSoftRefs ? Ptr.LoadSynchronous() : Ptr.Get())
                        OutRefs.Add(Obj);
                    else if (!bLoadSoftRefs && OutUnloadedSoftPackages)
                    {
                        const FString Pkg = Ptr.ToSoftObjectPath().GetLongPackageName();
                        if (!Pkg.IsEmpty())
                            OutUnloadedSoftPackages->Add(Pkg);
                    }
                }
            }
            else if (const FObjectPropertyBase* ObjProp = CastField<FObjectPropertyBase>(Prop))
            {
                if (UObject* Obj = ObjProp->GetObjectPropertyValue(ValuePtr))
                    OutRefs.Add(Obj);
            }
            else if (const FArrayProperty* ArrayProp = CastField<FArrayProperty>(Prop))
            {
                FScriptArrayHelper Helper(ArrayProp, ValuePtr);
                for (int32 Index = 0; Index < Helper.Num(); ++Index)
                {
                    const void* Elem = Helper.GetRawPtr(Index);
                    if (const FSoftObjectProperty* InnerSoft = CastField<FSoftObjectProperty>(ArrayProp->Inner))
                    {
                        const FSoftObjectPtr& Ptr = InnerSoft->GetPropertyValue(Elem);
                        if (!Ptr.IsNull())
                        {
                            if (UObject* Obj = bLoadSoftRefs ? Ptr.LoadSynchronous() : Ptr.Get())
                                OutRefs.Add(Obj);
                            else if (!bLoadSoftRefs && OutUnloadedSoftPackages)
                            {
                                const FString Pkg = Ptr.ToSoftObjectPath().GetLongPackageName();
                                if (!Pkg.IsEmpty())
                                    OutUnloadedSoftPackages->Add(Pkg);
                            }
                        }
                    }
                    else if (const FObjectPropertyBase* InnerObj = CastField<FObjectPropertyBase>(ArrayProp->Inner))
                    {
                        if (UObject* Obj = InnerObj->GetObjectPropertyValue(Elem))
                            OutRefs.Add(Obj);
                    }
                    else if (const FStructProperty* InnerStruct = CastField<FStructProperty>(ArrayProp->Inner))
                    {
                        CollectStructObjectRefs(
                            InnerStruct->Struct, Elem, OutRefs, Depth + 1, bLoadSoftRefs, OutUnloadedSoftPackages);
                    }
                }
            }
            else if (const FStructProperty* StructProp = CastField<FStructProperty>(Prop))
            {
                CollectStructObjectRefs(
                    StructProp->Struct, ValuePtr, OutRefs, Depth + 1, bLoadSoftRefs, OutUnloadedSoftPackages);
            }
        }
    }
}

void RewireStructEnvParamRefs(
    const UStruct* Struct, void* Container, TFunctionRef<UObject*(UObject*)> MapEnvParam, int32 Depth = 0)
{
    if (!Struct || !Container || Depth > 12)
        return;
    for (TFieldIterator<FProperty> It(Struct); It; ++It)
    {
        FProperty* Prop = *It;
        if (Prop->HasAnyPropertyFlags(CPF_Transient))
            continue;
        for (int32 Dim = 0; Dim < Prop->ArrayDim; ++Dim)
        {
            void* ValuePtr = Prop->ContainerPtrToValuePtr<void>(Container, Dim);
            if (const FSoftObjectProperty* Soft = CastField<FSoftObjectProperty>(Prop))
            {
                const FSoftObjectPtr& Ptr = Soft->GetPropertyValue(ValuePtr);
                if (!Ptr.IsNull())
                {
                    if (UObject* Loaded = Ptr.LoadSynchronous())
                        if (UObject* Mapped = MapEnvParam(Loaded))
                            Soft->SetPropertyValue(ValuePtr, FSoftObjectPtr(Mapped));
                }
            }
            else if (const FObjectPropertyBase* ObjProp = CastField<FObjectPropertyBase>(Prop))
            {
                if (UObject* Obj = ObjProp->GetObjectPropertyValue(ValuePtr))
                    if (UObject* Mapped = MapEnvParam(Obj))
                        ObjProp->SetObjectPropertyValue(ValuePtr, Mapped);
            }
            else if (const FArrayProperty* ArrayProp = CastField<FArrayProperty>(Prop))
            {
                FScriptArrayHelper Helper(ArrayProp, ValuePtr);
                for (int32 Index = 0; Index < Helper.Num(); ++Index)
                {
                    void* Elem = Helper.GetRawPtr(Index);
                    if (const FSoftObjectProperty* InnerSoft = CastField<FSoftObjectProperty>(ArrayProp->Inner))
                    {
                        const FSoftObjectPtr& Ptr = InnerSoft->GetPropertyValue(Elem);
                        if (!Ptr.IsNull())
                        {
                            if (UObject* Loaded = Ptr.LoadSynchronous())
                                if (UObject* Mapped = MapEnvParam(Loaded))
                                    InnerSoft->SetPropertyValue(Elem, FSoftObjectPtr(Mapped));
                        }
                    }
                    else if (const FObjectPropertyBase* InnerObj = CastField<FObjectPropertyBase>(ArrayProp->Inner))
                    {
                        if (UObject* Obj = InnerObj->GetObjectPropertyValue(Elem))
                            if (UObject* Mapped = MapEnvParam(Obj))
                                InnerObj->SetObjectPropertyValue(Elem, Mapped);
                    }
                    else if (const FStructProperty* InnerStruct = CastField<FStructProperty>(ArrayProp->Inner))
                    {
                        RewireStructEnvParamRefs(InnerStruct->Struct, Elem, MapEnvParam, Depth + 1);
                    }
                }
            }
            else if (const FStructProperty* StructProp = CastField<FStructProperty>(Prop))
            {
                RewireStructEnvParamRefs(StructProp->Struct, ValuePtr, MapEnvParam, Depth + 1);
            }
        }
    }
}

bool HasValidBakedReflectionData(const ULevel* Level, const UReflectionCaptureComponent* Capture)
{
    if (!Level || !Capture || !Capture->MapBuildDataId.IsValid())
        return false;
    auto CheckRegistry = [&](UMapBuildDataRegistry* Registry) -> bool
    {
        if (!Registry)
            return false;
        FReflectionCaptureMapBuildData* Data = Registry->GetReflectionCaptureBuildData(Capture->MapBuildDataId);
        if (!Data)
            return false;
        if (Data->CubemapSize <= 0)
            return false;
        return Data->FullHDRCapturedData.Num() > 0 || Data->EncodedCaptureData != nullptr;
    };
    if (CheckRegistry(Level->MapBuildData))
        return true;
    if (Level->OwningWorld)
    {
        if (ULevel* Scenario = Level->OwningWorld->GetActiveLightingScenario())
            if (CheckRegistry(Scenario->MapBuildData))
                return true;
    }
    return false;
}

FString ResolveDefaultEnvFolder(AActor* EnvController, const FString& SceneLeaf)
{
    FString Root, Error;
    const FString SubDir = SanitizeLeafName(SceneLeaf, TEXT("CustomEnv"));
    if (P4KadanActiveCreatorRoot(Root, Error) && P4IsContentPackage(Root))
        return Root + TEXT("/Environment/") + SubDir;
    if (EnvController)
    {
        if (ULevel* Level = EnvController->GetLevel())
        {
            const FString LevelPath = FPackageName::GetLongPackagePath(Level->GetOutermost()->GetName());
            if (P4IsContentPackage(LevelPath) && !LevelPath.StartsWith(TEXT("/Game/Carrot4"), ESearchCase::IgnoreCase))
                return LevelPath + TEXT("/Environment/") + SubDir;
        }
    }
    return TEXT("/Game/Environment/") + SubDir;
}
} // namespace

UP4EnvParamSceneFactory::UP4EnvParamSceneFactory()
{
    bCreateNew = true;
    bEditAfterNew = true;
    SupportedClass = ResolveSupportedClass();
}

UClass* UP4EnvParamSceneFactory::ResolveSupportedClass()
{
    UClass* SceneClass = FindObject<UClass>(nullptr, EnvParamSceneClassPath);
    SupportedClass = SceneClass && !SceneClass->HasAnyClassFlags(CLASS_Abstract) ? SceneClass : nullptr;
    return SupportedClass;
}

FText UP4EnvParamSceneFactory::GetDisplayName() const
{
    return FText::FromString(TEXT("Pikmin 4 Environment Scene"));
}

uint32 UP4EnvParamSceneFactory::GetMenuCategories() const
{
    return EAssetTypeCategories::Misc;
}

UObject* UP4EnvParamSceneFactory::FactoryCreateNew(
    UClass* Class, UObject* Parent, FName Name, EObjectFlags Flags, UObject*, FFeedbackContext*)
{
    UClass* Target = Class ? Class : ResolveSupportedClass();
    if (!IsInGameThread() || !Target || !Parent || !P4IsEnvParamAssetClass(Target) ||
        Target->HasAnyClassFlags(CLASS_Abstract))
        return nullptr;
    return NewObject<UObject>(Parent, Target, Name, Flags | RF_Transactional);
}

bool P4IsEnvParamAssetClass(const UClass* Class)
{
    if (!Class || !Class->IsChildOf(UDataAsset::StaticClass()))
        return false;
    for (const UClass* Cur = Class; Cur; Cur = Cur->GetSuperClass())
    {
        if (Cur->GetOutermost()->GetName() == TEXT(P4_GAME_SCRIPT_PACKAGE) &&
            Cur->GetName().StartsWith(TEXT("EnvParam")))
            return true;
    }
    return false;
}

bool P4IsEnvParamAsset(const UObject* Asset)
{
    return IsValid(Asset) && P4IsEnvParamAssetClass(Asset->GetClass());
}

FString P4UnbakedReflectionCaptureIssue(UWorld* World)
{
    if (!IsInGameThread() || !IsValid(World) || !World->PersistentLevel)
        return FString();
    ULevel* Level = World->PersistentLevel;
    const FString LevelName = FPackageName::GetShortName(World->GetOutermost()->GetName());
    for (AActor* Actor : Level->Actors)
    {
        if (!IsValid(Actor) || Actor->IsPendingKill())
            continue;
        TInlineComponentArray<UReflectionCaptureComponent*> Captures(Actor);
        for (const UReflectionCaptureComponent* Capture : Captures)
        {
            if (!IsValid(Capture) || Capture->IsPendingKill())
                continue;
            if (!HasValidBakedReflectionData(Level, Capture))
            {
                return FString::Printf(
                    TEXT("%s in %s has unbaked reflection capture data, which causes white exposure blowup in-game. "
                         "Run Build > Build Reflection Captures and save the level, or remove the capture."),
                    *Actor->GetActorLabel(), *LevelName);
            }
        }
    }
    return FString();
}

void P4GatherEnvParamReferences(UObject* Root, TArray<UObject*>& OutReferenced)
{
    if (!IsValid(Root))
        return;
    const UClass* ControllerClass = FindObject<UClass>(nullptr, EnvControllerClassPath);
    const bool IsController = ControllerClass && Root->IsA(ControllerClass);
    if (!IsController && !P4IsEnvParamAsset(Root))
        return;
    if (IsController)
    {
        for (const TCHAR* Slot : {TEXT("EnvParamSceneDay"), TEXT("EnvParamSceneNight")})
            if (const FObjectPropertyBase* Prop = FindFProperty<FObjectPropertyBase>(Root->GetClass(), Slot))
                if (UObject* Scene = Prop->GetObjectPropertyValue_InContainer(Root))
                    OutReferenced.Add(Scene);
        if (const FArrayProperty* Special =
                FindFProperty<FArrayProperty>(Root->GetClass(), TEXT("SpecialEnvParamSceneArray")))
        {
            FScriptArrayHelper Helper(Special, Special->ContainerPtrToValuePtr<void>(Root));
            if (const FSoftObjectProperty* InnerSoft = CastField<FSoftObjectProperty>(Special->Inner))
                for (int32 Index = 0; Index < Helper.Num(); ++Index)
                {
                    const FSoftObjectPtr& Ptr = InnerSoft->GetPropertyValue(Helper.GetRawPtr(Index));
                    if (!Ptr.IsNull())
                        if (UObject* Loaded = Ptr.LoadSynchronous())
                            OutReferenced.Add(Loaded);
                }
        }
        return;
    }
    CollectStructObjectRefs(Root->GetClass(), Root, OutReferenced);
}

bool P4DuplicateEnvParamTree(UObject* SourceAsset, const FString& TargetFolder, const FString& RootAssetName,
    UObject*& OutRootCopy, TArray<UObject*>& OutCreatedAssets, FString& Error, bool bSavePackages)
{
    OutRootCopy = nullptr;
    OutCreatedAssets.Reset();
    Error.Reset();
    if (!IsInGameThread())
    {
        Error = TEXT("Duplicating environment assets requires the editor thread.");
        return false;
    }
    if (!P4IsEnvParamAsset(SourceAsset))
    {
        Error = TEXT("Select a valid EnvParam asset to copy.");
        return false;
    }
    FString Folder = TargetFolder;
    while (Folder.EndsWith(TEXT("/")))
        Folder.LeftChopInline(1);
    if (!P4IsContentPackage(Folder))
    {
        Error = TEXT("Target folder must be under /Game (got ") + TargetFolder + TEXT(").");
        return false;
    }

    TMap<UObject*, UObject*> Cloned;
    TSet<FString> ReservedPackages;
    TArray<UObject*> Order;

    TFunction<UObject*(UObject*, const FString&)> CloneNode = [&](UObject* Source, const FString& PreferredName) -> UObject*
    {
        if (!P4IsEnvParamAsset(Source))
            return nullptr;
        if (UObject** Existing = Cloned.Find(Source))
            return *Existing;
        const FString Leaf = PreferredName.IsEmpty() ? Source->GetName() : PreferredName;
        const FString PackagePath = UniquePackagePath(Folder, Leaf, ReservedPackages);
        const FString ObjectName = FPackageName::GetLongPackageAssetName(PackagePath);
        UPackage* NewPackage = CreatePackage(*PackagePath);
        if (!NewPackage)
        {
            Error = TEXT("Could not create package ") + PackagePath + TEXT(".");
            return nullptr;
        }
        UObject* Copy = StaticDuplicateObject(
            Source, NewPackage, *ObjectName, RF_Public | RF_Standalone | RF_Transactional);
        if (!Copy)
        {
            Error = TEXT("Could not duplicate ") + Source->GetPathName() + TEXT(".");
            return nullptr;
        }
        StripGameProvenance(Copy);
        Cloned.Add(Source, Copy);
        Order.Add(Copy);

        // Recursively clone and rewire any child EnvParam* references on this copy.
        RewireStructEnvParamRefs(Copy->GetClass(), Copy, [&](UObject* Child) -> UObject*
        {
            if (!P4IsEnvParamAsset(Child))
                return nullptr;
            return CloneNode(Child, FString());
        });

        Copy->MarkPackageDirty();
        FAssetRegistryModule::AssetCreated(Copy);
        return Copy;
    };

    const FString RootName = RootAssetName.IsEmpty() ? SourceAsset->GetName() + TEXT("_Copy") : RootAssetName;
    UObject* RootCopy = CloneNode(SourceAsset, RootName);
    if (!RootCopy || !Error.IsEmpty())
        return false;

    if (bSavePackages)
    {
        // Save leaves before root so every reference resolves on disk.
        for (int32 Index = Order.Num() - 1; Index >= 0; --Index)
        {
            UObject* Asset = Order[Index];
            if (!SaveCreatedPackage(Asset->GetOutermost(), Asset, Error))
                return false;
        }
    }

    OutRootCopy = RootCopy;
    OutCreatedAssets = MoveTemp(Order);
    return true;
}

bool P4CreateBlankEnvParamScene(const FString& TargetFolder, const FString& RootAssetName, UObject*& OutScene,
    FString& Error, bool bSavePackages)
{
    OutScene = nullptr;
    Error.Reset();
    if (!IsInGameThread())
    {
        Error = TEXT("Creating an environment scene requires the editor thread.");
        return false;
    }
    UClass* SceneClass = FindObject<UClass>(nullptr, EnvParamSceneClassPath);
    if (!SceneClass || SceneClass->HasAnyClassFlags(CLASS_Abstract))
    {
        Error = TEXT("EnvParamScene class is not loaded. Enable P4Stubs first.");
        return false;
    }
    FString Folder = TargetFolder;
    while (Folder.EndsWith(TEXT("/")))
        Folder.LeftChopInline(1);
    if (!P4IsContentPackage(Folder))
    {
        Error = TEXT("Target folder must be under /Game.");
        return false;
    }
    TSet<FString> Reserved;
    const FString PackagePath = UniquePackagePath(Folder, RootAssetName.IsEmpty() ? TEXT("EnvParamScene_Custom") : RootAssetName, Reserved);
    const FString ObjectName = FPackageName::GetLongPackageAssetName(PackagePath);
    UPackage* NewPackage = CreatePackage(*PackagePath);
    UObject* Scene = NewPackage ? NewObject<UObject>(NewPackage, SceneClass, *ObjectName, RF_Public | RF_Standalone | RF_Transactional) : nullptr;
    if (!Scene)
    {
        Error = TEXT("Could not create EnvParamScene at ") + PackagePath + TEXT(".");
        return false;
    }
    Scene->MarkPackageDirty();
    FAssetRegistryModule::AssetCreated(Scene);
    if (bSavePackages && !SaveCreatedPackage(NewPackage, Scene, Error))
        return false;
    OutScene = Scene;
    return true;
}

bool P4MakeControllerEnvironmentEditable(AActor* EnvController, bool bNight, const FString& TargetFolderOverride,
    UObject*& OutScene, TArray<UObject*>& OutCreatedAssets, FString& Error, bool bSavePackages)
{
    OutScene = nullptr;
    OutCreatedAssets.Reset();
    Error.Reset();
    if (!IsInGameThread() || !IsValid(EnvController))
    {
        Error = TEXT("Select a valid BP_EnvController actor.");
        return false;
    }
    const TCHAR* SlotName = bNight ? TEXT("EnvParamSceneNight") : TEXT("EnvParamSceneDay");
    FObjectPropertyBase* SlotProp = FindFProperty<FObjectPropertyBase>(EnvController->GetClass(), SlotName);
    if (!SlotProp)
    {
        Error = FString::Printf(TEXT("%s has no %s property."), *EnvController->GetClass()->GetName(), SlotName);
        return false;
    }
    UObject* Source = SlotProp->GetObjectPropertyValue_InContainer(EnvController);
    if (!Source && bNight)
    {
        // When Night scene is empty, fall back to cloning Day scene as a starting point if available.
        if (FObjectPropertyBase* DayProp = FindFProperty<FObjectPropertyBase>(EnvController->GetClass(), TEXT("EnvParamSceneDay")))
            Source = DayProp->GetObjectPropertyValue_InContainer(EnvController);
    }

    const FString LevelLeaf = EnvController->GetLevel()
        ? FPackageName::GetShortName(EnvController->GetLevel()->GetOutermost()->GetName())
        : TEXT("Level");
    const FString BaseName = Source
        ? (Source->GetName() + (bNight ? TEXT("_Night") : TEXT("_Custom")))
        : (LevelLeaf + (bNight ? TEXT("_EnvNight") : TEXT("_EnvDay")));
    const FString Folder = !TargetFolderOverride.IsEmpty()
        ? TargetFolderOverride
        : ResolveDefaultEnvFolder(EnvController, BaseName);

    if (Source)
    {
        if (!P4DuplicateEnvParamTree(Source, Folder, BaseName, OutScene, OutCreatedAssets, Error, bSavePackages))
            return false;
    }
    else
    {
        if (!P4CreateBlankEnvParamScene(Folder, BaseName, OutScene, Error, bSavePackages))
            return false;
        OutCreatedAssets.Add(OutScene);
    }

    {
        FScopedTransaction Transaction(FText::FromString(
            bNight ? TEXT("Make Night Environment Editable") : TEXT("Make Day Environment Editable")));
        EnvController->Modify();
        EnvController->PreEditChange(SlotProp);
        SlotProp->SetObjectPropertyValue_InContainer(EnvController, OutScene);
        FPropertyChangedEvent Event(SlotProp, EPropertyChangeType::ValueSet);
        EnvController->PostEditChangeProperty(Event);
    }

    if (UWorld* World = EnvController->GetWorld())
        P4RefreshNativeEnvironmentPreviews(World);
    return true;
}

bool P4CopyStockEnvParamSections(UObject* SceneAsset, const FString& TargetFolderOverride,
    TArray<UObject*>& OutCreatedAssets, FString& Error, bool bSavePackages)
{
    OutCreatedAssets.Reset();
    Error.Reset();
    if (!IsInGameThread() || !P4IsEnvParamAsset(SceneAsset))
    {
        Error = TEXT("Select a valid custom EnvParamScene asset.");
        return false;
    }
    if (IsStockGameAsset(SceneAsset))
    {
        Error = TEXT("Cannot modify a stock game EnvParamScene in-place. Make an editable copy first.");
        return false;
    }
    FString Folder = !TargetFolderOverride.IsEmpty()
        ? TargetFolderOverride
        : FPackageName::GetLongPackagePath(SceneAsset->GetOutermost()->GetName());
    while (Folder.EndsWith(TEXT("/")))
        Folder.LeftChopInline(1);

    TMap<UObject*, UObject*> Cloned;
    TSet<FString> Reserved;
    TArray<UObject*> Created;
    TSet<UObject*> Visited;
    TArray<UObject*> RewiredNodes;

    TFunction<void(UObject*)> WalkAndReplace = [&](UObject* Node)
    {
        if (!P4IsEnvParamAsset(Node) || Visited.Contains(Node))
            return;
        Visited.Add(Node);
        bool NodeModified = false;
        RewireStructEnvParamRefs(Node->GetClass(), Node, [&](UObject* Child) -> UObject*
        {
            if (!P4IsEnvParamAsset(Child))
                return nullptr;
            if (IsStockGameAsset(Child))
            {
                if (!NodeModified)
                {
                    Node->Modify();
                    NodeModified = true;
                    RewiredNodes.AddUnique(Node);
                }
                if (UObject** Existing = Cloned.Find(Child))
                    return *Existing;
                UObject* RootCopy = nullptr;
                TArray<UObject*> SubCreated;
                FString SubError;
                if (!P4DuplicateEnvParamTree(Child, Folder, Child->GetName(), RootCopy, SubCreated, SubError, bSavePackages))
                {
                    if (Error.IsEmpty())
                        Error = SubError;
                    return nullptr;
                }
                Cloned.Add(Child, RootCopy);
                Created.Append(SubCreated);
                return RootCopy;
            }
            WalkAndReplace(Child);
            return nullptr;
        });
    };

    {
        FScopedTransaction Transaction(FText::FromString(TEXT("Copy Stock Environment Sections")));
        WalkAndReplace(SceneAsset);
        if (!Error.IsEmpty())
            return false;
        for (UObject* Node : RewiredNodes)
            Node->MarkPackageDirty();
    }

    if (bSavePackages && RewiredNodes.Num() > 0)
    {
        for (UObject* Node : RewiredNodes)
            if (!SaveCreatedPackage(Node->GetOutermost(), Node, Error))
                return false;
    }
    OutCreatedAssets = MoveTemp(Created);
    return true;
}

int32 P4CountStockEnvParamSections(UObject* SceneAsset)
{
    if (!P4IsEnvParamAsset(SceneAsset))
        return 0;
    TSet<UObject*> Visited;
    TSet<FString> StockPackages;
    TFunction<void(UObject*)> Walk = [&](UObject* Node)
    {
        if (!P4IsEnvParamAsset(Node) || Visited.Contains(Node))
            return;
        Visited.Add(Node);
        TArray<UObject*> Refs;
        TArray<FString> UnloadedSoftPackages;
        CollectStructObjectRefs(Node->GetClass(), Node, Refs, 0, false, &UnloadedSoftPackages);
        for (const FString& Pkg : UnloadedSoftPackages)
            if (Pkg.StartsWith(TEXT(P4_GAME_ASSET_ROOT "/"), ESearchCase::IgnoreCase))
                StockPackages.Add(Pkg.ToLower());
        for (UObject* Ref : Refs)
        {
            if (!P4IsEnvParamAsset(Ref))
                continue;
            if (IsStockGameAsset(Ref))
                StockPackages.Add(Ref->GetOutermost()->GetName().ToLower());
            Walk(Ref);
        }
    };
    Walk(SceneAsset);
    return StockPackages.Num();
}

bool UP4EnvParamLibrary::MakeControllerEnvironmentEditable(AActor* EnvController, bool bNight,
    const FString& TargetFolderOverride, UObject*& OutScene, TArray<UObject*>& OutCreatedAssets, FString& Error,
    bool bSavePackages)
{
    return P4MakeControllerEnvironmentEditable(
        EnvController, bNight, TargetFolderOverride, OutScene, OutCreatedAssets, Error, bSavePackages);
}

FString UP4EnvParamLibrary::UnbakedReflectionCaptureIssue(UWorld* World)
{
    return P4UnbakedReflectionCaptureIssue(World);
}

bool UP4EnvParamLibrary::BakeLightingAndReflections(FString& Error)
{
    Error.Reset();
    if (!IsInGameThread() || !GEditor)
    {
        Error = TEXT("Lighting bake requires the editor game thread.");
        return false;
    }
    UWorld* World = GEditor->GetEditorWorldContext().World();
    if (!World)
    {
        Error = TEXT("No active editor world to bake.");
        return false;
    }
    // Lightmass and reflection capture updates can mark referenced game materials dirty in memory even when their
    // contents did not change. Keep only the open world's own levels and MapBuildData dirty so the creator saves the
    // new bake without dirtying untouched game packages.
    TSet<UPackage*> WorldPackages;
    WorldPackages.Add(World->GetOutermost());
    for (ULevel* Level : World->GetLevels())
    {
        if (!IsValid(Level))
            continue;
        WorldPackages.Add(Level->GetOutermost());
        if (IsValid(Level->MapBuildData))
            WorldPackages.Add(Level->MapBuildData->GetOutermost());
    }
    TArray<TWeakObjectPtr<UPackage>> CleanNonWorldPackages;
    for (TObjectIterator<UPackage> It; It; ++It)
    {
        if (!It->IsDirty() && !WorldPackages.Contains(*It))
            CleanNonWorldPackages.Add(*It);
    }
    ON_SCOPE_EXIT
    {
        for (const TWeakObjectPtr<UPackage>& Pkg : CleanNonWorldPackages)
        {
            if (!Pkg.IsValid() || !Pkg->IsDirty())
                continue;
            // Re-check MapBuildData packages that may have been created during the bake.
            bool BelongsToWorld = WorldPackages.Contains(Pkg.Get());
            if (!BelongsToWorld && IsValid(World))
            {
                for (ULevel* Level : World->GetLevels())
                {
                    if (IsValid(Level) && IsValid(Level->MapBuildData) &&
                        Level->MapBuildData->GetOutermost() == Pkg.Get())
                    {
                        BelongsToWorld = true;
                        break;
                    }
                }
            }
            if (!BelongsToWorld)
                Pkg->SetDirtyFlag(false);
        }
    };
    FLightmassWorldInfoSettings LightmassSettings;
    FString FromSection;
    P4GameLightmassSettings(World, LightmassSettings, FromSection);
    if (AWorldSettings* WS = World->GetWorldSettings())
        WS->LightmassSettings = LightmassSettings;
    FLightingBuildOptions Options;
    Options.QualityLevel = Quality_Preview;
    if (!P4RunLightingBuild(Options, Error))
        return false;
    UReflectionCaptureComponent::UpdateReflectionCaptureContents(World, TEXT("P4BakeLightingAndReflections"));
    FlushRenderingCommands();
    return true;
}
