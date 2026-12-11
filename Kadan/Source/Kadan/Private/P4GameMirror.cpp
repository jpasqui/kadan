#include "P4GameMirror.h"
#include "P4GamePaths.h"
#include "P4CreatorSource.h"
#include "P4LevelContent.h"
#include "P4GamePreviewWorld.h"
#include "P4GameConnection.h"
#include "P4GameLink.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/Texture.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInterface.h"
#include "Sound/SoundBase.h"
#include "EngineUtils.h"
#include "Engine/Engine.h"
#include "Engine/Note.h"
#include "Engine/Selection.h"
#include "Engine/World.h"
#include "Engine/Level.h"
#include "Model.h"
#include "Framework/Notifications/NotificationManager.h"
#include "GameFramework/Actor.h"
#include "GameFramework/WorldSettings.h"
#include "JsonObjectConverter.h"
#include "Misc/PackageName.h"
#include "Misc/ITransaction.h"
#include "ScopedTransaction.h"
#include "Misc/ScopeExit.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/UnrealType.h"
#include "Widgets/Notifications/SNotificationList.h"

namespace
{
constexpr double QueryEvery = 0.25;
constexpr double DragPreviewInterval = 0.05;
constexpr int32 MaxPropertyDepth = 6;

using P4MapKit::Changes::ActorSnapshot;
using P4MapKit::Changes::AddEntry;
using P4MapKit::Changes::ChangeDocument;
using P4MapKit::Changes::ChangeEntry;
using P4MapKit::Changes::ChangeTarget;
using P4MapKit::Changes::ChangeValue;
using P4MapKit::Changes::ComponentSnapshot;

UWorld* EditorWorld()
{
    return GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
}

void SetEditable(AActor* Actor, bool Value)
{
    if (FBoolProperty* Property = FindFProperty<FBoolProperty>(AActor::StaticClass(), TEXT("bEditable")))
        Property->SetPropertyValue_InContainer(Actor, Value);
}

void LiveObject(UObject* Object)
{
    Object->SetFlags(RF_Transient);
    if (UActorComponent* Component = Cast<UActorComponent>(Object))
        Component->SetCanEverAffectNavigation(false);
}

EditorUtilities::FCopyOptions KeepOptions(bool bPreview = false)
{
    const auto Flags = static_cast<EditorUtilities::ECopyOptions::Type>(
        EditorUtilities::ECopyOptions::CallPostEditChangeProperty | EditorUtilities::ECopyOptions::CallPostEditMove |
        EditorUtilities::ECopyOptions::OnlyCopyEditOrInterpProperties |
        EditorUtilities::ECopyOptions::FilterBlueprintReadOnly |
        (bPreview ? EditorUtilities::ECopyOptions::PreviewOnly : 0));
    EditorUtilities::FCopyOptions Options(Flags);
    Options.PropertyFilter = [](FProperty& Property, UObject&)
    {
        TArray<const FStructProperty*> Encountered;
        const FProperty* ContentProperty = &Property;
        if (const FArrayProperty* Array = CastField<FArrayProperty>(ContentProperty))
            ContentProperty = Array->Inner;
        const FObjectPropertyBase* Object = CastField<FObjectPropertyBase>(ContentProperty);
        const bool bContent = Object && Object->PropertyClass &&
            (Object->PropertyClass->IsChildOf(UStaticMesh::StaticClass()) ||
                Object->PropertyClass->IsChildOf(USkeletalMesh::StaticClass()) ||
                Object->PropertyClass->IsChildOf(UMaterialInterface::StaticClass()) ||
                Object->PropertyClass->IsChildOf(UTexture::StaticClass()) ||
                Object->PropertyClass->IsChildOf(USoundBase::StaticClass()));
        if (!bContent &&
            (Property.ContainsObjectReference(Encountered) || Property.ContainsWeakObjectReference() || Object))
            return false;
        const FName Name = Property.GetFName();
        return Name != TEXT("ActorLabel") && Name != TEXT("FolderPath") && Name != TEXT("bEditable") &&
            Name != TEXT("bHiddenEd") && Name != TEXT("bHiddenEdTemporary") && Name != TEXT("bHiddenEdLayer") &&
            Name != TEXT("GenerateInfo") && Name != TEXT("DebugUniqueId") && Name != TEXT("bCanEverAffectNavigation");
    };
    return Options;
}

void Toast(const FString& Text)
{
    FNotificationInfo Info(FText::FromString(Text));
    Info.ExpireDuration = 4.f;
    if (const TSharedPtr<SNotificationItem> Item = FSlateNotificationManager::Get().AddNotification(Info))
        Item->SetCompletionState(SNotificationItem::CS_Fail);
}

FString LuaText(const FString& Value)
{
    return TEXT("\"") + Value.Replace(TEXT("\\"), TEXT("\\\\")).Replace(TEXT("\""), TEXT("\\\"")) + TEXT("\"");
}

bool GameClass(const UClass* Class)
{
    for (const UClass* Each = Class; Each; Each = Each->GetSuperClass())
        if (P4IsGameClass(Each))
            return true;
    return false;
}

// Generic filter: skips transient, deprecated, editor-only, delegate, and internal identity fields.
// Never branches on game classes. Any editor-only property absent from the game is skipped by Tsuchi.
bool SyncableProperty(const FProperty* Property)
{
    if (!Property)
        return false;
    if (Property->HasAnyPropertyFlags(CPF_Transient | CPF_Deprecated | CPF_EditorOnly))
        return false;
    if (!Property->HasAnyPropertyFlags(CPF_Edit | CPF_BlueprintVisible))
        return false;
    if (Property->IsA<FDelegateProperty>() || Property->IsA<FMulticastDelegateProperty>() ||
        Property->IsA<FInterfaceProperty>())
        return false;
    const FName Name = Property->GetFName();
    return Name != TEXT("ActorLabel") && Name != TEXT("FolderPath") && Name != TEXT("bEditable") &&
        Name != TEXT("bHiddenEd") && Name != TEXT("bHiddenEdTemporary") && Name != TEXT("bHiddenEdLayer") &&
        Name != TEXT("bListedInSceneOutliner") && Name != TEXT("GenerateInfo") && Name != TEXT("DebugUniqueId") &&
        Name != TEXT("AttachParent") && Name != TEXT("AttachChildren") && Name != TEXT("AttachSocketName") &&
        Name != TEXT("RootComponent") && Name != TEXT("InstanceComponents") && Name != TEXT("BlueprintCreatedComponents");
}

bool PropertyToChangeValue(const FProperty* Property, const void* ValuePtr, ChangeValue& Out, int32 Depth = 0)
{
    if (!Property || !ValuePtr || Depth >= MaxPropertyDepth)
        return false;
    if (const FBoolProperty* BoolProp = CastField<FBoolProperty>(Property))
    {
        Out = ChangeValue::Bool(BoolProp->GetPropertyValue(ValuePtr));
        return true;
    }
    if (const FEnumProperty* EnumProp = CastField<FEnumProperty>(Property))
    {
        const UEnum* Enum = EnumProp->GetEnum();
        const int64 Val = EnumProp->GetUnderlyingProperty()->GetSignedIntPropertyValue(ValuePtr);
        if (Enum)
        {
            const FString Name = Enum->GetNameStringByValue(Val);
            if (!Name.IsEmpty())
            {
                Out = ChangeValue::String(TCHAR_TO_UTF8(*Name));
                return true;
            }
        }
        Out = ChangeValue::Int(Val);
        return true;
    }
    if (const FByteProperty* ByteProp = CastField<FByteProperty>(Property))
    {
        const uint8 Val = ByteProp->GetPropertyValue(ValuePtr);
        if (ByteProp->Enum)
        {
            const FString Name = ByteProp->Enum->GetNameStringByValue(Val);
            if (!Name.IsEmpty())
            {
                Out = ChangeValue::String(TCHAR_TO_UTF8(*Name));
                return true;
            }
        }
        Out = ChangeValue::Int(Val);
        return true;
    }
    if (const FNumericProperty* NumProp = CastField<FNumericProperty>(Property))
    {
        if (NumProp->IsFloatingPoint())
            Out = ChangeValue::Number(NumProp->GetFloatingPointPropertyValue(ValuePtr));
        else
            Out = ChangeValue::Int(NumProp->GetSignedIntPropertyValue(ValuePtr));
        return true;
    }
    if (const FStrProperty* StrProp = CastField<FStrProperty>(Property))
    {
        Out = ChangeValue::String(TCHAR_TO_UTF8(*StrProp->GetPropertyValue(ValuePtr)));
        return true;
    }
    if (const FNameProperty* NameProp = CastField<FNameProperty>(Property))
    {
        Out = ChangeValue::String(TCHAR_TO_UTF8(*NameProp->GetPropertyValue(ValuePtr).ToString()));
        return true;
    }
    if (const FTextProperty* TextProp = CastField<FTextProperty>(Property))
    {
        Out = ChangeValue::String(TCHAR_TO_UTF8(*TextProp->GetPropertyValue(ValuePtr).ToString()));
        return true;
    }
    if (const FSoftObjectProperty* SoftProp = CastField<FSoftObjectProperty>(Property))
    {
        const FSoftObjectPath Path = SoftProp->GetPropertyValue(ValuePtr).ToSoftObjectPath();
        Out = Path.IsNull() ? ChangeValue::Null() : ChangeValue::String(TCHAR_TO_UTF8(*Path.ToString()));
        return true;
    }
    if (const FObjectPropertyBase* ObjProp = CastField<FObjectPropertyBase>(Property))
    {
        UObject* Obj = ObjProp->GetObjectPropertyValue(ValuePtr);
        if (!Obj)
        {
            Out = ChangeValue::Null();
            return true;
        }
        // Only send asset/class references (never transient actor/component pointers that don't exist by path in-game).
        if (Obj->IsAsset() || Obj->IsA<UClass>())
        {
            Out = ChangeValue::String(TCHAR_TO_UTF8(*Obj->GetPathName()));
            return true;
        }
        return false;
    }
    if (const FArrayProperty* ArrayProp = CastField<FArrayProperty>(Property))
    {
        FScriptArrayHelper Helper(ArrayProp, ValuePtr);
        std::vector<ChangeValue> Items;
        Items.reserve(Helper.Num());
        for (int32 I = 0; I < Helper.Num(); ++I)
        {
            ChangeValue Elem;
            if (!PropertyToChangeValue(ArrayProp->Inner, Helper.GetRawPtr(I), Elem, Depth + 1))
                return false;
            Items.push_back(MoveTemp(Elem));
        }
        Out = ChangeValue::Array(MoveTemp(Items));
        return true;
    }
    if (const FStructProperty* StructProp = CastField<FStructProperty>(Property))
    {
        std::map<std::string, ChangeValue> Fields;
        for (TFieldIterator<FProperty> It(StructProp->Struct); It; ++It)
        {
            if (It->HasAnyPropertyFlags(CPF_Transient | CPF_Deprecated | CPF_EditorOnly))
                continue;
            ChangeValue FieldVal;
            if (PropertyToChangeValue(*It, It->ContainerPtrToValuePtr<void>(ValuePtr), FieldVal, Depth + 1))
                Fields[TCHAR_TO_UTF8(*It->GetName())] = MoveTemp(FieldVal);
        }
        Out = ChangeValue::Object(MoveTemp(Fields));
        return true;
    }
    return false;
}

void CollectObjectProperties(const UObject* Object, std::map<std::string, ChangeValue>& Out)
{
    if (!Object)
        return;
    const UObject* Defaults = Object->GetClass()->GetDefaultObject();
    for (TFieldIterator<FProperty> It(Object->GetClass()); It; ++It)
    {
        const FProperty* Prop = *It;
        if (!SyncableProperty(Prop) || Prop->ArrayDim != 1)
            continue;
        if (Defaults && Prop->Identical_InContainer(Object, Defaults))
            continue;
        ChangeValue Val;
        if (PropertyToChangeValue(Prop, Prop->ContainerPtrToValuePtr<void>(Object), Val))
            Out[TCHAR_TO_UTF8(*Prop->GetName())] = MoveTemp(Val);
    }
    // Always capture scene component relative transform explicitly so moves always diff cleanly.
    if (const USceneComponent* Scene = Cast<USceneComponent>(Object))
    {
        const FVector Loc = Scene->GetRelativeLocation();
        const FRotator Rot = Scene->GetRelativeRotation();
        const FVector Scale = Scene->GetRelativeScale3D();
        Out["RelativeLocation"] = ChangeValue::Vec3(Loc.X, Loc.Y, Loc.Z);
        Out["RelativeRotation"] = ChangeValue::Rotator(Rot.Pitch, Rot.Yaw, Rot.Roll);
        Out["RelativeScale3D"] = ChangeValue::Vec3(Scale.X, Scale.Y, Scale.Z);
    }
}

struct FKeepClean
{
    TArray<UPackage*> Clean;
    explicit FKeepClean(UWorld* Level)
    {
        if (!Level)
            return;
        if (!Level->GetOutermost()->IsDirty())
            Clean.Add(Level->GetOutermost());
        for (ULevel* Each : Level->GetLevels())
            if (Each && !Each->GetOutermost()->IsDirty())
                Clean.AddUnique(Each->GetOutermost());
    }
    ~FKeepClean()
    {
        for (UPackage* Package : Clean)
            if (Package->IsDirty())
                Package->SetDirtyFlag(false);
    }
};

// Every entity with its kind, placement and pose, in one round trip.
const TCHAR* EntityCensusQuery = TEXT(
    "local rows = {} "
    "for _, a in ipairs(entity.list() or {}) do "
    "  local p = entity.pose(a) "
    "  if p then local l, r = p.location, p.rotation "
    "    rows[#rows + 1] = {a, tostring(entity.kind(a)), tostring(entity.placement(a) or 0), l.x, l.y, l.z, r.pitch, r.yaw, r.roll} end "
    "end return rows");
} // namespace

FP4GameMirror::FP4GameMirror(FP4GameLink& InLink, const FString& InOwner) : Link(InLink), Owner(InOwner)
{
    SelectionHandle = USelection::SelectionChangedEvent.AddRaw(this, &FP4GameMirror::OnSelection);
    TransactedHandle = FCoreUObjectDelegates::OnObjectTransacted.AddRaw(this, &FP4GameMirror::OnObjectTransacted);
    PropertyHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddRaw(this, &FP4GameMirror::OnPropertyChanged);
    PreSaveHandle = FEditorDelegates::PreSaveWorld.AddLambda([this](uint32, UWorld*) { OriginalPresentation(false); });
    PostSaveHandle = FEditorDelegates::PostSaveWorld.AddLambda(
        [this](uint32, UWorld*, bool) { OriginalPresentation(true); });
    if (GEditor)
        Transactions = Cast<UTransBuffer>(GEditor->Trans);
    if (UTransBuffer* Buffer = Transactions.Get())
    {
        BeforeUndoHandle = Buffer->OnBeforeRedoUndo().AddLambda(
            [this](const FTransactionContext&) { OriginalPresentation(false); });
        UndoHandle = Buffer->OnUndo().AddRaw(this, &FP4GameMirror::OnUndoTransaction);
        RedoHandle = Buffer->OnRedo().AddRaw(this, &FP4GameMirror::OnRedoTransaction);
    }
    if (GEditor)
        MovedHandle = GEditor->OnActorMoved().AddRaw(this, &FP4GameMirror::OnActorMoved);
    if (GEngine)
    {
        AddedHandle = GEngine->OnLevelActorAdded().AddRaw(this, &FP4GameMirror::OnActorAdded);
        DeletedHandle = GEngine->OnLevelActorDeleted().AddRaw(this, &FP4GameMirror::OnActorDeleted);
    }
}

FP4GameMirror::~FP4GameMirror()
{
    USelection::SelectionChangedEvent.Remove(SelectionHandle);
    FCoreUObjectDelegates::OnObjectTransacted.Remove(TransactedHandle);
    FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(PropertyHandle);
    FEditorDelegates::PreSaveWorld.Remove(PreSaveHandle);
    FEditorDelegates::PostSaveWorld.Remove(PostSaveHandle);
    if (UTransBuffer* Buffer = Transactions.Get())
    {
        Buffer->OnBeforeRedoUndo().Remove(BeforeUndoHandle);
        Buffer->OnUndo().Remove(UndoHandle);
        Buffer->OnRedo().Remove(RedoHandle);
    }
    if (GEditor)
        GEditor->OnActorMoved().Remove(MovedHandle);
    if (GEngine)
    {
        GEngine->OnLevelActorAdded().Remove(AddedHandle);
        GEngine->OnLevelActorDeleted().Remove(DeletedHandle);
    }
    Clear();
}

void FP4GameMirror::Forget(FEntry& Entry)
{
    if (AActor* Copy = Entry.Actor.Get())
    {
        TGuardValue<bool> Applying(bApplying, true);
        FKeepClean Keep(Copy->GetWorld());
        Copy->Destroy();
    }
    Entry.Actor.Reset();
    if (AActor* Anchor = Entry.Anchor.Get())
    {
        TGuardValue<bool> Applying(bApplying, true);
        FKeepClean Keep(Anchor->GetWorld());
        Anchor->Destroy();
    }
    Entry.Anchor.Reset();
}

void FP4GameMirror::WithdrawPreviewBatch()
{
    if (PreviewBatchHandle.IsEmpty())
        return;
    const FString Handle = PreviewBatchHandle;
    PreviewBatchHandle.Empty();
    Link.Call(TEXT("changes.withdraw"), {FP4GameLink::Text(Handle)}, [](const FP4GameReply&) {});
}

void FP4GameMirror::Clear()
{
    WithdrawPreviewBatch();
    for (const std::string& Handle : Ledger.ActiveHandles())
        Link.Call(TEXT("changes.withdraw"), {FP4GameLink::Text(UTF8_TO_TCHAR(Handle.c_str()))}, [](const FP4GameReply&) {});
    Ledger.Clear();
    StateTracker.Reset();
    LiveAssets.Clear();
    TransactedActors.Reset();
    DragPreviewActors.Reset();
    PendingTxId.Empty();
    GameWorldPath.Empty();

    Lifetime = MakeShared<uint8>(0);
    bWaiting = bClassesWaiting = false;
    bBindCooked = bCookedWaiting = false;
    CookedBindCursor = CookedBindPasses = CookedQueryCursor = 0;
    TGuardValue<bool> Applying(bApplying, true);
    UWorld* LevelWorld = World.Get();
    FKeepClean Keep(LevelWorld);
    if (LevelWorld && LiveLevel.IsValid() && LevelWorld->GetCurrentLevel() == LiveLevel.Get())
        LevelWorld->SetCurrentLevel(PreviousLevel.IsValid() ? PreviousLevel.Get() : LevelWorld->PersistentLevel);
    for (auto& Item : Entries)
        Forget(Item.Value);
    Entries.Reset();
    if (ULevel* Level = LiveLevel.Get())
    {
        const TArray<AActor*> Actors = Level->Actors;
        for (AActor* Actor : Actors)
            if (Actor)
                Actor->Destroy();
        Level->ClearLevelComponents();
        if (LevelWorld)
            LevelWorld->RemoveLevel(Level);
        Level->OwningWorld = nullptr;
    }
    for (const FOriginal& Original : Originals)
        if (AActor* Actor = Original.Actor.Get())
        {
            SetEditable(Actor, Original.bEditable);
            Actor->SetIsTemporarilyHiddenInEditor(Original.bHidden);
        }
    Originals.Reset();
    LiveLevel.Reset();
    PreviousLevel.Reset();
    World.Reset();
    MissingClasses.Reset();
}

void FP4GameMirror::OriginalPresentation(bool bPreview)
{
    for (const FOriginal& Saved : Originals)
        if (AActor* Actor = Saved.Actor.Get())
        {
            SetEditable(Actor, bPreview ? false : Saved.bEditable);
            Actor->SetIsTemporarilyHiddenInEditor(Saved.bHidden);
        }
    if (bPreview)
        for (const auto& Item : Entries)
            if (AActor* Actor = Item.Value.LevelActor.Get())
                Actor->SetIsTemporarilyHiddenInEditor(true);
}

void FP4GameMirror::Attach(UWorld* InWorld)
{
    if (World.Get() == InWorld && LiveLevel.IsValid())
        return;
    Clear();
    if (!InWorld)
        return;
    TGuardValue<bool> Applying(bApplying, true);
    FKeepClean Keep(InWorld);
    World = InWorld;
    PreviousLevel = InWorld->GetCurrentLevel();
    for (TActorIterator<AActor> It(InWorld); It; ++It)
        if (!It->HasAnyFlags(RF_Transient))
        {
            Originals.Add({*It, It->IsEditable(), It->IsTemporarilyHiddenInEditor()});
            SetEditable(*It, false);
        }
    ULevel* Level = NewObject<ULevel>(InWorld, NAME_None, RF_Transient);
    Level->Initialize(FURL(nullptr));
    Level->OwningWorld = InWorld;
    Level->bIsVisible = true;
    Level->Model = NewObject<UModel>(Level, NAME_None, RF_Transient);
    Level->Model->Initialize(nullptr, 1);
    InWorld->AddLevel(Level);
    LiveLevel = Level;
    FActorSpawnParameters Params;
    Params.OverrideLevel = Level;
    Params.ObjectFlags = RF_Transient;
    AWorldSettings* Settings = InWorld->SpawnActor<AWorldSettings>(AWorldSettings::StaticClass(), Params);
    Level->SetWorldSettings(Settings);
    ForEachObjectWithOuter(Level, [](UObject* Part) { Part->SetFlags(RF_Transient); }, true);
    InWorld->SetCurrentLevel(Level);

    const TSet<FName> Imported = P4ImportedLevelActors(InWorld);
    if (!Owner.IsEmpty() && Imported.Num())
        for (const FOriginal& Saved : Originals)
            if (AActor* Original = Saved.Actor.Get())
            {
                if (Original->GetLevel() != PreviousLevel.Get() || Imported.Contains(Original->GetFName()))
                    continue;
                const bool CreatorBlueprint = Original->GetClass()->ClassGeneratedBy &&
                    P4IsContentPackageIgnoringCase(Original->GetClass()->GetOutermost()->GetName());
                if (!Original->IsA<AStaticMeshActor>() && !GameClass(Original->GetClass()) && !CreatorBlueprint)
                    continue;
                const FString Key = FString::Printf(TEXT("editor:%u"), Original->GetUniqueID());
                FEntry& Entry = Entries.Add(Key);
                Entry.Kind = Original->GetActorLabel();
                Entry.ClassPath = Original->GetClass()->GetPathName();
                Entry.AddedName = UTF8_TO_TCHAR(StateTracker.AllocateAddName("actor").c_str());
                Entry.LevelActor = Original;
                Entry.At = Entry.Shown = Original->GetActorLocation();
                Entry.Turn = Original->GetActorRotation();
                Entry.EditorFolder = Original->GetFolderPath();
                Entry.bAsked = Entry.bUserPlaced = Entry.bPendingSpawn = true;
                Entry.bOrdinary = !GameClass(Original->GetClass());
                Spawn(Entry);
                Original->SetIsTemporarilyHiddenInEditor(true);
            }
    NextQuery = 0;
    bBindCooked = !Owner.IsEmpty() && P4IsGamePreviewScratchWorld(InWorld);
    NextCookedBind = 0;
}

FString FP4GameMirror::CurrentMapPackage() const
{
    if (!GameWorldPath.IsEmpty())
        return GameWorldPath;
    if (const UWorld* LevelWorld = World.Get())
        return LevelWorld->GetOutermost()->GetName();
    return FString();
}

ChangeTarget FP4GameMirror::TargetForEntry(const FEntry& Entry) const
{
    if (Entry.Placement && !Entry.PlacementList.IsEmpty())
        return ChangeTarget::Placement(
            TCHAR_TO_UTF8(*Entry.PlacementList), std::to_string(Entry.Placement), TCHAR_TO_UTF8(*CurrentMapPackage()));
    if (!Entry.AddedName.IsEmpty())
        return ChangeTarget::ByAdded(TCHAR_TO_UTF8(*Entry.AddedName));
    const FString ActorName = !Entry.ActorName.IsEmpty() ? Entry.ActorName
        : Entry.LevelActor.IsValid()                     ? Entry.LevelActor->GetName()
                                                         : Entry.Handle;
    return ChangeTarget::LevelActor(
        TCHAR_TO_UTF8(*CurrentMapPackage()), TCHAR_TO_UTF8(*Entry.LevelName), TCHAR_TO_UTF8(*ActorName));
}

ActorSnapshot FP4GameMirror::CaptureActorSnapshot(const FString& EntryKey, const FEntry& Entry, AActor* Actor) const
{
    ActorSnapshot Snap;
    Snap.Key = TCHAR_TO_UTF8(*EntryKey);
    Snap.IsAdded = !Entry.AddedName.IsEmpty();
    Snap.AddedName = TCHAR_TO_UTF8(*Entry.AddedName);
    Snap.Map = TCHAR_TO_UTF8(*CurrentMapPackage());
    Snap.Level = TCHAR_TO_UTF8(*Entry.LevelName);
    Snap.ActorName = TCHAR_TO_UTF8(*(!Entry.ActorName.IsEmpty() ? Entry.ActorName
        : Entry.LevelActor.IsValid()                            ? Entry.LevelActor->GetName()
                                                                : Actor->GetName()));
    if (Entry.Placement && !Entry.PlacementList.IsEmpty())
    {
        Snap.PlacementList = TCHAR_TO_UTF8(*Entry.PlacementList);
        Snap.PlacementRow = std::to_string(Entry.Placement);
    }
    Snap.ClassPath = TCHAR_TO_UTF8(*Actor->GetClass()->GetPathName());
    CollectObjectProperties(Actor, Snap.Properties);

    TInlineComponentArray<UActorComponent*> Components;
    Actor->GetComponents(Components);
    for (UActorComponent* Comp : Components)
    {
        if (!Comp || Comp->IsEditorOnly())
            continue;
        ComponentSnapshot CompSnap;
        CompSnap.ObjectName = TCHAR_TO_UTF8(*Comp->GetName());
        CompSnap.ClassPath = TCHAR_TO_UTF8(*Comp->GetClass()->GetPathName());
        if (const USceneComponent* Scene = Cast<USceneComponent>(Comp))
        {
            if (const USceneComponent* Parent = Scene->GetAttachParent())
            {
                if (Parent->GetOwner() == Actor)
                    CompSnap.AttachParent = TCHAR_TO_UTF8(*Parent->GetName());
            }
            if (!Scene->GetAttachSocketName().IsNone())
                CompSnap.AttachSocket = TCHAR_TO_UTF8(*Scene->GetAttachSocketName().ToString());
        }
        CollectObjectProperties(Comp, CompSnap.Properties);
        Snap.Components[CompSnap.ObjectName] = MoveTemp(CompSnap);
    }
    return Snap;
}

void FP4GameMirror::SendChangeDocument(const ChangeDocument& InDoc, const FString& TxId, bool bPreview)
{
    if (InDoc.Empty())
        return;
    ChangeDocument Doc = InDoc;
    P4MapKit::Changes::RewritePathsInDocument(Doc, LiveAssets.ObjectAliases());
    const std::string JsonUtf8 = Doc.ToJson();
    const FString JsonText = UTF8_TO_TCHAR(JsonUtf8.c_str());

    const TArray<TSharedPtr<FJsonValue>> Args = {
        FP4GameLink::Text(JsonText),
        MakeShared<FJsonValueBoolean>(true),
    };
    const FString EffectiveTxId = TxId.IsEmpty()
        ? FString::Printf(TEXT("live:%llu"), ++FallbackTxSeq)
        : TxId;

    Link.Call(
        TEXT("changes.apply"), Args,
        [this, EffectiveTxId, JsonUtf8, bPreview, Guard = TWeakPtr<uint8>(Lifetime)](const FP4GameReply& Reply)
        {
            if (!Guard.IsValid())
                return;
            if (!Reply.bOk)
            {
                UE_LOG(LogTemp, Warning, TEXT("Kadan live change refused: %s"), *Reply.Error);
                Toast(FString::Printf(TEXT("The game didn't apply the edit (%s)."), *Reply.Error));
                return;
            }
            FString BatchHandle;
            if (Reply.Value)
                Reply.Value->TryGetString(BatchHandle);
            if (bPreview)
            {
                const FString OldPreview = PreviewBatchHandle;
                PreviewBatchHandle = BatchHandle;
                if (!OldPreview.IsEmpty() && OldPreview != BatchHandle)
                    Link.Call(TEXT("changes.withdraw"), {FP4GameLink::Text(OldPreview)}, [](const FP4GameReply&) {});
            }
            else if (!BatchHandle.IsEmpty())
            {
                WithdrawPreviewBatch();
                Ledger.RecordApplied(TCHAR_TO_UTF8(*EffectiveTxId), JsonUtf8, TCHAR_TO_UTF8(*BatchHandle));
            }
        },
        true);
}

void FP4GameMirror::WithdrawTransaction(const FString& TxId)
{
    const std::string Handle = Ledger.MarkUndone(TCHAR_TO_UTF8(*TxId));
    if (Handle.empty())
        return;
    Link.Call(TEXT("changes.withdraw"), {FP4GameLink::Text(UTF8_TO_TCHAR(Handle.c_str()))}, [](const FP4GameReply&) {});
}

void FP4GameMirror::RegisterLiveAssetAlias(const FString& SourceObjectPath, const FString& LiveObjectPath)
{
    LiveAssets.RegisterObjectAlias(TCHAR_TO_UTF8(*SourceObjectPath), TCHAR_TO_UTF8(*LiveObjectPath));
    // Re-sync any mirrored actor referencing the updated asset so the live swap is one ordinary `set`.
    ChangeDocument Doc;
    for (const auto& Item : Entries)
    {
        AActor* Actor = Item.Value.Actor.Get();
        if (!Actor)
            continue;
        const ActorSnapshot Next = CaptureActorSnapshot(Item.Key, Item.Value, Actor);
        ChangeDocument ActorDoc = StateTracker.DiffSingleActor(Next, true);
        for (auto& A : ActorDoc.Adds) Doc.Adds.push_back(MoveTemp(A));
        for (auto& C : ActorDoc.Changes) Doc.Changes.push_back(MoveTemp(C));
    }
    if (!Doc.Empty())
        SendChangeDocument(Doc, FString());
}

void FP4GameMirror::RespawnBlueprintActors(const FString& SourceClassPath, const FString& LiveClassPath)
{
    LiveAssets.RegisterObjectAlias(TCHAR_TO_UTF8(*SourceClassPath), TCHAR_TO_UTF8(*LiveClassPath));
    ChangeDocument Doc;
    for (auto& Item : Entries)
    {
        AActor* Actor = Item.Value.Actor.Get();
        if (!Actor || Actor->GetClass()->GetPathName() != SourceClassPath)
            continue;
        // Remove old instance and add a fresh instance of the live-cooked Blueprint class.
        ChangeEntry Rm;
        Rm.Target = TargetForEntry(Item.Value);
        Rm.Remove = true;
        Doc.Changes.push_back(MoveTemp(Rm));

        Item.Value.AddedName = UTF8_TO_TCHAR(StateTracker.AllocateAddName("bp").c_str());
        const ActorSnapshot Snap = CaptureActorSnapshot(Item.Key, Item.Value, Actor);
        AddEntry Respawn;
        Respawn.Name = Snap.AddedName;
        Respawn.Kind = "actor";
        Respawn.ClassPath = TCHAR_TO_UTF8(*LiveClassPath);
        Respawn.Set = Snap.Properties;
        for (const auto& CompPair : Snap.Components)
            for (const auto& Prop : CompPair.second.Properties)
                Respawn.Set[CompPair.first + "." + Prop.first] = Prop.second;
        Doc.Adds.push_back(MoveTemp(Respawn));
    }
    if (!Doc.Empty())
        SendChangeDocument(Doc, FString());
}

bool FP4GameMirror::BindCookedActor(
    AActor* Original, const FString& Handle, const FVector& At, const FRotator& Turn, const FString& InLevelName)
{
    if (!World.IsValid() || !LiveLevel.IsValid() || !Original || !Original->IsA<AStaticMeshActor>() ||
        Original->GetWorld() != World.Get() || Original->GetLevel() != World->PersistentLevel ||
        !Handle.StartsWith(TEXT("@actor:")))
        return false;
    for (const auto& Item : Entries)
    {
        if (Item.Value.LevelActor.Get() == Original)
            return Item.Key == Handle;
        if (Item.Key == Handle)
            return false;
    }
    TGuardValue<bool> Applying(bApplying, true);
    FKeepClean Keep(World.Get());
    FEntry& Entry = Entries.Add(Handle);
    Entry.Handle = Handle;
    Entry.Kind = Original->GetActorLabel();
    Entry.ClassPath = Original->GetClass()->GetPathName();
    Entry.LevelName = InLevelName;
    Entry.ActorName = Original->GetName();
    Entry.LevelActor = Original;
    Entry.At = Entry.Shown = At;
    Entry.Turn = Turn;
    Entry.EditorFolder = Original->GetFolderPath();
    Entry.bAsked = Entry.bOrdinary = Entry.bCooked = true;
    Spawn(Entry);
    if (!Entry.Actor.IsValid())
    {
        Entries.Remove(Handle);
        return false;
    }
    StateTracker.DiffSingleActor(CaptureActorSnapshot(Handle, Entry, Entry.Actor.Get()), true);
    Original->SetIsTemporarilyHiddenInEditor(true);
    return true;
}

void FP4GameMirror::BindCookedActors()
{
    const int32 Count = FMath::Min(Originals.Num(), 4096);
    if (!Count || CookedBindPasses >= 3)
        return;
    TMap<FString, TWeakObjectPtr<AActor>> Requested;
    FString Names;
    for (int32 Visited = 0; Visited < Count && Requested.Num() < 40 && CookedBindPasses < 3; ++Visited)
    {
        AActor* Original = Originals[CookedBindCursor++].Actor.Get();
        if (CookedBindCursor == Count)
        {
            CookedBindCursor = 0;
            ++CookedBindPasses;
        }
        const AStaticMeshActor* Static = Cast<AStaticMeshActor>(Original);
        if (!Static || Static->GetLevel() != World->PersistentLevel ||
            !Static->GetStaticMeshComponent()->GetStaticMesh())
            continue;
        bool bBound = false;
        for (const auto& Item : Entries)
            if (Item.Value.LevelActor.Get() == Original)
            {
                bBound = true;
                break;
            }
        if (bBound)
            continue;
        const FString Name = Original->GetName();
        Requested.Add(Name, Original);
        Names += TEXT("[") + LuaText(Name) + TEXT("]=") + LuaText(Original->GetClass()->GetPathName()) + TEXT(",");
    }
    if (!Requested.Num())
        return;
    bCookedWaiting = true;
    const FString Source = TEXT("local wanted={") + Names + TEXT("}; local found,counts={},{}; ") +
        TEXT("local geometry=(game.world() or ''):gsub('_P$','_GameArea'); local level='.'..geometry..':PersistentLevel.'; ") +
        TEXT("local class=reflection.find_class('StaticMeshActor'); if not class then return {} end ") +
        TEXT("for i,a in ipairs(actor.list(class) or {}) do if i>4096 then break end local path=reflection.path(a) or ''; ") +
        TEXT("local name=path:match('%.([^%.:]+)$'); local source=name and wanted[name]; ") +
        TEXT("if source and path:sub(-#(level..name))==level..name then local c=reflection.class_of(a); local cp=c and reflection.path(c); ") +
        TEXT("if cp==(kadan_preview.paths[source] or source) then counts[name]=(counts[name] or 0)+1; local p=actor.transform(a); ") +
        TEXT("if p then local l,r=p.location,p.rotation; found[name]={name,a,l.x,l.y,l.z,r.pitch,r.yaw,r.roll,geometry} end end end end ") +
        TEXT("local out={}; for name,row in pairs(found) do if counts[name]==1 then out[#out+1]=row end end return out");
    Link.Eval(Source,
        [this, Requested, Guard = TWeakPtr<uint8>(Lifetime)](const FP4GameReply& Reply)
        {
            if (!Guard.IsValid())
                return;
            bCookedWaiting = false;
            const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
            if (!Reply.bOk || !Reply.Value || !Reply.Value->TryGetArray(Rows))
                return;
            for (const auto& Row : *Rows)
            {
                const TArray<TSharedPtr<FJsonValue>>* Cells = nullptr;
                if (!Row->TryGetArray(Cells) || Cells->Num() < 8)
                    continue;
                const auto& C = *Cells;
                const TWeakObjectPtr<AActor>* Original = Requested.Find(C[0]->AsString());
                const FString Sublevel = Cells->Num() >= 9 ? C[8]->AsString() : FString();
                if (Original && Original->IsValid())
                    BindCookedActor(Original->Get(), C[1]->AsString(),
                        FVector(C[2]->AsNumber(), C[3]->AsNumber(), C[4]->AsNumber()),
                        FRotator(C[5]->AsNumber(), C[6]->AsNumber(), C[7]->AsNumber()), Sublevel);
            }
        });
}

bool FP4GameMirror::CanKeepSimulationChanges() const
{
    if (!GEditor)
        return false;
    for (const auto& Item : Entries)
    {
        AActor* Copy = Item.Value.Actor.Get();
        AActor* Original = Item.Value.LevelActor.Get();
        if (Copy && Copy->IsSelected() && Item.Value.bUserPlaced && !Original && PreviousLevel.IsValid())
            return true;
        if (Copy && Copy->IsSelected() && Original && Original->GetClass()->IsChildOf(Copy->GetClass()) &&
            EditorUtilities::CopyActorProperties(Copy, Original, KeepOptions(true)) > 0)
            return true;
    }
    return false;
}

int32 FP4GameMirror::KeepSimulationChanges()
{
    if (!CanKeepSimulationChanges())
        return 0;
    TGuardValue<bool> Applying(bApplying, true);
    OriginalPresentation(false);
    ON_SCOPE_EXIT
    {
        OriginalPresentation(true);
    };
    const FScopedTransaction Transaction(
        NSLOCTEXT("LevelEditorCommands", "KeepSimulationChanges", "Keep Simulation Changes"));
    const auto Options = KeepOptions();
    int32 Count = 0;
    for (auto& Item : Entries)
    {
        AActor* Copy = Item.Value.Actor.Get();
        AActor* Original = Item.Value.LevelActor.Get();
        if (Copy && Copy->IsSelected() && Item.Value.bUserPlaced && !Original && PreviousLevel.IsValid())
        {
            FActorSpawnParameters Params;
            Params.OverrideLevel = PreviousLevel.Get();
            Params.ObjectFlags = RF_Transactional;
            Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
            Original = World->SpawnActor<AActor>(Copy->GetClass(), Copy->GetActorTransform(), Params);
            if (!Original)
            {
                Toast(TEXT("The editor could not keep that new actor."));
                continue;
            }
            Item.Value.LevelActor = Original;
            Originals.Add({Original, Original->IsEditable(), Original->IsTemporarilyHiddenInEditor()});
            Original->SetActorLabel(Copy->GetActorLabel());
            Original->SetFolderPath(Item.Value.EditorFolder);
            EditorUtilities::CopyActorProperties(Copy, Original, Options);
            Original->SetActorTransform(Copy->GetActorTransform());
            Original->MarkPackageDirty();
            ++Count;
            continue;
        }
        if (Copy && Copy->IsSelected() && Original && Original->GetClass()->IsChildOf(Copy->GetClass()))
            Count += EditorUtilities::CopyActorProperties(Copy, Original, Options);
    }
    return Count;
}

void FP4GameMirror::Tick(double Now)
{
    UWorld* Current = EditorWorld();
    if (!World.IsValid())
        Attach(Current);
    if (!World.IsValid())
        return;
    FlushPendingTransaction();
    FlushDragPreview(Now);
    if (bBindCooked && !bCookedWaiting && CookedBindPasses < 3 && Now >= NextCookedBind)
    {
        NextCookedBind = Now + 0.5;
        BindCookedActors();
    }
    for (auto& Item : Entries)
        if (Item.Value.bPendingSpawn)
            SpawnPlaced(Item.Key, Item.Value);
    if (!bWaiting && Now >= NextQuery)
    {
        NextQuery = Now + QueryEvery;
        Query();
    }
    TGuardValue<bool> Applying(bApplying, true);
    FKeepClean Keep(World.Get());
    for (auto& Item : Entries)
    {
        FEntry& Entry = Item.Value;
        AActor* Actor = Entry.Actor.Get();
        if (!Actor || Entry.Handle.IsEmpty() || Now - Entry.MovedByUser < 1.5)
            continue;
        Entry.Shown = FMath::Lerp(Entry.Shown, Entry.At, 0.5f);
        Actor->SetActorLocationAndRotation(Entry.Shown, Entry.Turn);
    }
}

void FP4GameMirror::Query()
{
    bWaiting = true;
    Link.Eval(EntityCensusQuery,
        [this, Guard = TWeakPtr<uint8>(Lifetime)](const FP4GameReply& Reply)
        {
            if (!Guard.IsValid())
                return;
            TGuardValue<bool> Applying(bApplying, true);
            FKeepClean Keep(World.Get());
            bWaiting = false;
            const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
            if (!Reply.bOk || !Reply.Value || !Reply.Value->TryGetArray(Rows))
                return;
            TSet<FString> Seen;
            for (const auto& Row : *Rows)
            {
                const TArray<TSharedPtr<FJsonValue>>* Cells = nullptr;
                if (!Row->TryGetArray(Cells) || Cells->Num() < 9)
                    continue;
                const auto& C = *Cells;
                const FString Handle = C[0]->AsString();
                Seen.Add(Handle);
                FEntry& Entry = Entries.FindOrAdd(Handle);
                if (Entry.Handle.IsEmpty())
                {
                    Entry.Handle = Handle;
                    Entry.Shown = FVector(C[3]->AsNumber(), C[4]->AsNumber(), C[5]->AsNumber());
                }
                Entry.Kind = C[1]->AsString();
                FP4GameLink::ReadPlacement(C[2], Entry.Placement);
                Entry.At = FVector(C[3]->AsNumber(), C[4]->AsNumber(), C[5]->AsNumber());
                Entry.Turn = FRotator(C[6]->AsNumber(), C[7]->AsNumber(), C[8]->AsNumber());
                Place(Entry);
            }
            for (auto It = Entries.CreateIterator(); It; ++It)
            {
                if (Seen.Contains(It.Key()) || (It.Value().bUserPlaced && It.Value().Actor.IsValid()) ||
                    It.Value().bCooked)
                    continue;
                Forget(It.Value());
                It.RemoveCurrent();
            }
            AskClasses();
        });
}

void FP4GameMirror::AskClasses()
{
    if (bClassesWaiting)
        return;
    FString List;
    TArray<FString> Requested;
    int32 Count = 0;
    for (auto& Item : Entries)
    {
        if (Item.Value.bAsked || Count >= 40)
            continue;
        Item.Value.bAsked = true;
        List += LuaText(Item.Key) + TEXT(",");
        Requested.Add(Item.Key);
        ++Count;
    }
    if (!Count)
        return;
    bClassesWaiting = true;
    Link.Eval(
        FString::Printf(
            TEXT(
                "local cap = player.captain(0) local gs_cls = reflection.find_class('GameplayStatics') "
                "local gs = (cap and gs_cls) and reflection.call(gs_cls, 'GetGameState', {WorldContextObject = cap}) or nil "
                "local wp = gs and (reflection.path(gs) or ''):match('^([^%%.]+)') or '' "
                "local out = {world = wp, rows = {}} "
                "for _, t in ipairs({%s}) do local a = handle(t) local c = a and reflection.class_of(a) "
                "out.rows[#out.rows + 1] = {t, c and reflection.path(c) or '', a and reflection.path(a) or ''} end "
                "return out"),
            *List),
        [this, Requested, Guard = TWeakPtr<uint8>(Lifetime)](const FP4GameReply& Reply)
        {
            if (!Guard.IsValid())
                return;
            TGuardValue<bool> Applying(bApplying, true);
            FKeepClean Keep(World.Get());
            bClassesWaiting = false;
            const TSharedPtr<FJsonObject>* Obj = nullptr;
            const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
            if (!Reply.bOk || !Reply.Value || !Reply.Value->TryGetObject(Obj) ||
                !(*Obj)->TryGetArrayField(TEXT("rows"), Rows))
            {
                for (const FString& Handle : Requested)
                    if (FEntry* Entry = Entries.Find(Handle))
                        Entry->bAsked = false;
                return;
            }
            FString WorldPath;
            if ((*Obj)->TryGetStringField(TEXT("world"), WorldPath) && !WorldPath.IsEmpty())
            {
                int32 Dot = INDEX_NONE;
                if (WorldPath.FindChar(TEXT('.'), Dot))
                    WorldPath = WorldPath.Left(Dot);
                GameWorldPath = WorldPath;
            }
            const FString WorldLeaf = FPackageName::GetShortName(GameWorldPath);
            for (const auto& Row : *Rows)
            {
                const TArray<TSharedPtr<FJsonValue>>* Cells = nullptr;
                if (!Row->TryGetArray(Cells) || Cells->Num() < 2)
                    continue;
                if (FEntry* Entry = Entries.Find((*Cells)[0]->AsString()))
                {
                    Entry->ClassPath = (*Cells)[1]->AsString();
                    if (Cells->Num() >= 3)
                    {
                        const FString ActorPath = (*Cells)[2]->AsString();
                        int32 Colon = INDEX_NONE;
                        if (ActorPath.FindChar(TEXT(':'), Colon))
                        {
                            const FString BeforeColon = ActorPath.Left(Colon);
                            const FString AfterColon = ActorPath.Mid(Colon + 1);
                            int32 LastDot = INDEX_NONE;
                            if (AfterColon.FindLastChar(TEXT('.'), LastDot))
                                Entry->ActorName = AfterColon.Mid(LastDot + 1);
                            FString SublevelLeaf;
                            if (BeforeColon.FindLastChar(TEXT('.'), LastDot))
                                SublevelLeaf = BeforeColon.Mid(LastDot + 1);
                            if (!SublevelLeaf.IsEmpty() && !SublevelLeaf.Equals(WorldLeaf, ESearchCase::IgnoreCase))
                                Entry->LevelName = SublevelLeaf;
                        }
                    }
                    Place(*Entry);
                }
            }
        });
}

void FP4GameMirror::Place(FEntry& Entry)
{
    UWorld* Level = World.Get();
    if (!Level)
        return;
    if (Entry.Placement && !Entry.LevelActor.IsValid())
    {
        for (TActorIterator<AActor> It(Level); It; ++It)
            if (!It->HasAnyFlags(RF_Transient) && P4GamePlacementOf(*It) == Entry.Placement)
            {
                Entry.LevelActor = *It;
                Entry.ActorName = It->GetName();
                break;
            }
    }
    if (AActor* Own = Entry.LevelActor.Get())
        Own->SetIsTemporarilyHiddenInEditor(true);
    if (!Entry.Actor.IsValid() && !Entry.ClassPath.IsEmpty())
        Spawn(Entry);
}

void FP4GameMirror::Spawn(FEntry& Entry)
{
    UWorld* Level = World.Get();
    if (!Level)
        return;
    UClass* Class = FindObject<UClass>(nullptr, *Entry.ClassPath);
    if (!Class && !MissingClasses.Contains(Entry.ClassPath))
        Class = StaticLoadClass(AActor::StaticClass(), nullptr, *Entry.ClassPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
    const bool bKnown = Class && Class->IsChildOf(AActor::StaticClass()) && !Class->HasAnyClassFlags(CLASS_Abstract);
    if (!bKnown)
        MissingClasses.Add(Entry.ClassPath);

    TGuardValue<bool> Applying(bApplying, true);
    FKeepClean Keep(Level);
    FActorSpawnParameters Params;
    Params.ObjectFlags = RF_Transient;
    Params.OverrideLevel = LiveLevel.Get();
    if (AActor* Original = Entry.LevelActor.Get())
        if (bKnown && Original->GetClass() == Class)
            Params.Template = Original;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    Params.bNoFail = true;
    AActor* Actor = Level->SpawnActor<AActor>(bKnown ? Class : ANote::StaticClass(), Entry.At, Entry.Turn, Params);
    if (Actor)
    {
        Actor->SetActorLabel(bKnown ? Entry.Kind : Entry.Kind + TEXT(" (class not in the project)"));
        Actor->SetFolderPath(TEXT("Game (live)"));
        SetEditable(Actor, true);
        Actor->SetIsTemporarilyHiddenInEditor(false);
        if (const AActor* Original = Entry.LevelActor.Get())
            Actor->SetActorScale3D(Original->GetActorScale3D());
        if (AActor* Original = Entry.LevelActor.Get())
            if (USceneComponent* Parent = Original->GetRootComponent() ? Original->GetRootComponent()->GetAttachParent()
                                                                       : nullptr)
            {
                FActorSpawnParameters AnchorParams;
                AnchorParams.OverrideLevel = LiveLevel.Get();
                AnchorParams.ObjectFlags = RF_Transient;
                AActor* Anchor = Level->SpawnActor<AActor>(AActor::StaticClass(), AnchorParams);
                USceneComponent* Root = NewObject<USceneComponent>(Anchor, NAME_None, RF_Transient);
                Anchor->SetRootComponent(Root);
                Anchor->AddInstanceComponent(Root);
                Root->SetMobility(Parent->Mobility);
                Root->RegisterComponent();
                Root->SetWorldTransform(Parent->GetComponentTransform());
                SetEditable(Anchor, false);
                if (FBoolProperty* Listed = FindFProperty<FBoolProperty>(
                        AActor::StaticClass(), TEXT("bListedInSceneOutliner")))
                    Listed->SetPropertyValue_InContainer(Anchor, false);
                Actor->AttachToComponent(Root, FAttachmentTransformRules::KeepWorldTransform);
                Entry.Anchor = Anchor;
            }
        Actor->SetActorLocationAndRotation(Entry.At, Entry.Turn);
        if (ANote* Note = Cast<ANote>(Actor))
            Note->Text = Entry.ClassPath;
        ForEachObjectWithOuter(Actor, &LiveObject, true);
        Entry.Actor = Actor;
        Entry.Shown = Entry.At;
        if (const FString* Key = EntryKeyOf(Actor))
            StateTracker.DiffSingleActor(CaptureActorSnapshot(*Key, Entry, Actor), true);
    }
}

FP4GameMirror::FEntry* FP4GameMirror::EntryOf(const AActor* Actor)
{
    if (!Actor)
        return nullptr;
    for (auto& Item : Entries)
        if (Item.Value.Actor.Get() == Actor)
            return &Item.Value;
    return nullptr;
}

const FString* FP4GameMirror::EntryKeyOf(const AActor* Actor) const
{
    if (!Actor)
        return nullptr;
    for (const auto& Item : Entries)
        if (Item.Value.Actor.Get() == Actor)
            return &Item.Key;
    return nullptr;
}

FString FP4GameMirror::HandleOf(const AActor* Actor) const
{
    for (const auto& Item : Entries)
        if (Item.Value.Actor.Get() == Actor || Item.Value.LevelActor.Get() == Actor)
            return Item.Value.Handle;
    return FString();
}

void FP4GameMirror::OnSelection(UObject*)
{
    if (!GEditor || GEditor->GetSelectedActorCount() != 1)
        return;
    AActor* Actor = GEditor->GetSelectedActors()->GetTop<AActor>();
    const FEntry* Entry = EntryOf(Actor);
    if (Entry && !Entry->Handle.IsEmpty() && Entry->Actor.Get() == Actor)
        PullFields(Actor, Entry->Handle);
}

void FP4GameMirror::PullFields(AActor* Actor, const FString& Handle)
{
    TArray<FProperty*> Fields;
    for (TFieldIterator<FProperty> It(Actor->GetClass()); It && Fields.Num() < 200; ++It)
        if (SyncableProperty(*It) && !It->IsA<FObjectPropertyBase>())
            Fields.Add(*It);
    if (!Fields.Num())
        return;
    FString List;
    for (const FProperty* Field : Fields)
        List += LuaText(Field->GetName()) + TEXT(",");
    const TWeakObjectPtr<AActor> Weak = Actor;
    Link.Eval(
        FString::Printf(
            TEXT(
                "local a = handle(%s) if not a then return nil end local out = {} "
                "for i, n in ipairs({%s}) do local v, why = reflection.get(a, n) if v == nil and why then v = reflection.get_text(a, n) end out[i] = {n, v} end "
                "return out"),
            *LuaText(Handle), *List),
        [this, Weak, Guard = TWeakPtr<uint8>(Lifetime)](const FP4GameReply& Reply)
        {
            if (!Guard.IsValid())
                return;
            AActor* Target = Weak.Get();
            const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
            if (!Target || !Reply.bOk || !Reply.Value || !Reply.Value->TryGetArray(Rows))
                return;
            TGuardValue<bool> Applying(bApplying, true);
            FKeepClean Keep(Target->GetWorld());
            for (const auto& Row : *Rows)
            {
                const TArray<TSharedPtr<FJsonValue>>* Cells = nullptr;
                if (!Row->TryGetArray(Cells) || Cells->Num() < 2 || (*Cells)[1]->IsNull())
                    continue;
                FProperty* Field = Target->GetClass()->FindPropertyByName(*(*Cells)[0]->AsString());
                if (Field)
                    FJsonObjectConverter::JsonValueToUProperty(
                        (*Cells)[1], Field, Field->ContainerPtrToValuePtr<void>(Target), 0, 0);
            }
            if (const FString* Key = EntryKeyOf(Target))
                if (const FEntry* Entry = Entries.Find(*Key))
                    StateTracker.DiffSingleActor(CaptureActorSnapshot(*Key, *Entry, Target), true);
        });
}

void FP4GameMirror::OnObjectTransacted(UObject* Object, const FTransactionObjectEvent& Event)
{
    if (bApplying || !Object)
        return;
    if (UMaterialInstance* Material = Cast<UMaterialInstance>(Object))
    {
        if (Event.GetEventType() == ETransactionObjectEventType::Finalized ||
            Event.GetEventType() == ETransactionObjectEventType::UndoRedo)
            SyncMaterialInstanceParameters(Material);
        return;
    }
    AActor* Actor = Cast<AActor>(Object);
    if (!Actor)
        Actor = Object->GetTypedOuter<AActor>();
    if (!Actor || !EntryOf(Actor))
        return;
    ForEachObjectWithOuter(Actor, &LiveObject, true);
    if (Event.GetEventType() == ETransactionObjectEventType::Finalized)
    {
        PendingTxId = Event.GetTransactionId().ToString(EGuidFormats::Digits);
        TransactedActors.Add(Actor);
    }
}

void FP4GameMirror::FlushPendingTransaction()
{
    if (TransactedActors.Num() == 0)
        return;
    ChangeDocument Doc;
    for (const TWeakObjectPtr<AActor>& WeakActor : TransactedActors)
    {
        AActor* Actor = WeakActor.Get();
        if (!Actor)
            continue;
        const FString* Key = EntryKeyOf(Actor);
        const FEntry* Entry = Key ? Entries.Find(*Key) : nullptr;
        if (!Key || !Entry || Entry->bPendingSpawn)
            continue;
        const ActorSnapshot Next = CaptureActorSnapshot(*Key, *Entry, Actor);
        ChangeDocument Part = StateTracker.DiffSingleActor(Next, true);
        for (auto& A : Part.Adds) Doc.Adds.push_back(MoveTemp(A));
        for (auto& C : Part.Changes) Doc.Changes.push_back(MoveTemp(C));
    }
    const FString TxId = PendingTxId;
    TransactedActors.Reset();
    PendingTxId.Empty();
    if (!Doc.Empty())
        SendChangeDocument(Doc, TxId, false);
}

void FP4GameMirror::FlushDragPreview(double Now)
{
    if (DragPreviewActors.Num() == 0 || Now < NextDragPreview)
        return;
    NextDragPreview = Now + DragPreviewInterval;
    ChangeDocument Doc;
    for (const TWeakObjectPtr<AActor>& WeakActor : DragPreviewActors)
    {
        AActor* Actor = WeakActor.Get();
        if (!Actor)
            continue;
        const FString* Key = EntryKeyOf(Actor);
        const FEntry* Entry = Key ? Entries.Find(*Key) : nullptr;
        if (!Key || !Entry || Entry->bPendingSpawn)
            continue;
        const ActorSnapshot Next = CaptureActorSnapshot(*Key, *Entry, Actor);
        ChangeDocument Part = StateTracker.DiffSingleActor(Next, false); // preview only; do not commit baseline
        for (auto& A : Part.Adds) Doc.Adds.push_back(MoveTemp(A));
        for (auto& C : Part.Changes) Doc.Changes.push_back(MoveTemp(C));
    }
    DragPreviewActors.Reset();
    if (!Doc.Empty())
        SendChangeDocument(Doc, TEXT("preview"), true);
}

void FP4GameMirror::OnUndoTransaction(const FTransactionContext& Context, bool bSucceeded)
{
    OriginalPresentation(true);
    if (!bSucceeded)
        return;
    WithdrawTransaction(Context.TransactionId.ToString(EGuidFormats::Digits));
}

void FP4GameMirror::OnRedoTransaction(const FTransactionContext& Context, bool bSucceeded)
{
    OriginalPresentation(true);
    if (!bSucceeded)
        return;
    const FString TxId = Context.TransactionId.ToString(EGuidFormats::Digits);
    const std::string JsonUtf8 = Ledger.JsonForRedo(TCHAR_TO_UTF8(*TxId));
    if (JsonUtf8.empty())
        return;
    const FString JsonText = UTF8_TO_TCHAR(JsonUtf8.c_str());
    Link.Call(
        TEXT("changes.apply"), {FP4GameLink::Text(JsonText), MakeShared<FJsonValueBoolean>(true)},
        [this, TxId, JsonUtf8, Guard = TWeakPtr<uint8>(Lifetime)](const FP4GameReply& Reply)
        {
            if (!Guard.IsValid() || !Reply.bOk || !Reply.Value)
                return;
            FString Handle;
            if (Reply.Value->TryGetString(Handle) && !Handle.IsEmpty())
                Ledger.RecordApplied(TCHAR_TO_UTF8(*TxId), JsonUtf8, TCHAR_TO_UTF8(*Handle));
        },
        true);
}

void FP4GameMirror::SyncMaterialInstanceParameters(UMaterialInstance* Material)
{
    if (!Material)
        return;
    ChangeDocument Doc;
    for (const auto& Item : Entries)
    {
        AActor* Actor = Item.Value.Actor.Get();
        if (!Actor)
            continue;
        TInlineComponentArray<UPrimitiveComponent*> Primitives;
        Actor->GetComponents(Primitives);
        for (UPrimitiveComponent* Prim : Primitives)
        {
            const int32 NumMats = Prim->GetNumMaterials();
            for (int32 Slot = 0; Slot < NumMats; ++Slot)
            {
                if (Prim->GetMaterial(Slot) != Material)
                    continue;
                ChangeEntry Ch;
                Ch.Target = !Item.Value.AddedName.IsEmpty()
                    ? ChangeTarget::ByAdded(TCHAR_TO_UTF8(*Item.Value.AddedName), TCHAR_TO_UTF8(*Prim->GetName()))
                    : ChangeTarget::ActorComponent(TCHAR_TO_UTF8(*CurrentMapPackage()),
                          TCHAR_TO_UTF8(*Item.Value.LevelName),
                          TCHAR_TO_UTF8(*(!Item.Value.ActorName.IsEmpty() ? Item.Value.ActorName : Actor->GetName())),
                          TCHAR_TO_UTF8(*Prim->GetName()));
                const std::string SlotPrefix = "MaterialParameters[" + std::to_string(Slot) + "].";
                for (const FScalarParameterValue& Scalar : Material->ScalarParameterValues)
                    Ch.Set[SlotPrefix + "Scalar." + TCHAR_TO_UTF8(*Scalar.ParameterInfo.Name.ToString())] =
                        ChangeValue::Number(Scalar.ParameterValue);
                for (const FVectorParameterValue& Vec : Material->VectorParameterValues)
                    Ch.Set[SlotPrefix + "Vector." + TCHAR_TO_UTF8(*Vec.ParameterInfo.Name.ToString())] =
                        ChangeValue::LinearColor(
                            Vec.ParameterValue.R, Vec.ParameterValue.G, Vec.ParameterValue.B, Vec.ParameterValue.A);
                for (const FTextureParameterValue& Tex : Material->TextureParameterValues)
                    Ch.Set[SlotPrefix + "Texture." + TCHAR_TO_UTF8(*Tex.ParameterInfo.Name.ToString())] =
                        Tex.ParameterValue ? ChangeValue::String(TCHAR_TO_UTF8(*Tex.ParameterValue->GetPathName()))
                                           : ChangeValue::Null();
                if (!Ch.Set.empty())
                    Doc.Changes.push_back(MoveTemp(Ch));
            }
        }
    }
    if (!Doc.Empty())
        SendChangeDocument(Doc, FString(), false);
}

void FP4GameMirror::OnPropertyChanged(UObject* Object, FPropertyChangedEvent& Event)
{
    if (bApplying || !Object)
        return;
    if (UMaterialInstance* Material = Cast<UMaterialInstance>(Object))
    {
        SyncMaterialInstanceParameters(Material);
        return;
    }
    AActor* Actor = Cast<AActor>(Object);
    if (!Actor)
        Actor = Object->GetTypedOuter<AActor>();
    const FString* Key = EntryKeyOf(Actor);
    FEntry* Entry = Key ? Entries.Find(*Key) : nullptr;
    if (!Entry)
        return;
    ForEachObjectWithOuter(Actor, &LiveObject, true);
    if (Entry->bPendingSpawn)
        return;
    if (Event.ChangeType == EPropertyChangeType::Interactive)
    {
        DragPreviewActors.Add(Actor);
        return;
    }
    // Non-transactional property change: diff actor + all components immediately.
    if (!GIsTransacting)
    {
        const ActorSnapshot Next = CaptureActorSnapshot(*Key, *Entry, Actor);
        const ChangeDocument Doc = StateTracker.DiffSingleActor(Next, true);
        if (!Doc.Empty())
            SendChangeDocument(Doc, FString(), false);
    }
}

void FP4GameMirror::OnActorMoved(AActor* Actor)
{
    if (bApplying || !Actor)
        return;
    const FString* Key = EntryKeyOf(Actor);
    FEntry* Entry = Key ? Entries.Find(*Key) : nullptr;
    if (!Entry)
        return;
    const FVector At = Actor->GetActorLocation();
    const FRotator Turn = Actor->GetActorRotation();
    Entry->MovedByUser = FPlatformTime::Seconds();
    Entry->At = Entry->Shown = At;
    Entry->Turn = Turn;
    if (Entry->bPendingSpawn)
        return;
    const ActorSnapshot Next = CaptureActorSnapshot(*Key, *Entry, Actor);
    const ChangeDocument Doc = StateTracker.DiffSingleActor(Next, true);
    if (!Doc.Empty())
        SendChangeDocument(Doc, FString(), false);
}

void FP4GameMirror::SetPlayContent(const TArray<FString>& Packages)
{
    PlayPackages = TSet<FString>(Packages);
    bHasPlayContent = true;
}

FString FP4GameMirror::NotInPlay(const AActor* Actor) const
{
    if (!bHasPlayContent || !IsValid(Actor))
        return FString();
    TArray<const UObject*> Used;
    const UClass* Class = Actor->GetClass();
    Used.Add(Class->ClassGeneratedBy ? static_cast<const UObject*>(Class->ClassGeneratedBy) : Class);
    TInlineComponentArray<UActorComponent*> Components;
    Actor->GetComponents(Components);
    for (const UActorComponent* Comp : Components)
    {
        if (const UStaticMeshComponent* SM = Cast<UStaticMeshComponent>(Comp))
        {
            Used.Add(SM->GetStaticMesh());
            for (int32 Slot = 0; Slot < SM->GetNumMaterials(); ++Slot)
                Used.Add(SM->GetMaterial(Slot));
        }
    }
    for (const UObject* Object : Used)
    {
        if (!Object)
            continue;
        const FString Package = Object->GetOutermost()->GetName();
        if (!P4IsContentPackage(Package) || PlayPackages.Contains(Package) ||
            P4IsGamePreviewGameSource(const_cast<UObject*>(Object)))
            continue;
        return FPackageName::GetShortName(Package);
    }
    return FString();
}

void FP4GameMirror::OnActorAdded(AActor* Actor)
{
    if (bApplying || !Actor || Actor->bIsEditorPreviewActor || Actor->GetLevel() != LiveLevel.Get() || GIsTransacting)
        return;
    Actor->SetFlags(RF_Transient);
    ForEachObjectWithOuter(Actor, &LiveObject, true);
    const FString EditorKey = FString::Printf(TEXT("editor:%u"), Actor->GetUniqueID());
    FEntry& Placed = Entries.FindOrAdd(EditorKey);
    Placed.Actor = Actor;
    Placed.ClassPath = Actor->GetClass()->GetPathName();
    Placed.AddedName = UTF8_TO_TCHAR(StateTracker.AllocateAddName("actor").c_str());
    Placed.bAsked = Placed.bUserPlaced = true;
    Placed.bPendingSpawn = true;
    Placed.bOrdinary = !GameClass(Actor->GetClass());
    Placed.EditorFolder = Actor->GetFolderPath() == FName(TEXT("Game (live)")) ? NAME_None : Actor->GetFolderPath();
}

void FP4GameMirror::SpawnPlaced(const FString& EditorKey, FEntry& Placed)
{
    AActor* Actor = Placed.Actor.Get();
    if (!Actor || Owner.IsEmpty())
        return;
    // Actor factories assign their mesh after spawning; wait until it is set on StaticMeshActor.
    if (const AStaticMeshActor* Static = Cast<AStaticMeshActor>(Actor))
    {
        const UStaticMeshComponent* Component = Static->GetStaticMeshComponent();
        if (!Component || !Component->GetStaticMesh())
            return;
    }
    const FString Missing = NotInPlay(Actor);
    if (!Missing.IsEmpty())
    {
        Placed.bPendingSpawn = false;
        Toast(Missing + TEXT(" is not in the game yet. Press Play again to send it."));
        return;
    }
    Placed.At = Placed.Shown = Actor->GetActorLocation();
    Placed.Turn = Actor->GetActorRotation();
    Placed.bPendingSpawn = false;

    const ActorSnapshot Snap = CaptureActorSnapshot(EditorKey, Placed, Actor);
    const ChangeDocument Doc = StateTracker.DiffSingleActor(Snap, true);
    if (!Doc.Empty())
        SendChangeDocument(Doc, FString(), false);
}

void FP4GameMirror::OnActorDeleted(AActor* Actor)
{
    if (bApplying || GIsTransacting || !Actor)
        return;
    const FString* Key = EntryKeyOf(Actor);
    FEntry* Entry = Key ? Entries.Find(*Key) : nullptr;
    if (!Entry)
        return;
    const ChangeTarget Target = TargetForEntry(*Entry);
    if (Entry->LevelActor.Get() == Actor)
        Entry->LevelActor.Reset();
    if (Entry->Actor.Get() == Actor)
        Entry->Actor.Reset();
    if (Target.Empty())
        return;
    ChangeDocument Doc;
    ChangeEntry Rm;
    Rm.Target = Target;
    Rm.Remove = true;
    Doc.Changes.push_back(MoveTemp(Rm));
    SendChangeDocument(Doc, FString(), false);
}
