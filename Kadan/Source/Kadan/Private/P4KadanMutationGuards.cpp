#include "P4KadanReadOnly.h"
#include "P4Common.h"
#include "P4GamePaths.h"
#include "P4GameReplacement.h"
#include "P4KadanTestSeams.h"
#include "P4OriginalImportSave.h"
#include "P4CreatorSource.h"
#include "P4OriginalRecord.h"
#include "P4NativeHash.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "P4CreatorMaterialFactories.h"
#include "AssetRegistryModule.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Animation/AnimSequence.h"
#include "P4RecoveredParticleSystem.h"
#include "Particles/ParticleSystem.h"
#include "Particles/TypeData/ParticleModuleTypeDataGpu.h"
#include "Distributions/DistributionFloat.h"
#include "Distributions/DistributionVector.h"
#include "Engine/Blueprint.h"
#include "Editor.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "HAL/PlatformFilemanager.h"
#include "Misc/App.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/UObjectThreadContext.h"
#include "UObject/MetaData.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "Widgets/Notifications/SNotificationList.h"

bool P4RecordKnownGameSource(UObject* Asset, const FString& OriginalPackage, bool Proxy);

namespace P4Kadan
{
namespace
{
bool Installed = false;
int32 BlueprintEditSuppressDepth = 0;
#if P4_KADAN_TEST_SEAMS
FP4KadanCopyTestSeams CopyTestSeams;
FString CopyCompletionFailurePackage;
#endif
FDelegateHandle Loaded, Saved, Added, Modified, PreModified, Changed, Ticking;
TSet<FName> CheckedLegacyFiles;
TArray<FString> Messages;
bool Capturing = false;

// The keys Kadan's import keeps with a game asset to say where it came from.
const TCHAR* const ProvenanceKeys[] = {TEXT("P4OriginalRecord"), TEXT("P4NativeTextureBaseline"),
    TEXT("P4NativeMeshBaseline"), TEXT("P4NativeObjectBaseline"), TEXT("P4NativeObjectValuesNotHeld"),
    TEXT("P4NativeLevelBaseline"), TEXT("P4NativeLevelImported"), TEXT("P4NativeLevelLighting"),
    TEXT("P4NativeLevelRunLines"), TEXT("P4GameRows"), TEXT("P4MaterialInstanceNativeSourceV1")};

FString FileOf(FName Package)
{
    FString File;
    if (!FPackageName::DoesPackageExist(Package.ToString(), nullptr, &File))
        return FString();
    return FPaths::ConvertRelativePathToFull(File);
}

// Earlier versions of Kadan marked the file of every game asset they locked read-only and wrote the
// registry tag P4KadanReadOnly. Clear any stale OS read-only attribute left on those files.
void ClearLegacyFileMark(const FAssetData& Asset)
{
    static const FName PreviousLockTag(TEXT("P4KadanReadOnly"));
    FString Mark;
    if (CheckedLegacyFiles.Contains(Asset.PackageName) || !Asset.GetTagValue(PreviousLockTag, Mark) ||
        Mark != TEXT("1"))
        return;
    const FString File = FileOf(Asset.PackageName);
    if (File.IsEmpty())
        return;
    IPlatformFile& Files = FPlatformFileManager::Get().GetPlatformFile();
    if (!Files.IsReadOnly(*File) || Files.SetReadOnly(*File, false))
        CheckedLegacyFiles.Add(Asset.PackageName);
}

// Package-copy paths can carry the game's source keys, naming the old package. Keep those
// keys as copy provenance rather than an original record with the wrong identity. Ordinary
// engine DuplicateAsset does not copy this metadata; positive creator-source qualification
// at export must also cover that path.
bool ForgetCopiedSource(UObject* Asset)
{
    UPackage* Package = Asset->GetOutermost();
    UMetaData* Meta = Package->GetMetaData();
    bool Copy = false;
    for (const TCHAR* Key : ProvenanceKeys)
    {
        const FString Text = Meta->GetValue(Asset, Key);
        TSharedPtr<FJsonObject> Json;
        FString Named;
        if (!Text.IsEmpty() && P4ParseJson(Text, Json) && Json->TryGetStringField(TEXT("package"), Named) &&
            !Named.IsEmpty() && Named != Package->GetName())
            Copy = true;
    }
    if (!Copy)
        return false;
    TSharedPtr<FJsonObject> Source = MakeShared<FJsonObject>();
    Source->SetNumberField(TEXT("format"), 1);
    Source->SetStringField(TEXT("kind"), TEXT("copied-game-asset"));
    TSharedPtr<FJsonObject> Records = MakeShared<FJsonObject>();
    for (const TCHAR* Key : ProvenanceKeys)
    {
        const FString Value = Meta->GetValue(Asset, Key);
        // Preserve literal custody presence, including malformed empty text. A
        // copied history is evidence, never fresh original import authority.
        if (!Value.IsEmpty() ||
            (FCString::Strcmp(Key, TEXT("P4MaterialInstanceNativeSourceV1")) == 0 && Meta->HasValue(Asset, Key)))
            Records->SetStringField(Key, Value);
    }
    Source->SetObjectField(TEXT("source_records"), Records);
    FString Copied;
    FJsonSerializer::Serialize(Source.ToSharedRef(), TJsonWriterFactory<>::Create(&Copied));
    Meta->SetValue(Asset, TEXT("P4KadanCopiedGameAsset"), *Copied);
    for (const TCHAR* Key : ProvenanceKeys)
        Meta->RemoveValue(Asset, Key);
    Package->SetDirtyFlag(true);
    UE_LOG(LogTemp, Display,
        TEXT("Kadan: %s is a copy that still contains the game's data. Copying it does not make it creator source."),
        *Package->GetName());
    return true;
}

// The game's values this engine has no place for (P4StockTags.h) and the native data the game's classes
// write after their properties (P4GameNativeTails.h) are kept as editor-only package metadata on the
// original's objects. Unreal's Duplicate copies the objects without their package's metadata, so a copy
// lost them and its cook was no longer the game's. A copy made from a loaded game original gets them once,
// from that original, with the original's own objects named as the copy's.
// A particle system's native custody (P4RecoveredParticleSystem.h) goes with them when the original's is bound.
const TCHAR* const CarriedKeys[] = {
    TEXT("P4GameStockTags"), TEXT("P4GameNativeTail"), TEXT("P4OriginalParticleCutoutCustody")};

// Text with every whole reference to From (the path itself, or a path inside it) naming To instead.
FString Renamed(const FString& Text, const FString& From, const FString& To)
{
    FString Out;
    int32 At = 0;
    for (int32 Found; (Found = Text.Find(From, ESearchCase::CaseSensitive, ESearchDir::FromStart, At)) != INDEX_NONE;)
    {
        const int32 End = Found + From.Len();
        const TCHAR Next = End < Text.Len() ? Text[End] : TCHAR(0);
        const bool Whole = !FChar::IsIdentifier(Next) && Next != TCHAR('/');
        Out += Text.Mid(At, Found - At) + (Whole ? To : From);
        At = End;
    }
    return Out + Text.Mid(At);
}

// A loaded game original: its record names its own package.
bool LoadedOriginal(UObject* Object)
{
    FP4OriginalRecord Record;
    FString Error;
    return Object && P4IsContentPackageIgnoringCase(Object->GetOutermost()->GetName()) &&
        P4ReadOriginalRecord(Object, Record, Error) && Record.Package == Object->GetOutermost()->GetName();
}

bool HasCarriedData(UObject* Asset)
{
    UMetaData* Meta = Asset->GetOutermost()->GetMetaData();
    TArray<UObject*> Objects;
    GetObjectsWithOuter(Asset, Objects, true);
    Objects.Add(Asset);
    for (UObject* Object : Objects)
        for (const TCHAR* Key : CarriedKeys)
            if (Meta->HasValue(Object, Key))
                return true;
    return false;
}

// The reflected values of an object and of everything inside it, by place below the asset, with the
// asset's own path read as As.
TArray<FString> Content(UObject* Asset, const FString& As)
{
    TArray<UObject*> Objects;
    GetObjectsWithOuter(Asset, Objects, true);
    Objects.Add(Asset);
    const FString Path = Asset->GetPathName();
    TArray<FString> Out;
    for (UObject* Object : Objects)
    {
        const FString Place = Object->GetClass()->GetPathName() + TEXT(" ") + Renamed(Object->GetPathName(), Path, As);
        for (TFieldIterator<FProperty> It(Object->GetClass()); It; ++It)
        {
            if (It->HasAnyPropertyFlags(CPF_Transient | CPF_DuplicateTransient | CPF_NonPIEDuplicateTransient))
                continue;
            // What a particle system builds from its modules (a GPU emitter's data, the baked tables of its
            // distributions) is the engine's on a copy and the game's on the original: what it is built from is compared.
            if (Object->IsA<UParticleModuleTypeDataGpu>() &&
                (It->GetFName() == TEXT("ResourceData") || It->GetFName() == TEXT("EmitterInfo")))
                continue;
            if (Object->IsA<UDistribution>() && It->GetFName() == TEXT("bBakedDataSuccesfully"))
                continue;
            const FStructProperty* Struct = CastField<FStructProperty>(*It);
            const FProperty* Source = Struct &&
                    (Struct->Struct == FRawDistributionFloat::StaticStruct() ||
                        Struct->Struct == FRawDistributionVector::StaticStruct())
                ? Struct->Struct->FindPropertyByName(TEXT("Distribution"))
                : nullptr;
            for (int32 Index = 0; Index < It->ArrayDim; ++Index)
            {
                FString Value;
                const void* At = It->ContainerPtrToValuePtr<void>(Object, Index);
                if (Source)
                    Source->ExportTextItem(Value, Source->ContainerPtrToValuePtr<void>(At), nullptr, Object, PPF_None);
                else
                    It->ExportTextItem(Value, At, nullptr, Object, PPF_None);
                Out.Add(Place + TEXT(" ") + It->GetName() + TEXT(" ") + Renamed(Value, Path, As));
            }
        }
    }
    Out.Sort();
    return Out;
}

// Fingerprint every carried key, including its object/class and literal presence. The copy's own
// lineage is separate from these values; changing/removing any payload invalidates it.
bool CarriedDigest(UObject* Asset, FString& Digest)
{
    UMetaData* Meta = Asset->GetOutermost()->GetMetaData();
    TArray<UObject*> Objects;
    GetObjectsWithOuter(Asset, Objects, true);
    Objects.Add(Asset);
    TArray<FString> Rows;
    const auto Part = [](const FString& Text) { return FString::FromInt(Text.Len()) + TEXT(":") + Text; };
    for (UObject* Object : Objects)
        for (const TCHAR* Key : CarriedKeys)
            if (Meta->HasValue(Object, Key))
                Rows.Add(Part(Object->GetPathName(Asset)) + Part(Object->GetClass()->GetPathName()) + Part(Key) +
                    Part(Meta->GetValue(Object, Key)));
    if (!Rows.Num())
        return false;
    if (Meta->HasValue(Asset, TEXT("P4CopiedParticleCustodyFrom")))
        Rows.Add(Part(TEXT("P4CopiedParticleCustodyFrom")) +
            Part(Meta->GetValue(Asset, TEXT("P4CopiedParticleCustodyFrom"))));
    Rows.Sort([](const FString& A, const FString& B) { return A.Compare(B, ESearchCase::CaseSensitive) < 0; });
    FString Text;
    for (const FString& Row : Rows)
        Text += Part(Row);
    return P4HashUtf8(Text, Digest);
}

// A saved copy can supply its values after the original has unloaded. Mere metadata presence is
// insufficient: require the copy's complete payload seal, its own identity, and retained original
// identity. This is copy history, never authority for an original import or creator-source admission.
bool CopyDonor(UObject* Asset, FString& Origin, FString& OriginDigest, TSharedPtr<FJsonObject>& Records)
{
    UMetaData* Meta = Asset->GetOutermost()->GetMetaData();
    if (Meta->HasValue(Asset, TEXT("P4KadanCopiedGameDataFailure")))
        return false;
    if (LoadedOriginal(Asset))
    {
        Origin = Asset->GetOutermost()->GetName();
        Records = MakeShared<FJsonObject>();
        for (const TCHAR* Key : ProvenanceKeys)
            if (Meta->HasValue(Asset, Key))
                Records->SetStringField(Key, Meta->GetValue(Asset, Key));
        return CarriedDigest(Asset, OriginDigest);
    }
    TSharedPtr<FJsonObject> Lineage;
    double Format = 0;
    FString Kind, Package, Class, Expected, Actual;
    const TSharedPtr<FJsonObject>* Source = nullptr;
    if (!P4ParseJson(Meta->GetValue(Asset, TEXT("P4KadanCopiedGameAsset")), Lineage) || Lineage->Values.Num() != 8 ||
        !Lineage->TryGetNumberField(TEXT("format"), Format) || Format != 1 ||
        !Lineage->TryGetStringField(TEXT("kind"), Kind) || Kind != TEXT("copied-game-asset") ||
        !Lineage->TryGetStringField(TEXT("package"), Package) ||
        !P4ExactNativeString(Package, Asset->GetOutermost()->GetName()) ||
        !Lineage->TryGetStringField(TEXT("class"), Class) ||
        !P4ExactNativeString(Class, Asset->GetClass()->GetPathName()) ||
        !Lineage->TryGetStringField(TEXT("origin_package"), Origin) || !P4IsValidContentPackageIgnoringCase(Origin) ||
        Origin == Package || !Lineage->TryGetStringField(TEXT("origin_data_sha256"), OriginDigest) ||
        OriginDigest.Len() != 64 || !Lineage->TryGetStringField(TEXT("carried_data_sha256"), Expected) ||
        !CarriedDigest(Asset, Actual) || !P4ExactNativeString(Expected, Actual) ||
        !Lineage->TryGetObjectField(TEXT("source_records"), Source))
        return false;
    for (TCHAR C : OriginDigest)
        if (!(C >= TEXT('0') && C <= TEXT('9')) && !(C >= TEXT('a') && C <= TEXT('f')))
            return false;
    // Native copies retain the full original record. Legacy copies lacking this seal are not guessed
    // to be donors: make a new copy from the original, rather than silently dropping their values.
    FString OriginalText, OriginalPackage, OriginalClass, Owner;
    double OriginalFormat = 0;
    TSharedPtr<FJsonObject> Original;
    if (!(*Source)->TryGetStringField(TEXT("P4OriginalRecord"), OriginalText) || !P4ParseJson(OriginalText, Original) ||
        !Original->TryGetNumberField(TEXT("format"), OriginalFormat) || OriginalFormat != 2 ||
        !Original->TryGetStringField(TEXT("owner"), Owner) || Owner != TEXT("p4mapkit-original") ||
        !Original->TryGetStringField(TEXT("package"), OriginalPackage) ||
        !P4ExactNativeString(OriginalPackage, Origin) || !Original->TryGetStringField(TEXT("class"), OriginalClass) ||
        !P4ExactNativeString(OriginalClass, Class))
        return false;
    for (const auto& Pair : (*Source)->Values)
    {
        FString Value;
        bool Known = false;
        for (const TCHAR* Key : ProvenanceKeys)
            if (Pair.Key == Key)
                Known = true;
        if (!Known || !Pair.Value->TryGetString(Value))
            return false;
    }
    FString Intrinsic;
    if (P4HasIntrinsicGameSource(Asset, &Intrinsic) && !P4ExactNativeString(Intrinsic, Origin))
        return false;
    Records = *Source;
    return true;
}

// UE4's AssetCreated event has no source argument. Intrinsic origin narrows the source family where
// available; otherwise require one exact, loaded original or sealed copy. Never choose between two
// indistinguishable donors with different unreflected values, or an unsealed legacy copy. The initial
// payload seal joins equivalent copies even when native GPU object references were rebound per copy.
UObject* CopiedFrom(UObject* Asset, FString& Origin, FString& OriginDigest, TSharedPtr<FJsonObject>& Records)
{
    UPackage* Package = Asset->GetOutermost();
    if (LoadedOriginal(Asset) || HasCarriedData(Asset))
        return nullptr;
    FString Intrinsic;
    P4HasIntrinsicGameSource(Asset, &Intrinsic);
    // Source control may save a duplicate before publishing AssetCreated. Preserve the intrinsic
    // source route in that case; metadata-only discovery remains limited to newly made packages.
    if (Intrinsic.IsEmpty() && (!Package->IsDirty() || FPackageName::DoesPackageExist(Package->GetName())))
        return nullptr;
    TArray<UObject*> Candidates;
    GetObjectsOfClass(Asset->GetClass(), Candidates, false);
    UObject* Found = nullptr;
    bool Unsealed = false;
    const TArray<FString> Mine = Content(Asset, Asset->GetPathName());
    for (UObject* Candidate : Candidates)
    {
        if (Candidate == Asset || !Candidate->IsAsset() || !HasCarriedData(Candidate))
            continue;
        FString CandidateOrigin, CandidateDigest;
        TSharedPtr<FJsonObject> CandidateRecords;
        const bool Qualified = CopyDonor(Candidate, CandidateOrigin, CandidateDigest, CandidateRecords);
        if (Qualified && !Intrinsic.IsEmpty() && !P4ExactNativeString(Intrinsic, CandidateOrigin))
            continue;
        const TArray<FString> Theirs = Content(Candidate, Asset->GetPathName());
        // An original can lack unused default distribution objects made by Unreal's Duplicate. A
        // copy donor already contains those objects, so its complete content must match exactly.
        bool Matches = Mine.Num() == Theirs.Num();
        for (int32 Index = 0; Matches && Index < Mine.Num(); ++Index)
            Matches = P4ExactNativeString(Mine[Index], Theirs[Index]);
        if (!Matches && LoadedOriginal(Candidate))
        {
            Matches = !Theirs.FindByPredicate(
                [&](const FString& Line)
                {
                    return !Mine.ContainsByPredicate(
                        [&](const FString& Held) { return P4ExactNativeString(Line, Held); });
                });
        }
        if (!Matches)
            continue;
        if (!Qualified)
        {
            Unsealed = true;
            continue;
        }
        if (Found)
        {
            bool Equivalent = P4ExactNativeString(Origin, CandidateOrigin) &&
                P4ExactNativeString(OriginDigest, CandidateDigest);
            for (const TCHAR* Key : ProvenanceKeys)
            {
                FString Previous, Next;
                const bool Had = Records->TryGetStringField(Key, Previous),
                           Has = CandidateRecords->TryGetStringField(Key, Next);
                if (Had != Has || (Had && !P4ExactNativeString(Previous, Next)))
                    Equivalent = false;
            }
            if (Equivalent)
                continue;
            UE_LOG(LogTemp, Warning,
                TEXT(
                    "Kadan: the saved game values for %s cannot be verified: matching sources hold different values. Close the other source and duplicate again."),
                *Asset->GetPathName());
            return nullptr;
        }
        Found = Candidate;
        Origin = CandidateOrigin;
        OriginDigest = CandidateDigest;
        Records = CandidateRecords;
    }
    if (Unsealed)
    {
        UE_LOG(LogTemp, Warning,
            TEXT(
                "Kadan: the saved game values for %s cannot be verified. Make a fresh copy from the game original before duplicating this older or changed copy."),
            *Asset->GetPathName());
        return nullptr;
    }
    return Found;
}

bool CarryCopiedGameData(UObject* Asset)
{
    UPackage* Package = Asset->GetOutermost();
    FString Origin, OriginDigest;
    TSharedPtr<FJsonObject> Records;
    UObject* Original = CopiedFrom(Asset, Origin, OriginDigest, Records);
    if (!Original)
        return false;
    UPackage* Source = Original->GetOutermost();
    const FString From = Source->GetName();
    UMetaData* Meta = Package->GetMetaData();
    UMetaData* SourceMeta = Source->GetMetaData();
    // Every incomplete exit is an explicit export refusal, including a native refresh that already
    // touched derived state. Only complete validation below clears this mark.
    Meta->SetValue(
        Asset, TEXT("P4KadanCopiedGameDataFailure"), TEXT("The saved game values could not be completely copied."));
    TArray<UObject*> Theirs;
    GetObjectsWithOuter(Original, Theirs, true);
    Theirs.Add(Original);
    struct FCarry
    {
        UObject* Object;
        const TCHAR* Key;
        FString Text;
    };
    TArray<FCarry> Carry;
    const FString OldPath = Original->GetPathName(), NewPath = Asset->GetPathName();
    for (UObject* Object : Theirs)
    {
        TArray<const TCHAR*> Keys;
        for (const TCHAR* Key : CarriedKeys)
            if (SourceMeta->HasValue(Object, Key))
                Keys.Add(Key);
        if (!Keys.Num())
            continue;
        TArray<FName> Chain;
        for (UObject* At = Object; At != Original; At = At->GetOuter())
            Chain.Add(At->GetFName());
        UObject* Target = Asset;
        for (int32 Index = Chain.Num() - 1; Index >= 0 && Target; --Index)
            Target = StaticFindObjectFast(UObject::StaticClass(), Target, Chain[Index]);
        if (!Target || Target->GetClass() != Object->GetClass())
        {
            UE_LOG(LogTemp, Warning, TEXT("Kadan: %s has no matching %s; its kept game values could not be copied."),
                *Package->GetName(), *Object->GetPathName(Original));
            return false;
        }
        if (Keys.Contains(CarriedKeys[2]))
        {
            TArray<FString> Bound;
            FString Why;
            UParticleSystem* System = Cast<UParticleSystem>(Original);
            const bool BoundOriginal = LoadedOriginal(Original) && System &&
                P4OriginalParticleCutoutCacheKeys(System, Bound, Why);
            // CopyDonor already checked the exact metadata seal. The ordinary copied-custody parser,
            // module/input guards and native restoration must also succeed; a marker alone never suffices.
            const bool BoundCopy = !LoadedOriginal(Original) && System && P4IsCopiedParticleCustody(System) &&
                P4PrepareOriginalParticleState(System, Why);
            if (Object != Original || (!BoundOriginal && !BoundCopy))
            {
                UE_LOG(LogTemp, Warning, TEXT("Kadan: %s cannot carry the native particle data of %s: %s"),
                    *Package->GetName(), *From, *Why);
                return false;
            }
        }
        for (const TCHAR* Key : Keys)
        {
            FString Text = Renamed(SourceMeta->GetValue(Object, Key), OldPath, NewPath);
            Text.ReplaceInline(*(TEXT("\"package\":\"") + From + TEXT("\"")),
                *(TEXT("\"package\":\"") + Package->GetName() + TEXT("\"")), ESearchCase::CaseSensitive);
            Text.ReplaceInline(*(TEXT("\"object\":\"") + Original->GetName() + TEXT(".")),
                *(TEXT("\"object\":\"") + Asset->GetName() + TEXT(".")), ESearchCase::CaseSensitive);
            Carry.Add({Target, Key, MoveTemp(Text)});
        }
    }
    if (!Carry.Num())
        return false;
    TSharedPtr<FJsonObject> Lineage = MakeShared<FJsonObject>();
    Lineage->SetNumberField(TEXT("format"), 1);
    Lineage->SetStringField(TEXT("kind"), TEXT("copied-game-asset"));
    Lineage->SetObjectField(TEXT("source_records"), Records);
    Lineage->SetStringField(TEXT("package"), Package->GetName());
    Lineage->SetStringField(TEXT("class"), Asset->GetClass()->GetPathName());
    Lineage->SetStringField(TEXT("origin_package"), Origin);
    Lineage->SetStringField(TEXT("origin_data_sha256"), OriginDigest);
    const auto PublishHistory = [&]()
    {
        FString Text;
        auto Writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text);
        if (!FJsonSerializer::Serialize(Lineage.ToSharedRef(), Writer))
            return false;
        Meta->SetValue(Asset, TEXT("P4KadanCopiedGameAsset"), *Text);
        return true;
    };
    // Before the native refresh, preserve history without a donor seal. If a later GPU/cache refresh
    // fails after touching derived state, keep the complete custody so ordinary cook preparation still
    // validates/restores it. Removing it would let a partially rebuilt asset silently cook as ordinary data.
    if (!PublishHistory())
        return false;
    for (const FCarry& One : Carry)
        Meta->SetValue(One.Object, One.Key, *One.Text);
    if (SourceMeta->HasValue(Original, CarriedKeys[2]))
        Meta->SetValue(Asset, TEXT("P4CopiedParticleCustodyFrom"), *Origin);
    bool Completed = true;
    if (UParticleSystem* System = Cast<UParticleSystem>(Asset))
        if (P4IsCopiedParticleCustody(System))
        {
            int32 Restored = 0;
            FString Why;
            Completed = P4RebindCopiedParticleCustody(Cast<UParticleSystem>(Original), System, Why) &&
                P4RestoreOriginalParticleCutouts(System, Restored, Why);
            if (!Completed)
                UE_LOG(LogTemp, Warning, TEXT("Kadan: %s could not take the native particle data of %s: %s"),
                    *Package->GetName(), *From, *Why);
        }
#if P4_KADAN_TEST_SEAMS
    if (P4ExactNativeString(CopyCompletionFailurePackage, Package->GetName()))
    {
        CopyCompletionFailurePackage.Reset();
        Completed = false;
    }
#endif
    FString Digest;
    if (!Completed || !CarriedDigest(Asset, Digest))
    {
        UE_LOG(LogTemp, Warning,
            TEXT(
                "Kadan: the saved game values for %s could not be verified. Its values and history were kept for validation; make a new copy before using it."),
            *Package->GetName());
        return false;
    }
    Lineage->SetStringField(TEXT("carried_data_sha256"), Digest);
    if (!PublishHistory())
        return false;
    Meta->RemoveValue(Asset, TEXT("P4KadanCopiedGameDataFailure"));
    // Only a newly made copy takes this flag; later load/save callbacks must not clear a creator's edits.
    if (UAnimSequence* Sequence = Cast<UAnimSequence>(Asset))
        if (FBoolProperty* Rebake = FindFProperty<FBoolProperty>(UAnimSequence::StaticClass(), TEXT("bNeedsRebake")))
            Rebake->SetPropertyValue_InContainer(Sequence, Rebake->GetPropertyValue_InContainer(Original));
    UE_LOG(LogTemp, Display, TEXT("Kadan: %s keeps %d game-value records copied from %s."), *Package->GetName(),
        Carry.Num(), *From);
    return true;
}

void RegistryAsset(const FAssetData& Asset)
{
    if (!P4IsContentPackageIgnoringCase(Asset.PackageName.ToString()))
        return;
    ClearLegacyFileMark(Asset);
    // A Duplicate of a game original: the game's values its package metadata held.
    if (Asset.IsAssetLoaded() && !P4ImportPublication::IsImporting())
        CarryCopiedGameData(Asset.GetAsset());
    // Preserve source evidence for package copies that retained original metadata.
    if (Asset.IsAssetLoaded() && !P4ImportPublication::IsImporting() && ForgetCopiedSource(Asset.GetAsset()))
    {
        TrackAssetSource(Asset.GetAsset());
        return;
    }
    if (Asset.IsAssetLoaded())
        TrackAssetSource(Asset.GetAsset());
}

// Blueprint compilation on load reconstructs graphs and replaces class property layouts after
// PostLoad itself has returned. Such initialization is not a creator edit.
bool RegeneratingBlueprintOnLoad(UObject* Object)
{
    for (UObject* Owner = Object; Owner; Owner = Owner->GetOuter())
    {
        if (const UBlueprint* Blueprint = Cast<UBlueprint>(Owner))
            if (Blueprint->bIsRegeneratingOnLoad)
                return true;
        if (const UClass* Class = Cast<UClass>(Owner))
            if (const UBlueprint* Blueprint = Cast<UBlueprint>(Class->ClassGeneratedBy))
                if (Blueprint->bIsRegeneratingOnLoad)
                    return true;
        if (const UBlueprint* Blueprint = Cast<UBlueprint>(Owner->GetClass()->ClassGeneratedBy))
            if (Blueprint->bIsRegeneratingOnLoad)
                return true;
    }
    return false;
}

// The Blueprint whose package the object is in, when a change to the object now can be the creator's: not Kadan's
// own work, and not loading, saving or compiling.
UBlueprint* EditableBlueprintOf(UObject* Object)
{
    if (Capturing || !Installed || BlueprintEditSuppressDepth > 0 || !IsInGameThread() || !Object || !GEditor ||
        P4ImportPublication::IsImporting())
        return nullptr;
    const auto& Context = FUObjectThreadContext::Get();
    if (GIsEditorLoadingPackage || Context.IsRoutingPostLoad || Context.IsInConstructor || IsGarbageCollecting() ||
        Object->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad | RF_NeedPostLoadSubobjects | RF_NeedInitialization))
        return nullptr;
    UPackage* Package = Object->GetOutermost();
    if (!Package || P4ImportPublication::IsSaving(Package))
        return nullptr;
    UBlueprint* Blueprint = FindObject<UBlueprint>(Package, *FPackageName::GetLongPackageAssetName(Package->GetName()));
    return Blueprint && !Blueprint->bBeingCompiled && !RegeneratingBlueprintOnLoad(Object) ? Blueprint : nullptr;
}

// What is modified in a game Blueprint's package is the creator's edit while the Blueprint's editor is open. With
// the editor closed it says nothing, not even inside a transaction: placing a GGeyser modifies a component of
// BP_NavLinkProxyForObjTest's default object in the editor's Create Actor transaction, and the environment preview
// touches BP_EnvController.
void RecordEdit(UObject* Object)
{
    UBlueprint* Blueprint = EditableBlueprintOf(Object);
    UAssetEditorSubsystem* Editors = Blueprint ? GEditor->GetEditorSubsystem<UAssetEditorSubsystem>() : nullptr;
    if (!Editors || !Editors->FindEditorForAsset(Blueprint, false))
        return;
    TGuardValue<bool> CaptureGuard(Capturing, true);
    P4RecordGameBlueprintEdit(Object);
}

// An edit made with the Blueprint's editor closed (Apply Instance Changes to Blueprint, a component added to it from
// a placed actor) ends by marking the Blueprint modified, and that tells the Blueprint asset itself that it changed.
void RecordBlueprintChange(UObject* Object, FPropertyChangedEvent&)
{
    if (!Object || !Object->IsA<UBlueprint>() || EditableBlueprintOf(Object) != Object)
        return;
    TGuardValue<bool> CaptureGuard(Capturing, true);
    P4RecordGameBlueprintEdit(Object);
}

bool Tick(float)
{
    P4InitializeCreatorSource();
    P4InitializeCreatorMaterialFactories();
    return true;
}
} //namespace

FSuppressBlueprintEditTracking::FSuppressBlueprintEditTracking()
{
    if (IsInGameThread())
        ++BlueprintEditSuppressDepth;
}

FSuppressBlueprintEditTracking::~FSuppressBlueprintEditTracking()
{
    if (IsInGameThread() && BlueprintEditSuppressDepth > 0)
        --BlueprintEditSuppressDepth;
}

void Tell(const FString& Message)
{
    Messages.Add(Message);
    UE_LOG(LogTemp, Warning, TEXT("Kadan: %s"), *Message);
    if (FSlateApplication::IsInitialized() && FApp::CanEverRender())
    {
        FNotificationInfo Info(FText::FromString(Message));
        Info.ExpireDuration = 8.f;
        Info.bUseLargeFont = false;
        Info.WidthOverride = 480.f;
        FSlateNotificationManager::Get().AddNotification(Info);
    }
}

TArray<FString> TakeReadOnlyMessages()
{
    TArray<FString> Out = MoveTemp(Messages);
    Messages.Reset();
    return Out;
}

void TrackAssetSource(UObject* Asset)
{
    if (!Installed || !IsInGameThread() || !IsValid(Asset) || !Asset->IsAsset())
        return;
    // A copy is project content. A package read into a transient path (a saved file read back
    // under another name) is not a copy and keeps the record it was saved with.
    if (!P4ImportPublication::IsImporting() && P4IsContentPackageIgnoringCase(Asset->GetOutermost()->GetName()))
    {
        ForgetCopiedSource(Asset);
        CarryCopiedGameData(Asset);
    }
    // Upgrade only a loaded asset with explicit original identity or a known proxy role.
    // Intrinsic editor data then travels with native duplicates, independently of metadata.
    if (!P4HasCreatorSource(Asset))
    {
        FP4OriginalRecord Record;
        FString Error;
        if (P4ReadOriginalRecord(Asset, Record, Error))
        {
            UMetaData* Meta = Asset->GetOutermost()->MetaData;
            const bool Proxy = Meta && !Meta->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad) &&
                FString(Meta->GetValue(Asset, TEXT("P4BlueprintStandIn"))) == TEXT("1");
            P4RecordKnownGameSource(Asset, Record.Package, Proxy);
        }
        else if (UMetaData* Meta = Asset->GetOutermost()->MetaData)
            if (!Meta->HasAnyFlags(RF_NeedLoad | RF_NeedPostLoad) &&
                FString(Meta->GetValue(Asset, TEXT("P4BlueprintStandIn"))) == TEXT("1"))
                P4RecordKnownGameSource(Asset, Asset->GetOutermost()->GetName(), true);
    }
}

void RefreshTrackedAssets()
{
    if (!Installed || !IsInGameThread())
        return;
    for (TObjectIterator<UObject> It; It; ++It)
        if (It->IsAsset())
            TrackAssetSource(*It);
}

void InitializeMutationGuards()
{
    if (Installed || !IsInGameThread())
        return;
    Installed = true;
#if P4_KADAN_TEST_SEAMS
    CopyTestSeams.SetCompletionFailurePackage = [](const FString& Package)
    {
        if (IsInGameThread())
            CopyCompletionFailurePackage = Package;
    };
    IModularFeatures::Get().RegisterModularFeature(FP4KadanCopyTestSeams::FeatureName(), &CopyTestSeams);
#endif
    P4InitializeCreatorSource();
    P4InitializeCreatorMaterialFactories();
    Modified = FCoreUObjectDelegates::OnObjectModified.AddStatic(&RecordEdit);
    PreModified = FCoreUObjectDelegates::OnPreObjectPropertyChanged.AddLambda(
        [](UObject* Object, const FEditPropertyChain&) { RecordEdit(Object); });
    Changed = FCoreUObjectDelegates::OnObjectPropertyChanged.AddStatic(&RecordBlueprintChange);
    Loaded = FCoreUObjectDelegates::OnAssetLoaded.AddStatic(&TrackAssetSource);
    Saved = FCoreUObjectDelegates::OnObjectSaved.AddStatic(&TrackAssetSource);
    auto& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();
    Registry.SearchAllAssets(true);
    TArray<FAssetData> Assets;
    Registry.GetAllAssets(Assets, true);
    for (const auto& Asset : Assets)
        RegistryAsset(Asset);
    Added = Registry.OnAssetAdded().AddStatic(&RegistryAsset);
    RefreshTrackedAssets();
    Ticking = FTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&Tick), 0.f);
}

void ShutdownMutationGuards()
{
    if (!Installed)
        return;
#if P4_KADAN_TEST_SEAMS
    IModularFeatures::Get().UnregisterModularFeature(FP4KadanCopyTestSeams::FeatureName(), &CopyTestSeams);
    CopyCompletionFailurePackage.Reset();
#endif
    P4ShutdownCreatorSource();
    P4ShutdownCreatorMaterialFactories();
    FTicker::GetCoreTicker().RemoveTicker(Ticking);
    FCoreUObjectDelegates::OnObjectModified.Remove(Modified);
    FCoreUObjectDelegates::OnPreObjectPropertyChanged.Remove(PreModified);
    FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(Changed);
    FCoreUObjectDelegates::OnAssetLoaded.Remove(Loaded);
    FCoreUObjectDelegates::OnObjectSaved.Remove(Saved);
    if (FModuleManager::Get().IsModuleLoaded("AssetRegistry"))
        FModuleManager::GetModuleChecked<FAssetRegistryModule>("AssetRegistry").Get().OnAssetAdded().Remove(Added);
    CheckedLegacyFiles.Reset();
    Installed = false;
}
} //namespace P4Kadan
