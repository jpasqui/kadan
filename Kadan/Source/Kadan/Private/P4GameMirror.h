#pragma once
#include "CoreMinimal.h"
#include "UObject/WeakObjectPtr.h"
#include "P4MapKitCore/change_format.h"

class AActor;
class FP4GameLink;
class UObject;
class UWorld;
class ULevel;
class UTransBuffer;
struct FPropertyChangedEvent;
class FTransactionObjectEvent;

// Generic transaction-driven live bridge. Mirrors running-game actors in a transient editor level
// and syncs all actor, component, material-parameter, and placement edits through Tsuchi's unified
// `changes.apply` / `changes.withdraw` service.
class KADAN_API FP4GameMirror
{
public:
    explicit FP4GameMirror(FP4GameLink& InLink, const FString& InOwner = FString());
    ~FP4GameMirror();

    void Tick(double Now);
    void Attach(UWorld* InWorld);
    void Clear();
    bool CanKeepSimulationChanges() const;
    int32 KeepSimulationChanges();
    int32 Count() const { return Entries.Num(); }
    int32 Missing() const { return MissingClasses.Num(); }

    // The game handle of an actor in the level: a live copy, or a level actor with the game's placement number.
    FString HandleOf(const AActor* Actor) const;
    // The creator packages this Play sent to the game.
    void SetPlayContent(const TArray<FString>& Packages);
    // The short name of the first creator asset the actor needs that this Play did not send, or empty.
    FString NotInPlay(const AActor* Actor) const;

    // Registers a live-cooked versioned asset alias (/Game/Mods/_live/<mod>/<asset>_vN) and updates live refs.
    void RegisterLiveAssetAlias(const FString& SourceObjectPath, const FString& LiveObjectPath);
    // Respawns live actors of a changed Blueprint class after a live cook completes.
    void RespawnBlueprintActors(const FString& SourceClassPath, const FString& LiveClassPath);

private:
    friend class FP4GameMirrorEditsTest;
    struct FEntry
    {
        FString Handle, Kind, ClassPath;
        FString AddedName;     // non-empty for actors spawned via unified `add`
        FString LevelName;     // sublevel package leaf (empty for persistent level)
        FString ActorName;     // game actor name in level
        FString PlacementList; // game placement list package path when placement-driven
        uint64 Placement = 0;
        FVector At = FVector::ZeroVector, Shown = FVector::ZeroVector;
        FRotator Turn = FRotator::ZeroRotator;
        TWeakObjectPtr<AActor> Actor;      // the live copy, when one is spawned
        TWeakObjectPtr<AActor> Anchor;     // transient parent, preserving an attached original's coordinate space
        TWeakObjectPtr<AActor> LevelActor; // the level's own actor for it
        bool bAsked = false;
        bool bUserPlaced = false;
        bool bOrdinary = false, bPendingSpawn = false;
        bool bCooked = false; // already in the cooked world; never owned by preview cleanup
        FName EditorFolder;
        double MovedByUser = 0;
    };

    void Query();
    void AskClasses();
    void Place(FEntry& Entry);
    void Spawn(FEntry& Entry);
    void SpawnPlaced(const FString& EditorKey, FEntry& Entry);
    void BindCookedActors();
    bool BindCookedActor(AActor* Original, const FString& Handle, const FVector& At, const FRotator& Turn,
        const FString& InLevelName = FString());
    void Forget(FEntry& Entry);
    void OnSelection(UObject* Selection);
    void OnObjectTransacted(UObject* Object, const FTransactionObjectEvent& Event);
    void OnPropertyChanged(UObject* Object, FPropertyChangedEvent& Event);
    void OnActorMoved(AActor* Actor);
    void OnActorAdded(AActor* Actor);
    void OnActorDeleted(AActor* Actor);
    void OnUndoTransaction(const struct FTransactionContext& Context, bool bSucceeded);
    void OnRedoTransaction(const struct FTransactionContext& Context, bool bSucceeded);
    void FlushPendingTransaction();
    void FlushDragPreview(double Now);
    void SendChangeDocument(const P4MapKit::Changes::ChangeDocument& Doc, const FString& TxId, bool bPreview = false);
    void WithdrawTransaction(const FString& TxId);
    void WithdrawPreviewBatch();
    void SyncMaterialInstanceParameters(class UMaterialInstance* Material);
    P4MapKit::Changes::ActorSnapshot CaptureActorSnapshot(const FString& EntryKey, const FEntry& Entry, AActor* Actor) const;
    P4MapKit::Changes::ChangeTarget TargetForEntry(const FEntry& Entry) const;
    FString CurrentMapPackage() const;
    void PullFields(AActor* Actor, const FString& Handle);
    void OriginalPresentation(bool bPreview);
    FEntry* EntryOf(const AActor* Actor);
    const FString* EntryKeyOf(const AActor* Actor) const;

    FP4GameLink& Link;
    FString Owner;
    FString GameWorldPath;
    bool bWaiting = false, bClassesWaiting = false, bApplying = false;
    double NextQuery = 0;
    bool bBindCooked = false, bCookedWaiting = false;
    double NextCookedBind = 0;
    int32 CookedBindCursor = 0, CookedBindPasses = 0, CookedQueryCursor = 0;
    TWeakObjectPtr<UWorld> World;
    TWeakObjectPtr<ULevel> LiveLevel, PreviousLevel;
    struct FOriginal
    {
        TWeakObjectPtr<AActor> Actor;
        bool bEditable = true, bHidden = false;
    };
    TArray<FOriginal> Originals;
    // Pending UDP replies must not touch a stopped or destroyed mirror.
    TSharedPtr<uint8> Lifetime = MakeShared<uint8>(0);
    TWeakObjectPtr<UTransBuffer> Transactions;
    TMap<FString, FEntry> Entries;
    TSet<FString> MissingClasses;
    TSet<FString> PlayPackages;
    bool bHasPlayContent = false;

    // Generic state diffing, transaction undo/redo ledger, and live asset path registry.
    P4MapKit::Changes::LiveStateTracker StateTracker;
    P4MapKit::Changes::TransactionLedger Ledger;
    P4MapKit::Changes::LiveAssetRegistry LiveAssets;
    FString PendingTxId;
    TSet<TWeakObjectPtr<AActor>> TransactedActors;
    TSet<TWeakObjectPtr<AActor>> DragPreviewActors;
    FString PreviewBatchHandle;
    double NextDragPreview = 0;
    uint64 FallbackTxSeq = 0;

    FDelegateHandle SelectionHandle, TransactedHandle, PropertyHandle, MovedHandle, AddedHandle, DeletedHandle;
    FDelegateHandle BeforeUndoHandle, UndoHandle, RedoHandle, PreSaveHandle, PostSaveHandle;
};
