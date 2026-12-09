#include "P4PlaceActors.h"
#include "P4GameNames.h"
#include "P4EditorExposure.h"
#include "P4PlaceActorDiscovery.h"
#include "P4KadanEditor.h"
#include "P4KadanReadOnly.h"
#include "P4OriginalLevelImport.h"
#include "P4OriginalRecord.h"
#include "P4OriginalBuiltLighting.h"
#include "P4OriginalComponentReferences.h"
#include "P4CollisionHelperDisplay.h"
#include "Engine/World.h"
#include "NavigationSystem.h"
#include "P4AuthoringRows.h"
#include "ActorFactories/ActorFactoryBlueprint.h"
#include "ActorFactories/ActorFactoryClass.h"
#include "Engine/Blueprint.h"
#include "AssetRegistryModule.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/CoreDelegates.h"
#include "Misc/ITransaction.h"
#include "Misc/PackageName.h"
#include "UObject/MetaData.h"
#include "UObject/UObjectIterator.h"
#include "P4NativeHash.h"
#include "P4TextureProperties.h"
#include "P4SkinnedContent.h"
#include "P4MeshSourceReconstruction.h"
#include "P4MaterialCollectionSource.h"
#include "P4EngineDeclarations.h"
#include "P4RecoveredParticleSystem.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/CoreRedirects.h"
#include "P4KadanTestSeams.h"
#include "P4GameFunctionStandIns.h"
#include "P4SwitchShaderCompiler.h"
#include "P4MaterialGameSettings.h"
#include "P4SceneTeardown.h"
#include "P4OriginalActorAttachments.h"
#include "P4OriginalLandscapePreview.h"
#include "P4NativeConstructionPreview.h"
#include "P4GateWallPreview.h"
#include "P4GameOptionsDetails.h"
#include "P4CollisionDetails.h"
#include "P4EnvControllerDetails.h"
#include "P4NewCaveDetails.h"
#include "P4WorldSettingsDetails.h"
#include "P4GameplayVisualizers.h"
#include "P4BuildObjectPreview.h"
#include "P4LevelExport.h"
#include "P4OriginalNavigationMesh.h"

void P4RegisterStreamingUndoCallbacks();
void P4UnregisterStreamingUndoCallbacks();

IMPLEMENT_MODULE(FKadanModule, Kadan);

bool P4VisitLoadedActorBlueprintParent(const FString& ParentExportText, TFunctionRef<void()> Load)
{
    const FString Path = FPackageName::ExportTextPathToObjectPath(ParentExportText);
    UClass* Parent = FindObject<UClass>(nullptr, *Path);
    if (!Parent || !Parent->IsChildOf(AActor::StaticClass()))
        return false;
    // Abstract native parents may have placeable Blueprint children. Their actual
    // generated class is checked later; discovery never constructs a parent CDO.
    Load();
    return true;
}

namespace
{
const FName Categories[] = {"P4Treasures", "P4Enemies", "P4Gameplay", "P4LevelAudio"};
const TCHAR* Labels[] = {
    TEXT("Pikmin 4 Treasures"), TEXT("Pikmin 4 Enemies"), TEXT("Pikmin 4 Gameplay"), TEXT("Pikmin 4 Level & Audio")};

bool IsLevelUtilityActor(UClass* Class)
{
    bool bIsGameActor = false;
    bool bIsUtility = false;
    for (UClass* Parent = Class; Parent; Parent = Parent->GetSuperClass())
        if (Parent->GetOutermost()->GetName() == TEXT(P4_GAME_SCRIPT_PACKAGE))
        {
            const FString Name = Parent->GetName();
            if (Name == TEXT("GActor"))
                bIsGameActor = true;
            if (Name == TEXT("WATERBOX") || Name == TEXT("CakMusicPlayerActor") ||
                Name == TEXT("CakAmbientSoundActor") || Name == TEXT("EnvController") ||
                Name == TEXT("CarrotSkySphere") || Name == TEXT("CarrotGameRule"))
                bIsUtility = true;
        }
    if (!bIsUtility)
        return false;
    // GActor-derived utility actors (WATERBOX, CakAmbientSoundActor, CakMusicPlayerActor) must be placed from
    // their Blueprints, not raw C++ classes (export refuses raw GActor C++ classes in P4PlacementIssue).
    if (bIsGameActor && !Class->ClassGeneratedBy)
        return false;
    return true;
}

bool RecoveredActor(UClass* Class)
{
    if (!Class || !Class->IsChildOf(AActor::StaticClass()) ||
        Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists | CLASS_NotPlaceable) ||
        FKismetEditorUtilities::IsClassABlueprintSkeleton(Class))
        return false;
    if (IsLevelUtilityActor(Class))
        return true;
    // Membership follows the original ancestry, including user-authored Blueprint children.
    for (UClass* Parent = Class; Parent; Parent = Parent->GetSuperClass())
        if (Parent->GetOutermost()->GetName() == TEXT(P4_GAME_SCRIPT_PACKAGE) &&
            (Parent->GetName() == TEXT("GActor") || Parent->GetName() == TEXT("GenBase")))
            return true;
    return false;
}

FName CategoryFor(UClass* Class)
{
    if (IsLevelUtilityActor(Class))
        return Categories[3];
    for (UClass* Parent = Class; Parent; Parent = Parent->GetSuperClass())
    {
        if (Parent->GetPathName() == TEXT(P4_GAME_SCRIPT_PACKAGE ".OtakaraUniActor") ||
            Parent->GetPathName().Contains(TEXT("/Otakara/")))
            return Categories[0];
        if (Parent->GetPathName().Contains(TEXT("/Teki/")))
            return Categories[1];
    }
    // Original treasure/enemy Blueprint paths carry Otakara/Teki folders.
    return Categories[2];
}
} //namespace

void FKadanModule::StartupModule()
{
    // Assets saved with the plugin's old script package load through the plugin's
    // Config/DefaultKadan.ini redirect, which Unreal reads before any module starts.
    P4RegisterEngineDeclarations();
    // Before any world Kadan makes can be collected: see P4SceneTeardown.h.
    P4StartSceneTeardownGuard();
    P4StartGameBuiltLightingGuard();
    P4StartOriginalActorAttachments();
    // The game classes (P4Stubs) load before this module; their animation stand-ins are in place before
    // any map opens.
    P4StartGameFunctionStandIns();
    P4RegisterSwitchShaderCompiler();
    P4RegisterMaterialGameSettings();
    P4RegisterGameOptionsDetails();
    P4RegisterCollisionDetails();
    P4RegisterEnvControllerDetails();
    P4RegisterNewCaveDetails();
    P4RegisterWorldSettingsDetails();
#if P4_KADAN_TEST_SEAMS
    P4RegisterKadanTestSeams();
#endif
    P4RegisterStreamingUndoCallbacks();
    P4NameGameTextureGroups();
    P4StartMeshSourceReconstruction();
    P4StartMaterialCollectionReadiness();
    OriginalAssetLoadedHandle = FCoreUObjectDelegates::OnAssetLoaded.AddLambda(
        [](UObject* Asset)
        {
            P4RestoreSkinnedSource(Asset);
            UParticleSystem* Particle = Cast<UParticleSystem>(Asset);
            if (Particle && Particle->GetClass() == P4RecoveredParticleSystemClass())
            {
                int32 Restored = 0;
                FString Error;
                if (!P4RestoreOriginalParticleCutouts(Particle, Restored, Error))
                    UE_LOG(LogTemp, Warning, TEXT("Original particle native source could not be restored for %s: %s"),
                        *Particle->GetPathName(), *Error);
            }
        });
    EngineInitHandle = FCoreDelegates::OnPostEngineInit.AddRaw(this, &FKadanModule::AfterEngineInit);
    if (GEditor)
        AfterEngineInit();
}

namespace
{
int32 PlaceActorRefreshSuspendDepth = 0;
bool bPlaceActorRefreshDeferred = false;
FKadanModule* ActiveKadanModule = nullptr;
} // namespace

FP4SuspendPlaceActorRefresh::FP4SuspendPlaceActorRefresh()
{
    if (IsInGameThread())
        ++PlaceActorRefreshSuspendDepth;
}

FP4SuspendPlaceActorRefresh::~FP4SuspendPlaceActorRefresh()
{
    if (!IsInGameThread() || PlaceActorRefreshSuspendDepth <= 0)
        return;
    if (--PlaceActorRefreshSuspendDepth == 0 && bPlaceActorRefreshDeferred)
    {
        bPlaceActorRefreshDeferred = false;
        if (ActiveKadanModule)
            ActiveKadanModule->Refresh(false);
    }
}

void FKadanModule::AfterEngineInit()
{
    if (!GEditor)
        return;
    ActiveKadanModule = this;
    P4StartEditorExposure();
    P4StartOriginalComponentReferences();
    P4Kadan::InitializeMutationGuards();
    P4RegisterKadanEditor();
    P4RegisterGameplayVisualizers();
    UP4AuthoringTools::EnableOriginalAssetDetails();
    if (GEngine && !ActorAddedHandle.IsValid())
        ActorAddedHandle = GEngine->OnLevelActorAdded().AddLambda(
            [](AActor* Actor)
            {
                // Reconstruction spawns into inactive worlds and must keep the source's
                // component structure, including actors whose source has no root.
                // Deferred spawns (ChildActorComponent and Blueprint compile reinstancing)
                // announce OnLevelActorAdded before ExecuteConstruction runs the SCS.
                // Installing a Movable DefaultSceneRoot here makes UE skip an SCS
                // DefaultSceneRoot tree or refuse to attach a Static SCS root (leaving it
                // at 0,0,0 while the actor's root stays at the original transform).
                if (!Actor || Actor->IsChildActor() || Actor->HasDeferredComponentRegistration() || !Actor->GetWorld() ||
                    Actor->GetWorld()->WorldType != EWorldType::Editor || !RecoveredActor(Actor->GetClass()) ||
                    !Actor->GetClass()->FindPropertyByName(TEXT("GenerateInfo")))
                    return;
                // Supply only the ordinary editor transform root when the recovered
                // constructor has no root; export uses the original generator row.
                UP4AuthoringTools::EnsureActorRoot(Actor);
            });
    if (!BlueprintHandle.IsValid())
        BlueprintHandle = GEditor->OnBlueprintCompiled().AddLambda(
            [this]()
            {
                if (PlaceActorRefreshSuspendDepth > 0)
                {
                    bPlaceActorRefreshDeferred = true;
                    return;
                }
                Refresh();
            });
    P4StartOriginalLandscapeColorPreviews();
    P4StartGateWallPreviews();
    P4StartBuildObjectPreviews();
    if (!LayersHandle.IsValid())
        LayersHandle = FWorldDelegates::OnPreWorldInitialization.AddLambda(
            [](UWorld* World, const UWorld::InitializationValues) { P4ShowOriginalLayersForOpen(World); });
    if (!MapHandle.IsValid())
        MapHandle = FEditorDelegates::OnMapOpened.AddLambda(
            [this](const FString&, bool)
            {
                P4RestoreOriginalLandscapeColorPreviews();
                UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
                FP4OriginalRecord Record;
                FString Error;
                if (World && P4ReadOriginalRecord(World, Record, Error) && Record.Kind == TEXT("level"))
                {
                    TSet<FName> Expected;
                    // Shows the imported common and day sublevels and hides the night and hero ones.
                    // Only the editor visibility of the original streaming levels changes.
                    if (!P4ActivateOriginalMapEditorLayers(World, TEXT("day"), Expected, Error))
                        UE_LOG(
                            LogTemp, Warning, TEXT("Kadan could not show the original map's day layers: %s"), *Error);
                    P4HideOriginalCollisionHelpers(World);
                    P4RestoreOriginalActorAttachments(World);
                    P4ApplyOriginalLandscapeColorPreviews(World);
                    // Stock game maps ship with the game's own navigation unless exported with rebuilt nav;
                    // NoUpdateInEditor stops UE's automatic background nav rebuild from dirtying freshly opened maps
                    // while still allowing explicit Build() calls (export, Set up level, Build Paths).
                    if (UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World))
                    {
                        NavSys->CancelBuild();
                        NavSys->AddNavigationBuildLock(ENavigationBuildLock::NoUpdateInEditor);
                    }
                    // Clear open-time dirty marks caused by UE spawning editor-only nav actors or dropping
                    // unshipped dev sublevels during load.
                    for (ULevel* Level : World->GetLevels())
                        if (Level && Level->GetOutermost())
                            Level->GetOutermost()->SetDirtyFlag(false);
                }
                P4ApplyNativeConstructionPreviews(World);
                Refresh();
            });
    // A sublevel shown later gets the game classes' construction steps too.
    if (!LevelAddedHandle.IsValid())
        LevelAddedHandle = FWorldDelegates::LevelAddedToWorld.AddLambda(
            [](ULevel*, UWorld* World)
            {
                if (World && World->WorldType == EWorldType::Editor)
                    P4ApplyNativeConstructionPreviews(World);
            });
    // A controller shows its environment as soon as it is given another one, by an edit or by an undo, and an
    // environment of the creator's own shows a change of its values. The game's controller applies its environment in
    // its own code, which the editor's declaration of it doesn't have, so Kadan's preview stands in.
    const auto Environment = [](UObject* Object)
    {
        if (!GEditor || !P4IsNativeEnvironmentSource(Object))
            return;
        const AActor* Actor = Cast<AActor>(Object);
        int32 Applied = 0;
        for (TObjectIterator<UWorld> It; It; ++It)
            if ((It->WorldType == EWorldType::Editor || It->WorldType == EWorldType::EditorPreview) &&
                It->bIsWorldInitialized && !It->bIsTearingDown && (!Actor || Actor->GetWorld() == *It))
                Applied += P4RefreshNativeEnvironmentPreviews(*It);
        if (Applied)
            GEditor->RedrawLevelEditingViewports();
    };
    if (!EnvironmentChangedHandle.IsValid())
        EnvironmentChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddLambda(
            [Environment](UObject* Object, FPropertyChangedEvent& Event)
            {
                // A value still being dragged is not applied: each step would capture the sky again.
                if (Event.ChangeType != EPropertyChangeType::Interactive)
                    Environment(Object);
            });
    if (!EnvironmentUndoneHandle.IsValid())
        EnvironmentUndoneHandle = FCoreUObjectDelegates::OnObjectTransacted.AddLambda(
            [Environment](UObject* Object, const FTransactionObjectEvent& Event)
            {
                if (Event.GetEventType() == ETransactionObjectEventType::UndoRedo)
                    Environment(Object);
            });
    // A save writes the map's own values, not the previews, and every navigation tile the map's meshes hold.
    if (!PreSaveHandle.IsValid())
        PreSaveHandle = FEditorDelegates::PreSaveWorld.AddLambda(
            [](uint32, UWorld* World)
            {
                // A level that lent the game's built lighting to the editor's last save has it again for this one.
                P4ReturnGameBuiltLighting();
                P4SetNativePreviewsSuspended(true);
                P4GiveNavigationBoundsForSave(World, true);
            });
    if (!PostSaveHandle.IsValid())
        PostSaveHandle = FEditorDelegates::PostSaveWorld.AddLambda(
            [](uint32 SaveFlags, UWorld* World, bool Saved)
            {
                P4GiveNavigationBoundsForSave(World, false);
                P4SetNativePreviewsSuspended(false);
                // Last, once the previews are back: Unreal saves the level's built lighting right after this.
                P4KeepGameBuiltLightingOutOfSave(SaveFlags, World, Saved);
            });
    // Startup lists loaded actor classes. The explicit refresh discovers saved Blueprints
    // after the editor is ready rather than loading their entire dependency closures here.
    Refresh(false);
}

int32 FKadanModule::Refresh(bool bLoadAssets)
{
    if (!GEditor || IsRunningCommandlet() || bRefreshing)
        return Items.Num();
    TGuardValue<bool> Guard(bRefreshing, true);
    auto& Placement = IPlacementModeModule::Get();
    for (const auto& Item : Items)
        Placement.UnregisterPlaceableItem(Item);
    Items.Empty();
    for (int32 Index = 0; Index < static_cast<int32>(UE_ARRAY_COUNT(Categories)); ++Index)
        if (!Placement.GetRegisteredPlacementCategory(Categories[Index]))
            Placement.RegisterPlacementCategory(FPlacementCategoryInfo(
                FText::FromString(Labels[Index]), Categories[Index], Categories[Index].ToString(), 60 + Index));
    // Only editor Blueprints with a recovered native parent are loaded. Cooked game packages
    // aren't used as editor assets, and unrelated project Blueprints stay unloaded.
    if (bLoadAssets)
    {
        TArray<FAssetData> Blueprints;
        FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry")
            .Get()
            .GetAssetsByClass(UBlueprint::StaticClass()->GetFName(), Blueprints, true);
        for (const auto& Data : Blueprints)
        {
            FString Parent;
            if (Data.GetTagValue(FName("NativeParentClass"), Parent) &&
                Parent.Contains(TEXT(P4_GAME_SCRIPT_PACKAGE ".")))
                P4VisitLoadedActorBlueprintParent(Parent, [&Data]() { Data.GetAsset(); });
        }
    }
    for (TObjectIterator<UClass> It; It; ++It)
    {
        UClass* Class = *It;
        if (!RecoveredActor(Class))
            continue;
        UBlueprint* Blueprint = Cast<UBlueprint>(Class->ClassGeneratedBy);
        // Recoverable native types are placeable too; they do not need a wrapper Blueprint.
        if (Class->ClassGeneratedBy && !IsValid(Blueprint))
            continue;
        const UWorld* World = GEditor->GetEditorWorldContext().World();
        const bool OwnPreset = Blueprint &&
            Blueprint->GetOutermost()->GetMetaData()->GetValue(Blueprint, TEXT("P4GeneratorPresetPackage")) ==
                Blueprint->GetOutermost()->GetName();
        const FString SourceLevel = OwnPreset
            ? Blueprint->GetOutermost()->GetMetaData()->GetValue(Blueprint, TEXT("P4SourceLevel"))
            : FString();
        if (!World || (!SourceLevel.IsEmpty() && SourceLevel != World->GetOutermost()->GetName()))
            continue;
        // Compilation notifications can arrive mid-batch. Never force a Blueprint
        // load or CDO construction from those callbacks; explicit refresh may load assets.
        if (!IsLevelUtilityActor(Class) && !Class->FindPropertyByName(TEXT("GenerateInfo")))
            continue;
        const AActor* Default = Cast<AActor>(Class->GetDefaultObject(bLoadAssets && !Blueprint));
        if (!Default)
            continue;
        UObject* Asset = Blueprint ? static_cast<UObject*>(Blueprint) : static_cast<UObject*>(Class);
        const FAssetData Data(Asset);
        UActorFactory* Factory = GEditor->FindActorFactoryByClass(
            Blueprint ? UActorFactoryBlueprint::StaticClass() : UActorFactoryClass::StaticClass());
        FText Error;
        if (!Factory || !Factory->CanCreateActorFrom(Data, Error))
            continue;
        auto Item = MakeShared<FPlaceableItem>(Factory, Data);
        Item->DisplayName = Blueprint ? FText::FromString(Blueprint->GetName()) : Class->GetDisplayNameText();
        const auto ID = Placement.RegisterPlaceableItem(CategoryFor(Class), Item);
        if (ID.IsSet())
            Items.Add(ID.GetValue());
    }
    return Items.Num();
}

void FKadanModule::ShutdownModule()
{
    if (ActiveKadanModule == this)
        ActiveKadanModule = nullptr;
    P4UnregisterSwitchShaderCompiler();
    P4UnregisterMaterialGameSettings();
    P4UnregisterGameOptionsDetails();
    P4UnregisterCollisionDetails();
    P4UnregisterEnvControllerDetails();
    P4UnregisterNewCaveDetails();
    P4UnregisterWorldSettingsDetails();
    P4StopEditorExposure();
    P4StopOriginalComponentReferences();
    P4StopOriginalActorAttachments();
    P4StopOriginalLandscapeColorPreviews();
    P4StopGateWallPreviews();
    P4StopBuildObjectPreviews();
    P4CancelQueuedBuildPreviews();
    P4UnregisterGameplayVisualizers();
    P4UnregisterKadanEditor();
    P4Kadan::ShutdownMutationGuards();
#if P4_KADAN_TEST_SEAMS
    P4UnregisterKadanTestSeams();
#endif
    P4UnregisterStreamingUndoCallbacks();
    P4StopMeshSourceReconstruction();
    P4StopMaterialCollectionReadiness();
    P4StopGameFunctionStandIns();
    P4StopSceneTeardownGuard();
    P4StopGameBuiltLightingGuard();
    FCoreUObjectDelegates::OnAssetLoaded.Remove(OriginalAssetLoadedHandle);
    FCoreDelegates::OnPostEngineInit.Remove(EngineInitHandle);
    if (GEditor && BlueprintHandle.IsValid())
        GEditor->OnBlueprintCompiled().Remove(BlueprintHandle);
    FEditorDelegates::OnMapOpened.Remove(MapHandle);
    FWorldDelegates::OnPreWorldInitialization.Remove(LayersHandle);
    FWorldDelegates::LevelAddedToWorld.Remove(LevelAddedHandle);
    FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(EnvironmentChangedHandle);
    FCoreUObjectDelegates::OnObjectTransacted.Remove(EnvironmentUndoneHandle);
    FEditorDelegates::PreSaveWorld.Remove(PreSaveHandle);
    FEditorDelegates::PostSaveWorld.Remove(PostSaveHandle);
    if (GEngine && ActorAddedHandle.IsValid())
        GEngine->OnLevelActorAdded().Remove(ActorAddedHandle);
    if (IPlacementModeModule::IsAvailable())
    {
        auto& Placement = IPlacementModeModule::Get();
        for (const auto& Item : Items)
            Placement.UnregisterPlaceableItem(Item);
        for (const FName Category : Categories)
            Placement.UnregisterPlacementCategory(Category);
    }
}

int32 UP4AuthoringTools::RefreshPlaceActors()
{
    return FModuleManager::LoadModuleChecked<FKadanModule>("Kadan").Refresh(true);
}

TArray<FString> UP4AuthoringTools::PlaceActorPaths(FName Category)
{
    TArray<FString> Result;
    TArray<TSharedPtr<FPlaceableItem>> Items;
    IPlacementModeModule::Get().GetItemsForCategory(Category, Items);
    for (const auto& Item : Items)
        Result.Add(Item->AssetData.ObjectPath.ToString());
    Result.Sort();
    return Result;
}
