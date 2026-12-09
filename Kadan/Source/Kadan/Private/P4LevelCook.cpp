// A level or an asset saved the way a cook saves it and read back, and the packed line records kept
// with an imported level.

#include "P4LevelContentInternal.h"
#include "P4Common.h"
#include "P4LightCookDefaults.h"
#include "P4MapKitCore/cooked_export_rebuild.h"
#include "P4MapKitCore/export_package.h"
#include "P4MapKitCore/cooked_name_sort.h"
#include "P4OriginalNavigationMesh.h"
#include "Components/PrimitiveComponent.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformFilemanager.h"
#include "Misc/ScopeRWLock.h"
#include "Templates/Atomic.h"

namespace P4LevelContent
{
namespace
{
// Ephemeral diagnostic cooks (P4LevelContent::Cooked) write, read back, and immediately delete thousands of
// tiny .uasset/.uexp files during an import. Redirecting only our private LevelCompareMem/ directory to an
// in-memory IPlatformFile avoids NTFS CreateFile/Delete overhead and real-time antivirus scans on every file
// while keeping GEditor->SavePackage's exact cooked bytes unchanged.
class FMemoryCookReadHandle final : public IFileHandle
{
public:
    explicit FMemoryCookReadHandle(TArray<uint8> InBytes) : Bytes(MoveTemp(InBytes)) {}
    virtual int64 Tell() override { return Pos; }
    virtual bool Seek(int64 NewPosition) override
    {
        if (NewPosition < 0 || NewPosition > Bytes.Num())
            return false;
        Pos = NewPosition;
        return true;
    }
    virtual bool SeekFromEnd(int64 NewPositionRelativeToEnd = 0) override
    {
        return Seek(Bytes.Num() + NewPositionRelativeToEnd);
    }
    virtual bool Read(uint8* Destination, int64 BytesToRead) override
    {
        if (BytesToRead < 0 || Pos + BytesToRead > Bytes.Num())
            return false;
        if (BytesToRead > 0)
            FMemory::Memcpy(Destination, Bytes.GetData() + Pos, BytesToRead);
        Pos += BytesToRead;
        return true;
    }
    virtual bool Write(const uint8*, int64) override { return false; }
    virtual bool Flush(const bool) override { return true; }
    virtual bool Truncate(int64) override { return false; }
    virtual int64 Size() override { return Bytes.Num(); }

private:
    TArray<uint8> Bytes;
    int64 Pos = 0;
};

class FMemoryCookWriteHandle final : public IFileHandle
{
public:
    FMemoryCookWriteHandle(
        FString InKey, TMap<FString, TArray<uint8>>& InFiles, FRWLock& InLock, TArray<uint8> Initial, bool bAppend)
        : Key(MoveTemp(InKey)), Files(InFiles), Lock(InLock), Bytes(MoveTemp(Initial)), Pos(bAppend ? Bytes.Num() : 0)
    {}
    virtual ~FMemoryCookWriteHandle() override { Commit(); }
    virtual int64 Tell() override { return Pos; }
    virtual bool Seek(int64 NewPosition) override
    {
        if (NewPosition < 0)
            return false;
        Pos = NewPosition;
        return true;
    }
    virtual bool SeekFromEnd(int64 NewPositionRelativeToEnd = 0) override
    {
        return Seek(Bytes.Num() + NewPositionRelativeToEnd);
    }
    virtual bool Read(uint8* Destination, int64 BytesToRead) override
    {
        if (BytesToRead < 0 || Pos + BytesToRead > Bytes.Num())
            return false;
        if (BytesToRead > 0)
            FMemory::Memcpy(Destination, Bytes.GetData() + Pos, BytesToRead);
        Pos += BytesToRead;
        return true;
    }
    virtual bool Write(const uint8* Source, int64 BytesToWrite) override
    {
        if (BytesToWrite < 0)
            return false;
        if (BytesToWrite == 0)
            return true;
        const int64 End = Pos + BytesToWrite;
        if (End > Bytes.Num())
            Bytes.SetNumZeroed(int32(End), false);
        FMemory::Memcpy(Bytes.GetData() + Pos, Source, BytesToWrite);
        Pos = End;
        return true;
    }
    virtual bool Flush(const bool) override
    {
        Commit();
        return true;
    }
    virtual bool Truncate(int64 NewSize) override
    {
        if (NewSize < 0)
            return false;
        Bytes.SetNumZeroed(int32(NewSize), false);
        Pos = FMath::Min(Pos, NewSize);
        return true;
    }
    virtual int64 Size() override { return Bytes.Num(); }

private:
    void Commit()
    {
        FWriteScopeLock Write(Lock);
        Files.Add(Key, Bytes);
    }
    FString Key;
    TMap<FString, TArray<uint8>>& Files;
    FRWLock& Lock;
    TArray<uint8> Bytes;
    int64 Pos = 0;
};

class FMemoryCookPlatformFile final : public IPlatformFile
{
public:
    IPlatformFile* Lower = nullptr;
    TAtomic<int32> ActiveCount{0};
    FString Root;
    FString RootNoSlash;
    mutable FRWLock Lock;
    TMap<FString, TArray<uint8>> Files;
    TSet<FString> Directories;

    static FString NormalizePath(const TCHAR* Filename)
    {
        FString Full = FPaths::ConvertRelativePathToFull(Filename);
        FPaths::NormalizeFilename(Full);
        return Full;
    }

    static FString NormalizeDirKey(const FString& Full)
    {
        FString Key = Full.ToLower();
        while (Key.EndsWith(TEXT("/")))
            Key.LeftChopInline(1, false);
        return Key;
    }

    bool Owns(const TCHAR* Filename, FString& OutKey) const
    {
        if (ActiveCount.Load() <= 0 || !Filename || !*Filename)
            return false;
        // Fast reject: avoid full path normalization for unrelated paths.
        if (FCString::Stristr(Filename, TEXT("LevelCompareMem")) == nullptr)
            return false;
        const FString Full = NormalizePath(Filename);
        FReadScopeLock Read(Lock);
        if (Root.IsEmpty() || (!Full.StartsWith(Root, ESearchCase::IgnoreCase) &&
            !Full.Equals(RootNoSlash, ESearchCase::IgnoreCase)))
            return false;
        OutKey = Full.ToLower();
        return true;
    }

    bool IsOwnedDirectoryLocked(const FString& FullLower) const
    {
        const FString DirKey = NormalizeDirKey(FullLower);
        if (DirKey == RootNoSlash.ToLower() || Directories.Contains(DirKey))
            return true;
        const FString Prefix = DirKey + TEXT("/");
        for (const auto& Pair : Files)
            if (Pair.Key.StartsWith(Prefix, ESearchCase::CaseSensitive))
                return true;
        return false;
    }

    virtual bool ShouldBeUsed(IPlatformFile*, const TCHAR*) const override { return true; }
    virtual bool Initialize(IPlatformFile* Inner, const TCHAR*) override
    {
        Lower = Inner;
        return true;
    }
    virtual IPlatformFile* GetLowerLevel() override { return Lower; }
    virtual void SetLowerLevel(IPlatformFile* NewLowerLevel) override { Lower = NewLowerLevel; }
    virtual const TCHAR* GetName() const override { return TEXT("KadanMemoryCook"); }
    virtual void Tick() override { Lower->Tick(); }
    virtual IFileHandle* OpenReadNoBuffering(const TCHAR* Filename, bool bAllowWrite = false) override
    {
        FString Key;
        if (Owns(Filename, Key))
            return OpenRead(Filename, bAllowWrite);
        return Lower->OpenReadNoBuffering(Filename, bAllowWrite);
    }
    virtual IAsyncReadFileHandle* OpenAsyncRead(const TCHAR* Filename) override
    {
        FString Key;
        if (Owns(Filename, Key))
            return IPlatformFile::OpenAsyncRead(Filename);
        return Lower->OpenAsyncRead(Filename);
    }
    virtual void SetAsyncMinimumPriority(EAsyncIOPriorityAndFlags MinPriority) override
    {
        Lower->SetAsyncMinimumPriority(MinPriority);
    }
    virtual IMappedFileHandle* OpenMapped(const TCHAR* Filename) override
    {
        FString Key;
        if (Owns(Filename, Key))
            return nullptr;
        return Lower->OpenMapped(Filename);
    }
    virtual void GetTimeStampPair(
        const TCHAR* PathA, const TCHAR* PathB, FDateTime& OutTimeStampA, FDateTime& OutTimeStampB) override
    {
        FString KeyA, KeyB;
        if (Owns(PathA, KeyA) || Owns(PathB, KeyB))
        {
            OutTimeStampA = GetTimeStamp(PathA);
            OutTimeStampB = GetTimeStamp(PathB);
            return;
        }
        Lower->GetTimeStampPair(PathA, PathB, OutTimeStampA, OutTimeStampB);
    }
    virtual FDateTime GetTimeStampLocal(const TCHAR* Filename) override
    {
        FString Key;
        if (Owns(Filename, Key))
        {
            FReadScopeLock Read(Lock);
            return Files.Contains(Key) ? FDateTime::Now() : FDateTime::MinValue();
        }
        return Lower->GetTimeStampLocal(Filename);
    }

    virtual bool FileExists(const TCHAR* Filename) override
    {
        FString Key;
        if (Owns(Filename, Key))
        {
            FReadScopeLock Read(Lock);
            return Files.Contains(Key);
        }
        return Lower->FileExists(Filename);
    }
    virtual int64 FileSize(const TCHAR* Filename) override
    {
        FString Key;
        if (Owns(Filename, Key))
        {
            FReadScopeLock Read(Lock);
            const TArray<uint8>* Found = Files.Find(Key);
            return Found ? int64(Found->Num()) : INDEX_NONE;
        }
        return Lower->FileSize(Filename);
    }
    virtual bool DeleteFile(const TCHAR* Filename) override
    {
        FString Key;
        if (Owns(Filename, Key))
        {
            FWriteScopeLock Write(Lock);
            return Files.Remove(Key) > 0;
        }
        return Lower->DeleteFile(Filename);
    }
    virtual bool IsReadOnly(const TCHAR* Filename) override
    {
        FString Key;
        if (Owns(Filename, Key))
            return false;
        return Lower->IsReadOnly(Filename);
    }
    virtual bool MoveFile(const TCHAR* To, const TCHAR* From) override
    {
        FString ToKey, FromKey;
        const bool bTo = Owns(To, ToKey), bFrom = Owns(From, FromKey);
        if (bTo && bFrom)
        {
            FWriteScopeLock Write(Lock);
            TArray<uint8> Bytes;
            if (!Files.RemoveAndCopyValue(FromKey, Bytes))
                return false;
            Files.Add(ToKey, MoveTemp(Bytes));
            return true;
        }
        if (bTo && !bFrom)
        {
            TUniquePtr<IFileHandle> Reader(Lower->OpenRead(From));
            if (!Reader)
                return false;
            const int64 Len = Reader->Size();
            if (Len < 0 || Len > MAX_int32)
                return false;
            TArray<uint8> Bytes;
            Bytes.SetNumUninitialized(int32(Len));
            if (Len > 0 && !Reader->Read(Bytes.GetData(), Len))
                return false;
            Reader.Reset();
            {
                FWriteScopeLock Write(Lock);
                Files.Add(ToKey, MoveTemp(Bytes));
            }
            Lower->DeleteFile(From);
            return true;
        }
        if (!bTo && bFrom)
        {
            TArray<uint8> Bytes;
            {
                FWriteScopeLock Write(Lock);
                if (!Files.RemoveAndCopyValue(FromKey, Bytes))
                    return false;
            }
            TUniquePtr<IFileHandle> Writer(Lower->OpenWrite(To));
            if (!Writer)
                return false;
            return Bytes.Num() == 0 || Writer->Write(Bytes.GetData(), Bytes.Num());
        }
        return Lower->MoveFile(To, From);
    }
    virtual bool SetReadOnly(const TCHAR* Filename, bool bNewReadOnlyValue) override
    {
        FString Key;
        if (Owns(Filename, Key))
            return true;
        return Lower->SetReadOnly(Filename, bNewReadOnlyValue);
    }
    virtual FDateTime GetTimeStamp(const TCHAR* Filename) override
    {
        FString Key;
        if (Owns(Filename, Key))
        {
            FReadScopeLock Read(Lock);
            return Files.Contains(Key) ? FDateTime::UtcNow() : FDateTime::MinValue();
        }
        return Lower->GetTimeStamp(Filename);
    }
    virtual void SetTimeStamp(const TCHAR* Filename, FDateTime DateTime) override
    {
        FString Key;
        if (!Owns(Filename, Key))
            Lower->SetTimeStamp(Filename, DateTime);
    }
    virtual FDateTime GetAccessTimeStamp(const TCHAR* Filename) override
    {
        FString Key;
        if (Owns(Filename, Key))
        {
            FReadScopeLock Read(Lock);
            return Files.Contains(Key) ? FDateTime::UtcNow() : FDateTime::MinValue();
        }
        return Lower->GetAccessTimeStamp(Filename);
    }
    virtual FString GetFilenameOnDisk(const TCHAR* Filename) override
    {
        FString Key;
        if (Owns(Filename, Key))
            return NormalizePath(Filename);
        return Lower->GetFilenameOnDisk(Filename);
    }
    virtual IFileHandle* OpenRead(const TCHAR* Filename, bool bAllowWrite = false) override
    {
        FString Key;
        if (Owns(Filename, Key))
        {
            FReadScopeLock Read(Lock);
            const TArray<uint8>* Found = Files.Find(Key);
            return Found ? new FMemoryCookReadHandle(*Found) : nullptr;
        }
        return Lower->OpenRead(Filename, bAllowWrite);
    }
    virtual IFileHandle* OpenWrite(
        const TCHAR* Filename, bool bAppend = false, bool bAllowRead = false) override
    {
        FString Key;
        if (Owns(Filename, Key))
        {
            TArray<uint8> Initial;
            if (bAppend)
            {
                FReadScopeLock Read(Lock);
                if (const TArray<uint8>* Found = Files.Find(Key))
                    Initial = *Found;
            }
            return new FMemoryCookWriteHandle(Key, Files, Lock, MoveTemp(Initial), bAppend);
        }
        return Lower->OpenWrite(Filename, bAppend, bAllowRead);
    }
    virtual bool DirectoryExists(const TCHAR* Directory) override
    {
        FString Key;
        if (Owns(Directory, Key))
        {
            FReadScopeLock Read(Lock);
            return IsOwnedDirectoryLocked(Key);
        }
        return Lower->DirectoryExists(Directory);
    }
    virtual bool CreateDirectory(const TCHAR* Directory) override
    {
        FString Key;
        if (Owns(Directory, Key))
        {
            FWriteScopeLock Write(Lock);
            Directories.Add(NormalizeDirKey(Key));
            return true;
        }
        return Lower->CreateDirectory(Directory);
    }
    virtual bool DeleteDirectory(const TCHAR* Directory) override
    {
        FString Key;
        if (Owns(Directory, Key))
        {
            FWriteScopeLock Write(Lock);
            Directories.Remove(NormalizeDirKey(Key));
            return true;
        }
        return Lower->DeleteDirectory(Directory);
    }
    virtual FFileStatData GetStatData(const TCHAR* FilenameOrDirectory) override
    {
        FString Key;
        if (Owns(FilenameOrDirectory, Key))
        {
            FReadScopeLock Read(Lock);
            if (const TArray<uint8>* Found = Files.Find(Key))
                return FFileStatData(FDateTime::UtcNow(), FDateTime::UtcNow(), FDateTime::UtcNow(),
                    int64(Found->Num()), false, false);
            if (IsOwnedDirectoryLocked(Key))
                return FFileStatData(FDateTime::UtcNow(), FDateTime::UtcNow(), FDateTime::UtcNow(), 0, true, false);
            return FFileStatData();
        }
        return Lower->GetStatData(FilenameOrDirectory);
    }
    virtual bool IterateDirectory(const TCHAR* Directory, FDirectoryVisitor& Visitor) override
    {
        FString Key;
        if (Owns(Directory, Key))
            return true;
        return Lower->IterateDirectory(Directory, Visitor);
    }
    virtual bool IterateDirectoryStat(const TCHAR* Directory, FDirectoryStatVisitor& Visitor) override
    {
        FString Key;
        if (Owns(Directory, Key))
            return true;
        return Lower->IterateDirectoryStat(Directory, Visitor);
    }
    bool TakeBytes(const FString& Filename, TArray<uint8>& Out)
    {
        FString Key;
        if (!Owns(*Filename, Key))
            return false;
        FWriteScopeLock Write(Lock);
        return Files.RemoveAndCopyValue(Key, Out);
    }
};

// Activates a process-lifetime FMemoryCookPlatformFile for the duration of one comparison cook.
// The IPlatformFile wrapper is installed once and never unlinked or destroyed while background
// engine threads may still hold a pointer to it from FPlatformFileManager::GetPlatformFile().
class FScopedMemoryCookPlatformFile final
{
public:
    FScopedMemoryCookPlatformFile()
        : Fs(AcquireShared())
    {
        FString NormalizedRoot = FMemoryCookPlatformFile::NormalizePath(
            *(FPaths::ProjectSavedDir() / TEXT("P4MapKit/LevelCompareMem")));
        while (NormalizedRoot.EndsWith(TEXT("/")))
            NormalizedRoot.LeftChopInline(1, false);
        {
            FWriteScopeLock Write(Fs.Lock);
            Fs.RootNoSlash = NormalizedRoot;
            Fs.Root = NormalizedRoot + TEXT("/");
            CachedRoot = Fs.Root;
        }
        ++Fs.ActiveCount;
    }

    ~FScopedMemoryCookPlatformFile()
    {
        if (--Fs.ActiveCount <= 0)
        {
            FWriteScopeLock Write(Fs.Lock);
            Fs.Files.Empty();
            Fs.Directories.Empty();
        }
    }

    FScopedMemoryCookPlatformFile(const FScopedMemoryCookPlatformFile&) = delete;
    FScopedMemoryCookPlatformFile& operator=(const FScopedMemoryCookPlatformFile&) = delete;

    const FString& Root() const { return CachedRoot; }
    bool TakeBytes(const FString& Filename, TArray<uint8>& Out) { return Fs.TakeBytes(Filename, Out); }

private:
    static FMemoryCookPlatformFile& AcquireShared()
    {
        // Intentionally leaked process-lifetime singleton so background threads calling
        // FPlatformFileManager::GetPlatformFile() never race with wrapper destruction.
        static FMemoryCookPlatformFile* Shared = []()
        {
            auto* Instance = new FMemoryCookPlatformFile();
            IPlatformFile& Current = FPlatformFileManager::Get().GetPlatformFile();
            Instance->Initialize(&Current, TEXT(""));
            FPlatformFileManager::Get().SetPlatformFile(*Instance);
            return Instance;
        }();
        return *Shared;
    }

    FMemoryCookPlatformFile& Fs;
    FString CachedRoot;
};
} //namespace
struct FIntrinsicCookSlots
{
    FString Class, Property;
    int32 Count = 0;
    bool DefaultEmpty = false;
    // Whether the object's template has nothing in the array but this editor's own data either.
    bool TemplateEmpty = false;
    TArray<int32> Slots;
};

bool IntrinsicUserData(const UObject* Data, const UObject* Owner)
{
    return IsValid(Data) &&
        (Data->GetClass() == UP4CreatorSourceData::StaticClass() ||
            Data->GetClass() == UP4StockEngineFields::StaticClass()) &&
        Data->GetOuter() == Owner && Data->IsEditorOnly();
}

TMap<FString, FIntrinsicCookSlots> CaptureIntrinsicCookSlots(UPackage* Package)
{
    TMap<FString, FIntrinsicCookSlots> Captured;
    TArray<UObject*> Objects;
    GetObjectsWithOuter(Package, Objects, true);
    for (UObject* Owner : Objects)
    {
        if (!IsValid(Owner) || !Cast<IInterface_AssetUserData>(Owner))
            continue;
        const FArrayProperty* Array = FindFProperty<FArrayProperty>(Owner->GetClass(), TEXT("AssetUserData"));
        const FObjectPropertyBase* Object = Array ? CastField<FObjectPropertyBase>(Array->Inner) : nullptr;
        if (!Array || !Object || Array->ArrayDim != 1)
            continue;
        FScriptArrayHelper Values(Array, Array->ContainerPtrToValuePtr<void>(Owner));
        FIntrinsicCookSlots Snapshot;
        Snapshot.Class = Owner->GetClass()->GetPathName();
        Snapshot.Property = Array->GetName();
        Snapshot.Count = Values.Num();
        for (int32 Slot = 0; Slot < Values.Num(); ++Slot)
            if (IntrinsicUserData(Object->GetObjectPropertyValue(Values.GetRawPtr(Slot)), Owner))
                Snapshot.Slots.Add(Slot);
        if (Snapshot.Slots.Num() == 0)
            continue;
        if (UObject* Default = Owner->GetClass()->GetDefaultObject(false))
            Snapshot.DefaultEmpty = FScriptArrayHelper(Array, Array->ContainerPtrToValuePtr<void>(Default)).Num() == 0;
        if (UObject* Template = Owner->GetArchetype())
        {
            FScriptArrayHelper Kept(Array, Array->ContainerPtrToValuePtr<void>(Template));
            Snapshot.TemplateEmpty = true;
            for (int32 Slot = 0; Slot < Kept.Num(); ++Slot)
                Snapshot.TemplateEmpty &= IntrinsicUserData(Object->GetObjectPropertyValue(Kept.GetRawPtr(Slot)), Template);
        }
        // Package export paths are built from actual outer identities, with a dot between
        // each object. This is also correct for subobjects whose UI path uses a colon.
        FString Path;
        for (UObject* Part = Owner; Part && Part != Package; Part = Part->GetOuter())
            Path = Part->GetName() + (Path.IsEmpty() ? FString() : TEXT(".") + Path);
        Captured.Add(Path, MoveTemp(Snapshot));
    }
    return Captured;
}

// The save strips this editor's own data from an object's user data and writes its place as null. Where that was all
// the array held and the template holds nothing else either, the game's file has no array there: the cook leaves it
// out of the written package too.
bool StripIntrinsicCookSlots(std::vector<uint8>& Header, std::vector<uint8>& Body,
    const TMap<FString, FIntrinsicCookSlots>& Captured, FString& Error)
{
    if (!Captured.Num())
        return true;
    const auto Native = P4MapKit::ReadPackage(Header, Body);
    if (!Native.Error.Code.empty())
    {
        Error = Text(Native.Error.Code);
        return false;
    }
    std::map<std::size_t, std::vector<uint8>> Replacements;
    for (std::size_t At = 0; At < Native.Exports.size(); ++At)
    {
        std::string Path;
        const FIntrinsicCookSlots* Snapshot =
            Native.Reference(int32(At + 1), Path) ? Captured.Find(Text(Path)) : nullptr;
        if (!Snapshot || !Snapshot->TemplateEmpty || Snapshot->Slots.Num() != Snapshot->Count)
            continue;
        const auto& Export = Native.Exports[At];
        const auto Tags = P4MapKit::ReadPropertyEnvelopes(Body, Native.Names, Export.Offset, Export.Offset + Export.Size);
        if (!Tags.Error.Code.empty())
            continue;
        for (const auto& Tag : Tags.Properties)
        {
            if (Text(Tag.Name) != Snapshot->Property || Tag.Type != "ArrayProperty" ||
                Tag.Size != std::size_t(4 + 4 * Snapshot->Count))
                continue;
            bool Null = std::int32_t(Body[Tag.PayloadOffset] | Body[Tag.PayloadOffset + 1] << 8 |
                            Body[Tag.PayloadOffset + 2] << 16 | Body[Tag.PayloadOffset + 3] << 24) == Snapshot->Count;
            for (std::size_t Byte = 4; Null && Byte < Tag.Size; ++Byte)
                Null = Body[Tag.PayloadOffset + Byte] == 0;
            if (!Null)
                break;
            std::vector<uint8> Without(Body.begin() + Export.Offset, Body.begin() + Tag.TagOffset);
            Without.insert(
                Without.end(), Body.begin() + Tag.PayloadOffset + Tag.Size, Body.begin() + Export.Offset + Export.Size);
            Replacements.emplace(At, std::move(Without));
            break;
        }
    }
    if (Replacements.empty())
        return true;
    if (!P4ValidateStockEngineCookRelocation(Header, Body, Error))
        return false;
    P4MapKit::Export::RewrittenPackage Candidate;
    std::string Why;
    if (!P4MapKit::Export::RebuildCookedExports(Header, Body, Native.Names, Replacements, Candidate, Why))
    {
        Error = TEXT("intrinsic-cook-user-data-not-left-out: ") + Text(Why);
        return false;
    }
    Header = std::move(Candidate.Header);
    Body = std::move(Candidate.Body);
    return true;
}

bool ExcludeIntrinsicCookSlots(FFile& File, const TMap<FString, FIntrinsicCookSlots>& Captured, FString& Error)
{
    for (FNode& Node : File.Nodes)
    {
        const FIntrinsicCookSlots* Snapshot = Captured.Find(Node.Path);
        if (!Snapshot || Node.Class != Snapshot->Class)
            continue;
        auto Field = std::find_if(Node.Values.Fields.begin(), Node.Values.Fields.end(),
            [&](const std::pair<std::string, FDecodedValue>& Value)
            { return Text(Value.first) == Snapshot->Property; });
        // Some native properties are editor-only themselves, so no runtime array is written.
        if (Field == Node.Values.Fields.end())
            continue;
        if (Field->second.Kind != FDecodedValue::EKind::Array ||
            Field->second.Items.size() != std::size_t(Snapshot->Count))
        {
            Error = TEXT("intrinsic-cook-user-data-array-changed: ") + Node.Path;
            return false;
        }
        for (const int32 Slot : Snapshot->Slots)
            if (Slot < 0 || Slot >= Snapshot->Count ||
                Field->second.Items[std::size_t(Slot)].Kind != FDecodedValue::EKind::Null)
            {
                Error = TEXT("intrinsic-cook-user-data-slot-not-stripped: ") + Node.Path;
                return false;
            }
        // The save strips the known object and writes its pointer as null without compacting
        // the array. Remove only those exact, pre-cook proven slots from this parsed receipt.
        // Every unrelated null, object and array position stays meaningful. No live data changes.
        for (int32 At = Snapshot->Slots.Num(); At-- > 0;)
            Field->second.Items.erase(Field->second.Items.begin() + Snapshot->Slots[At]);
        if (Field->second.Items.empty() && Snapshot->DefaultEmpty)
            Node.Values.Fields.erase(Field);
    }
    return true;
}

// A level or an asset saved the way a cook saves it, read back, with the files thrown away. KeepAt,
// when given, is where a copy of the two files is kept: a path without its ending.
bool Cooked(UObject* World, bool Map, FFile& Out, FString& Error, const FString& KeepAt, const FFile* SourceOrder)
{
    FP4OriginalComponentReferenceScope ComponentReferences(Map ? Cast<UWorld>(World) : nullptr);
    const TCHAR* const Head = Map ? TEXT(".umap") : TEXT(".uasset");
    ITargetPlatform* Target = GetTargetPlatformManagerRef().FindTargetPlatform(TEXT("WindowsNoEditor"));
    if (!Target || !GEditor)
    {
        Error = TEXT("level-compare-no-cook-platform");
        return false;
    }
    // Material serialization asks for each cook shader platform's quality settings. Create them
    // before SavePackage enters its serialization scope, where finding or creating UObjects is illegal.
    TArray<FName> ShaderFormats;
    Target->GetAllTargetedShaderFormats(ShaderFormats);
    for (const FName Format : ShaderFormats)
        UMaterialShaderQualitySettings::Get()->GetShaderPlatformQualitySettings(Format);
    UPackage* Package = World->GetOutermost();
    P4RefreshRecoveredFoliageDefaults();
    P4RefreshRecoveredParticleSystemDefaults();
    const TMap<FString, FIntrinsicCookSlots> IntrinsicSlots = !Target->HasEditorOnlyData()
        ? CaptureIntrinsicCookSlots(Package)
        : TMap<FString, FIntrinsicCookSlots>();
    // One save of the package the way a cook saves it, with the cook's own translations after it.
    const auto CookOnce = [&](std::vector<uint8>& OutHeader, std::vector<uint8>& OutBody) -> bool
    {
        FP4DiagnosticCookPackageGuard Source(Package);
        if (!Source.IsReady())
        {
            Error = Source.GetErrorDetail();
            return false;
        }
        const bool KeepCompare = !KeepAt.IsEmpty() ||
            !FPlatformMisc::GetEnvironmentVariable(TEXT("P4_NATIVE_KEEP_LEVEL_COMPARE")).IsEmpty();
        TUniquePtr<FScopedMemoryCookPlatformFile> MemFs =
            KeepCompare ? nullptr : MakeUnique<FScopedMemoryCookPlatformFile>();
        const FString Base = (MemFs ? MemFs->Root()
                                    : FPaths::ConvertRelativePathToFull(
                                          FPaths::ProjectSavedDir() / TEXT("P4MapKit/LevelCompare"))) /
            FGuid::NewGuid().ToString(EGuidFormats::Digits);
        // A cook marks a package as one without editor data before it saves it, and the save leaves that out.
        if (!Target->HasEditorOnlyData())
            Package->SetPackageFlags(PKG_FilterEditorOnly);
        // A cook saves a level from its world, an asset from the asset, and a Blueprint's package (whose
        // asset is the editor's alone) from everything public in it.
        UObject* From = World->IsA<UBlueprint>() ? nullptr : World;
        // The comparison reads what the package says, not the shaders a cook puts in a material, which are the
        // cook platform's and never the game's. Saving a material for a cook compiles its shaders for every shader
        // format the Windows target lists, which held an import minutes on each material. That list is empty while
        // this package is saved and given back at once, and the materials' cook caches are cleared before and after,
        // so a real cook later (a mod's export) still compiles and keeps their shaders.
        const TCHAR* WindowsTarget = TEXT("/Script/WindowsTargetPlatform.WindowsTargetSettings");
        TArray<FString> TargetedRHIs;
        GConfig->GetArray(WindowsTarget, TEXT("TargetedRHIs"), TargetedRHIs, GEngineIni);
        const auto ClearMaterialCooks = [Package, Target]
        {
            TArray<UObject*> Inside;
            GetObjectsWithOuter(Package, Inside, true);
            for (UObject* Object : Inside)
                if (UMaterialInterface* Material = Cast<UMaterialInterface>(Object))
                    Material->ClearCachedCookedPlatformData(Target);
        };
        ClearMaterialCooks();
        // The editor saves a world that has no physics scene by taking its components out, making a scene, and
        // registering them again with every actor's construction script run (UEditorEngine's
        // InitializePhysicsSceneForSaveIfNecessary, and the same again after the save). A level made by an
        // import is such a world, and the save would then hold what that run makes, not the level made: a
        // component the game's construction script made is gone, and a child actor is made again from its
        // template. A scene is made here instead, for the save only, with the components as they are.
        // PreSaveRoot's registration branch is suppressed for this synchronous serialization;
        // the original registration state is restored afterwards.
        UWorld* const SavedWorld = Map ? Cast<UWorld>(World) : nullptr;
        ULevel* const SavedLevel = SavedWorld ? SavedWorld->PersistentLevel : nullptr;
        const bool NoScene = SavedLevel && !SavedWorld->GetPhysicsScene() &&
            !(SavedLevel->OwningWorld && SavedLevel->OwningWorld->GetPhysicsScene());
        if (NoScene)
            SavedWorld->CreatePhysicsScene();
        const bool Unregistered = SavedLevel && !SavedLevel->bAreComponentsCurrentlyRegistered;
        // PreSaveRoot uses this runtime flag solely to decide whether to register
        // and later clear the level. Even UpdateLevelComponents(false) runs native
        // OnRegister side effects; ClearLevelComponents destroys child actors.
        // Serialization needs the existing objects, not a registration round trip.
        if (Unregistered)
            SavedLevel->bAreComponentsCurrentlyRegistered = true;
        ON_SCOPE_EXIT
        {
            if (Unregistered)
                SavedLevel->bAreComponentsCurrentlyRegistered = false;
            if (NoScene)
                SavedWorld->SetPhysicsScene(nullptr);
        };
        // Preserve exact stock CachedMaxDrawDistance values recorded at import (P4NativeLevelRunLines) and
        // prevent UEditorEngine::OnPreSaveWorld's UpdateCullDistanceVolumes() from wiping them on standalone
        // sublevels or leaking open persistent-world CullDistanceVolume values into streaming sublevels.
        TMap<FString, float> StockCullDistances;
        if (SavedWorld && SavedLevel && Package->GetMetaData()->HasValue(SavedWorld, RunLinesKey))
        {
            TArray<FString> RunLines;
            if (Unpack(Package->GetMetaData()->GetValue(SavedWorld, RunLinesKey), RunLines))
            {
                const FString Marker = TEXT(" | cachedmaxdrawdistance = ");
                for (const FString& Marked : RunLines)
                {
                    if (!Marked.StartsWith(TEXT("g"), ESearchCase::CaseSensitive))
                        continue;
                    const FString Line = Marked.Mid(1);
                    const int32 Pos = Line.Find(Marker, ESearchCase::CaseSensitive);
                    if (Pos == INDEX_NONE)
                        continue;
                    const FString ObjPath = Line.Left(Pos).ToLower();
                    const float Value = FCString::Atof(*Line.Mid(Pos + Marker.Len()));
                    if (FMath::IsFinite(Value))
                        StockCullDistances.Add(ObjPath, Value);
                }
            }
        }
        const bool bOpenSublevel =
            SavedWorld && SavedLevel && SavedLevel->OwningWorld && SavedLevel->OwningWorld != SavedWorld;
        TArray<TPair<TWeakObjectPtr<UPrimitiveComponent>, float>> SavedCullDistances;
        TArray<TPair<TWeakObjectPtr<UPrimitiveComponent>, float>> DesiredCullDistances;
        if (SavedWorld && SavedLevel && (bOpenSublevel || StockCullDistances.Num() > 0))
        {
            const FString LevelPrefix = (SavedWorld->GetName() + TEXT(".") + SavedLevel->GetName() + TEXT(".")).ToLower();
            for (AActor* Actor : SavedLevel->Actors)
            {
                if (!IsValid(Actor))
                    continue;
                const FString ActorPrefix = LevelPrefix + Actor->GetName().ToLower() + TEXT(".");
                for (UActorComponent* Component : Actor->GetComponents())
                {
                    UPrimitiveComponent* Prim = Cast<UPrimitiveComponent>(Component);
                    if (!Prim || Prim->Mobility != EComponentMobility::Static || !Prim->bAllowCullDistanceVolume ||
                        !Prim->IsVisible() || Prim->IsTemplate())
                        continue;
                    const float* StockVal =
                        (Prim->LDMaxDrawDistance == 0.f && !Prim->bNeverDistanceCull)
                        ? StockCullDistances.Find(ActorPrefix + Prim->GetName().ToLower())
                        : nullptr;
                    if (StockVal)
                    {
                        SavedCullDistances.Emplace(Prim, Prim->CachedMaxDrawDistance);
                        DesiredCullDistances.Emplace(Prim, *StockVal);
                        Prim->CachedMaxDrawDistance = *StockVal;
                    }
                    else if (bOpenSublevel)
                    {
                        const float Expected = Prim->bNeverDistanceCull ? 0.f : Prim->LDMaxDrawDistance;
                        if (!FMath::IsNearlyEqual(Prim->CachedMaxDrawDistance, Expected))
                        {
                            SavedCullDistances.Emplace(Prim, Prim->CachedMaxDrawDistance);
                            DesiredCullDistances.Emplace(Prim, Expected);
                            Prim->CachedMaxDrawDistance = Expected;
                        }
                    }
                }
            }
        }
        FDelegateHandle PreSaveCullHandle;
        if (DesiredCullDistances.Num() > 0)
        {
            PreSaveCullHandle = UPackage::PreSavePackageEvent.AddLambda(
                [Package, &DesiredCullDistances](UPackage* Saving)
                {
                    if (Saving != Package)
                        return;
                    for (const auto& Entry : DesiredCullDistances)
                        if (UPrimitiveComponent* Prim = Entry.Key.Get())
                            Prim->CachedMaxDrawDistance = Entry.Value;
                });
        }
        ON_SCOPE_EXIT
        {
            if (PreSaveCullHandle.IsValid())
                UPackage::PreSavePackageEvent.Remove(PreSaveCullHandle);
            for (const auto& Entry : SavedCullDistances)
                if (UPrimitiveComponent* Prim = Entry.Key.Get())
                    Prim->CachedMaxDrawDistance = Entry.Value;
        };
        GConfig->SetArray(WindowsTarget, TEXT("TargetedRHIs"), TArray<FString>(), GEngineIni);
        bool Saved = false;
        {
            // The level's lights keep their inverse-square falloff, which the game's defaults would otherwise turn off.
            FP4LightCookDefaults LightDefaults(Package);
            TArray<AActor*> SavedTransientActors;
            TArray<int32> SavedTransientSlots;
            if (SavedLevel)
            {
                SavedLevel->Actors.RemoveAll([](const AActor* Actor) { return !Actor || Actor->IsPendingKill(); });
                for (int32 i = SavedLevel->Actors.Num() - 1; i >= 0; --i)
                {
                    if (SavedLevel->Actors[i] && SavedLevel->Actors[i]->HasAnyFlags(RF_Transient))
                    {
                        SavedTransientSlots.Add(i);
                        SavedTransientActors.Add(SavedLevel->Actors[i]);
                        SavedLevel->Actors.RemoveAt(i);
                    }
                }
            }
            ON_SCOPE_EXIT
            {
                if (SavedLevel)
                    for (int32 k = SavedTransientSlots.Num() - 1; k >= 0; --k)
                        SavedLevel->Actors.Insert(SavedTransientActors[k], SavedTransientSlots[k]);
                GConfig->SetArray(WindowsTarget, TEXT("TargetedRHIs"), TargetedRHIs, GEngineIni);
            };
            Saved = GEditor->SavePackage(Package, From, From ? RF_Standalone : RF_Public, *(Base + Head), GError, nullptr,
                false, true,
                SAVE_KeepGUID | SAVE_KeepDirty | SAVE_Unversioned | SAVE_NoError | SAVE_Async |
                    (Map ? SAVE_FromAutosave : SAVE_None),
                Target, FDateTime::MinValue(), false);
        }
        ClearMaterialCooks();
        // A cook writes a package as two files, the header and the objects.
        const bool Restored = Source.AwaitAndRestore(Error);
        TArray<uint8> Header, Body;
        bool Split = false, Loaded = false;
        if (MemFs)
        {
            Split = MemFs->TakeBytes(Base + TEXT(".uexp"), Body);
            const bool GotHead = MemFs->TakeBytes(Base + Head, Header);
            Loaded = Saved && Split && GotHead;
            // Restore the previous platform file layer now and drop all remaining in-memory files.
            MemFs.Reset();
        }
        else
        {
            Split = IFileManager::Get().FileExists(*(Base + TEXT(".uexp")));
            Loaded = Saved && Split && FFileHelper::LoadFileToArray(Header, *(Base + Head), FILEREAD_Silent) &&
                FFileHelper::LoadFileToArray(Body, *(Base + TEXT(".uexp")), FILEREAD_Silent);
            // The files are thrown away. They are left where they are when the environment asks for it, to look at.
            if (FPlatformMisc::GetEnvironmentVariable(TEXT("P4_NATIVE_KEEP_LEVEL_COMPARE")).IsEmpty())
                for (const TCHAR* Suffix : {Head, TEXT(".uexp"), TEXT(".ubulk")})
                    IFileManager::Get().Delete(*(Base + Suffix), false, true, true);
        }
        if (!Restored)
            return false;
        if (!Loaded)
        {
            Error = Saved && !Split ? TEXT("level-compare-project-does-not-cook-split-files")
                                    : TEXT("level-compare-cook-failed");
            return false;
        }
        std::vector<uint8> TranslatedHeader(Header.GetData(), Header.GetData() + Header.Num()),
            TranslatedBody(Body.GetData(), Body.GetData() + Body.Num());
        if (!P4TranslateRecoveredFoliageCook(TranslatedHeader, TranslatedBody, Error))
            return false;
        if (!P4TranslateRecoveredLightCook(TranslatedHeader, TranslatedBody, Error))
            return false;
        if (!P4TranslateRecoveredParticleCook(TranslatedHeader, TranslatedBody, Error))
            return false;
        bool NeedsPostProcessMerge = false;
        if (!P4RecoveredPostProcessCookHasFork(TranslatedHeader, TranslatedBody, NeedsPostProcessMerge, Error))
            return false;
        // Without the game's file, a level's merge takes the order its import kept.
        const bool UseKept = NeedsPostProcessMerge && !SourceOrder && Map;
        FString KeptOrder, KeptSource;
        if (UseKept && !KeptPostProcessOrder(World, KeptOrder, KeptSource, Error))
            return false;
        bool RelocationSafe = false;
        if (NeedsPostProcessMerge && SourceOrder && !Map && World->IsA<UBlueprint>())
        {
            // Changing a tagged struct's byte length moves following exports. Only a
            // fully covered class closure is admitted: ordinary decoded UObject tags
            // with a plain identity tail, or completely decoded UClass/UFunction code.
            FFile NativeLayout;
            NativeLayout.Header = TranslatedHeader;
            NativeLayout.Body = TranslatedBody;
            if (!ReadNodes(NativeLayout, Package->GetName(), Error))
                return false;
            TSet<int32> Code;
            try
            {
                const auto Structure = P4MapKit::Blueprint::ReadClassStructure(NativeLayout.Package, NativeLayout.Body);
                if (Structure["kind"].S() != "Blueprint")
                {
                    Error = TEXT("postprocess-cook-relocation-requires-covered-Blueprint");
                    return false;
                }
                Code.Add(int32(Structure["class"]["index"].U()));
                for (const auto& Name : Structure["functions"].Keys())
                    Code.Add(int32(Structure["functions"][Name]["index"].U()));
            }
            catch (const std::exception& Why)
            {
                Error = TEXT("postprocess-cook-native-code-relocation-unqualified: ") + Text(Why.what());
                return false;
            }
            for (int32 Index = 0; Index < NativeLayout.Nodes.Num(); ++Index)
            {
                const FNode& Node = NativeLayout.Nodes[Index];
                const bool CompleteCode = Code.Contains(Index + 1) &&
                    (Node.Class == TEXT("/Script/Engine.BlueprintGeneratedClass") ||
                        Node.Class == TEXT("/Script/CoreUObject.Function"));
                // Qualification is separate from decoded engine/build payloads: only
                // exact stock GUID-only or empty-LOD forms contain no relocatable offsets.
                const bool CompleteFixedComponent = !Node.PlainTail && !CompleteCode &&
                    P4MapKit::ReadPointerFreeComponentTail(
                        TCHAR_TO_UTF8(*Node.Class), NativeLayout.Body, Node.TailStart, Node.TailEnd)
                        .Error.Code.empty();
                if (!Node.Undecoded.IsEmpty() || (!Node.PlainTail && !CompleteCode && !CompleteFixedComponent))
                {
                    Error = TEXT("postprocess-cook-native-tail-relocation-unqualified: ") + Node.Path;
                    return false;
                }
            }
            RelocationSafe = true;
        }
        else if (NeedsPostProcessMerge && (SourceOrder || UseKept) && Map)
        {
            // A level: the merged settings change the byte length of the post-process component, which
            // moves the objects after it in the file. Each object that moves has to hold nothing that says
            // where in the file it is: only the flag every object has, a lighting build's id, a navigation
            // build's mesh (its size is told relative to itself), the levels of detail of a static mesh
            // component, or the world's and the level's lists of objects. Anything else (cooked collision,
            // a brush's model, instances, foliage) refuses the merge, as before.
            FFile NativeLayout;
            NativeLayout.Header = TranslatedHeader;
            NativeLayout.Body = TranslatedBody;
            if (!Read(NativeLayout, Package->GetName(), Error))
                return false;
            std::size_t First = SIZE_MAX;
            for (int32 Index = 1; Index <= NativeLayout.Nodes.Num(); ++Index)
            {
                const FNode& Node = NativeLayout.Nodes[Index - 1];
                if (!P4SameText(Node.Class, TEXT("/Script/P4StubsCore.P4RecoveredPostProcessComponent")))
                    continue;
                if (!Node.Undecoded.IsEmpty() || !Node.PlainTail)
                {
                    Error = TEXT("postprocess-cook-native-tail-relocation-unqualified: ") + Node.Path;
                    return false;
                }
                First = FMath::Min(First, std::size_t(NativeLayout.Package.Exports[Index - 1].Offset));
            }
            for (int32 Index = 1; Index <= NativeLayout.Nodes.Num(); ++Index)
            {
                const FNode& Node = NativeLayout.Nodes[Index - 1];
                if (std::size_t(NativeLayout.Package.Exports[Index - 1].Offset) <= First)
                    continue;
                const bool Moves = Node.Undecoded.IsEmpty() &&
                    (Node.PlainTail || Index == NativeLayout.World || Index == NativeLayout.Level ||
                        Node.EngineTail == TEXT("the id of a lighting build") ||
                        Node.EngineTail == TEXT("the navigation mesh of a navigation build") ||
                        (Node.Lods >= 0 && !NativeLayout.Instanced.Contains(Index)));
                if (!Moves)
                {
                    Error = TEXT("postprocess-cook-native-tail-relocation-unqualified: ") + Node.Path;
                    return false;
                }
            }
            RelocationSafe = true;
        }
        if (UseKept ? !P4TranslateRecoveredPostProcessCookWithOrder(
                          TranslatedHeader, TranslatedBody, KeptOrder, KeptSource, RelocationSafe, Error)
                    : !P4TranslateRecoveredPostProcessCook(TranslatedHeader, TranslatedBody,
                          SourceOrder ? &SourceOrder->Header : nullptr, SourceOrder ? &SourceOrder->Body : nullptr,
                          RelocationSafe, Error))
            return false;
        // The editor cooks collision for Windows; the game reads the same bytes under its own format name.
        {
            P4MapKit::Export::RewrittenPackage Relabelled;
            std::string Why;
            if (!P4MapKit::Export::RelabelPhysXCook(TranslatedHeader, TranslatedBody, Relabelled, Why))
            {
                Error = TEXT("level-cook-collision-format-not-relabelled: ") + Text(Why);
                return false;
            }
            TranslatedHeader = std::move(Relabelled.Header);
        }
        // A relabel (the merge's, the collision format's) writes the names again and so changes the header's size,
        // which the collision payloads' places in the file count in.
        if (!P4PlacePackageInlinePhysicsBulk(TranslatedHeader, TranslatedBody, Error))
            return false;
        // A cook saves every navigation tile a level's meshes hold; the editor's save, only those its navigation bounds
        // cover.
        if (Map && !P4CookNavigationMeshesAsCommandlet(Package, TranslatedHeader, TranslatedBody, Error))
            return false;
        if (!P4TranslateStockEngineFieldCook(Package, TranslatedHeader, TranslatedBody, Error))
            return false;
        if (!P4TranslateGameStockTagCook(Package, TranslatedHeader, TranslatedBody, Error))
            return false;
        if (!P4TranslateGameNativeTailCook(Package, TranslatedHeader, TranslatedBody, Error))
            return false;
        if (Map && !StripIntrinsicCookSlots(TranslatedHeader, TranslatedBody, IntrinsicSlots, Error))
            return false;
        OutHeader = std::move(TranslatedHeader);
        OutBody = std::move(TranslatedBody);
        return true;
    };
    std::vector<uint8> TranslatedHeader, TranslatedBody;
    if (!CookOnce(TranslatedHeader, TranslatedBody))
        return false;
    // The save writes the name table right after its summary and every name in its own order. A translation that adds
    // a name writes the table again after the header and the name after the others (cooked_name_sort.h). The table is
    // put back in its place, and the level is saved once more with one object renamed to a name that comes before every
    // other: the two saves give where each name is referred to, and the names are put in the save's order. The object
    // renamed is the only one of its class in the package, so that the save keeps its objects in the same order. Where
    // that cannot be told exactly, the package keeps the names as the translations left them.
    const auto Place = [](std::vector<uint8>& PlacedHeader, const std::vector<uint8>& PlacedBody, FString& Why)
    {
        P4MapKit::Export::RewrittenPackage Placed;
        std::string Problem;
        if (!P4MapKit::Export::PlaceNamesAfterSummary(PlacedHeader, PlacedBody, Placed, Problem))
        {
            Why = Text(Problem);
            return false;
        }
        PlacedHeader = std::move(Placed.Header);
        return true;
    };
    FString Why;
    if (Map && Place(TranslatedHeader, TranslatedBody, Why) && !P4MapKit::Export::CookedNamesSorted(TranslatedHeader))
    {
        UWorld* Level = Cast<UWorld>(World);
        TArray<UObject*> Inside;
        GetObjectsWithOuter(Package, Inside, true);
        const auto Alone = [&Inside](const UObject* Object)
        {
            int32 Same = 0;
            for (const UObject* Other : Inside)
                Same += Other->GetClass() == Object->GetClass();
            return Same == 1;
        };
        UObject* Renamed = nullptr;
        if (Level && Level->PersistentLevel)
            for (UObject* Candidate : {static_cast<UObject*>(Level->PersistentLevel->Model),
                     static_cast<UObject*>(Level->PersistentLevel->GetWorldSettings(false))})
                if (!Renamed && IsValid(Candidate) && Alone(Candidate))
                    Renamed = Candidate;
        const TCHAR* const Probe = TEXT("*P4NameProbe");
        if (!Renamed || StaticFindObjectFast(nullptr, Renamed->GetOuter(), FName(Probe)))
            Why = TEXT("no object of a class of its own to rename");
        else
        {
            const FString Was = Renamed->GetName();
            const ERenameFlags Quietly =
                REN_DontCreateRedirectors | REN_NonTransactional | REN_ForceNoResetLoaders | REN_DoNotDirty;
            std::vector<uint8> ProbeHeader, ProbeBody;
            bool Probed = false;
            if (Renamed->Rename(Probe, nullptr, Quietly))
            {
                Probed = CookOnce(ProbeHeader, ProbeBody);
                Renamed->Rename(*Was, nullptr, Quietly);
            }
            if (!Probed)
                Why = Error.IsEmpty() ? FString(TEXT("the probe's object was not renamed")) : Error;
            else if (Place(ProbeHeader, ProbeBody, Why))
            {
                P4MapKit::Export::RewrittenPackage Sorted;
                std::string Problem;
                if (P4MapKit::Export::SortCookedNames(TranslatedHeader, TranslatedBody, ProbeHeader, ProbeBody,
                        TCHAR_TO_UTF8(Probe), Sorted, Problem))
                {
                    TranslatedHeader = std::move(Sorted.Header);
                    TranslatedBody = std::move(Sorted.Body);
                }
                else
                    Why = Text(Problem);
            }
            Error.Reset();
        }
    }
    if (!Why.IsEmpty())
        UE_LOG(LogTemp, Display, TEXT("%s keeps names in the order its translations left them: %s"), *Package->GetName(),
            *Why);
    // Placing and sorting the names changes the header's size too.
    if (!P4PlacePackageInlinePhysicsBulk(TranslatedHeader, TranslatedBody, Error))
        return false;
    TArray<uint8> Header, Body;
    Header.Reset();
    Header.Append(TranslatedHeader.data(), int32(TranslatedHeader.size()));
    Body.Reset();
    Body.Append(TranslatedBody.data(), int32(TranslatedBody.size()));
    if (!KeepAt.IsEmpty() &&
        (!FFileHelper::SaveArrayToFile(Header, *(KeepAt + Head)) ||
            !FFileHelper::SaveArrayToFile(Body, *(KeepAt + TEXT(".uexp")))))
    {
        Error = TEXT("level-compare-copy-not-written");
        return false;
    }
    Out.Header.assign(Header.GetData(), Header.GetData() + Header.Num());
    Out.Body.assign(Body.GetData(), Body.GetData() + Body.Num());
    const bool Parsed = Map ? Read(Out, Package->GetName(), Error)
                            : ReadNodes(Out, Package->GetName(), Error) && ReadTables(Out, false, Error);
    return Parsed && ExcludeIntrinsicCookSlots(Out, IntrinsicSlots, Error);
}

TArray<FString> OriginalLightingLines(const FFile& Game)
{
    TArray<FString> Lighting;
    const FDecodedValue* Registry = Game.Node(Game.Level).Values.Field("MapBuildData");
    Lighting.Add(TEXT("registry\t") +
        (Registry && Registry->Kind == FDecodedValue::EKind::String ? Text(Registry->Text) : FString()));
    for (const FNode& Node : Game.Nodes)
        if (Node.LightingIds.Num())
            Lighting.Add(Node.Path + TEXT("\t") + FString::Join(Node.LightingIds, TEXT(",")));
    for (const FNode& Node : Game.Nodes)
    {
        // Preserve only an actual complete serialized Engine Guid, exactly as in
        // strict import. Omitted actors remain original game content; this record
        // supplies source lighting identities, never editable actor admission.
        const FDecodedValue* Value = Node.Values.Field("LightGuid");
        if (!Value || Value->Kind != FDecodedValue::EKind::Object || Value->Fields.size() != 4)
            continue;
        uint32 Words[4];
        int32 Count = 0;
        for (const char* Name : {"A", "B", "C", "D"})
        {
            const FDecodedValue* Part = Value->Field(Name);
            if (!Part || Part->Kind != FDecodedValue::EKind::Number || Part->Text.empty() || Part->Text.size() > 11)
                break;
            const FString Token = Text(Part->Text);
            const int64 Number = FCString::Strtoi64(*Token, nullptr, 10);
            if (Number < MIN_int32 || Number > MAX_int32 || FString::Printf(TEXT("%lld"), Number) != Token)
                break;
            Words[Count++] = uint32(int32(Number));
        }
        if (Count == 4)
            Lighting.Add(TEXT("light\t") + Node.Path + TEXT("\t") +
                FGuid(Words[0], Words[1], Words[2], Words[3]).ToString(EGuidFormats::Digits));
    }
    return Lighting;
}

// Lines as one short text, and back: the length of the text in bytes, then the text packed.
FString Pack(const TArray<FString>& Content)
{
    const FTCHARToUTF8 Plain(*FString::Join(Content, TEXT("\n")));
    if (!Plain.Length())
        return TEXT("0:");
    TArray<uint8> Packed;
    int32 Size = FCompression::CompressMemoryBound(NAME_Zlib, Plain.Length());
    Packed.SetNumUninitialized(Size);
    if (!FCompression::CompressMemory(NAME_Zlib, Packed.GetData(), Size, Plain.Get(), Plain.Length()))
        return FString();
    Packed.SetNum(Size);
    return FString::Printf(TEXT("%d:"), Plain.Length()) + FBase64::Encode(Packed);
}

bool Unpack(const FString& Text, TArray<FString>& Content)
{
    int32 Colon = INDEX_NONE;
    TArray<uint8> Packed, Plain;
    if (!Text.FindChar(TEXT(':'), Colon))
        return false;
    const int32 Size = FCString::Atoi(*Text.Left(Colon));
    if (Size < 0 || Size > 512 * 1024 * 1024 || !FBase64::Decode(Text.Mid(Colon + 1), Packed))
        return false;
    Plain.SetNumZeroed(Size + 1);
    if (Size && !FCompression::UncompressMemory(NAME_Zlib, Plain.GetData(), Size, Packed.GetData(), Packed.Num()))
        return false;
    Content.Reset();
    if (!Size)
        return true;
    const FUTF8ToTCHAR Wide(reinterpret_cast<const ANSICHAR*>(Plain.GetData()), Size);
    FString(Wide.Length(), Wide.Get()).ParseIntoArray(Content, TEXT("\n"), false);
    return true;
}
} // namespace P4LevelContent

FP4CookedTableRowObservation P4ObserveCookedTableRowsNative(UDataTable* Table)
{
    FP4CookedTableRowObservation Result;
    const auto Refuse = [&](EP4CookedTableRowObservationError Error, const FString& Detail)
    {
        Result.Error = Error;
        Result.ErrorDetail = Detail;
        return Result;
    };
    if (!IsInGameThread())
        return Refuse(
            EP4CookedTableRowObservationError::WrongThread, TEXT("table-row-observation-requires-game-thread"));
    if (!IsValid(Table) || !Table->RowStruct)
        return Refuse(EP4CookedTableRowObservationError::InvalidTable, TEXT("table-row-observation-invalid-table"));
    TStrongObjectPtr<UDataTable> Held(Table);
    Result.Package = Table->GetOutermost()->GetName();
    Result.AssetPath = Table->GetPathName();
    P4LevelContent::FFile File;
    FString Error;
    if (!P4LevelContent::Cooked(Table, false, File, Error))
        return Refuse(EP4CookedTableRowObservationError::CookFailed, Error);
    if (!P4LevelContent::ReadTables(File, true, Error, true))
        return Refuse(EP4CookedTableRowObservationError::RowsUnreadable, Error);
    for (int32 Index = 1; Index <= File.Nodes.Num(); ++Index)
    {
        const P4LevelContent::FNode& Node = File.Node(Index);
        if (Node.Outer != 0 || !Node.Name.Equals(Table->GetName(), ESearchCase::CaseSensitive) ||
            !Node.Class.Equals(TEXT("/Script/Engine.DataTable"), ESearchCase::CaseSensitive))
            continue;
        const P4LevelContent::FTableRows* Rows = File.Tables.Find(Index);
        const P4MapKit::FDecodedValue* Struct = Node.Values.Field("RowStruct");
        if (!Rows || !Struct || Struct->Kind != P4MapKit::FDecodedValue::EKind::String ||
            Rows->Names.Num() != Rows->Rows.Num())
            return Refuse(
                EP4CookedTableRowObservationError::RowsUnreadable, TEXT("table-row-observation-cooked-rows-not-read"));
        Result.RowStruct = UTF8_TO_TCHAR(Struct->Text.c_str());
        Result.RowNames = Rows->Names;
        Result.Rows = Rows->Rows;
        return Result;
    }
    return Refuse(
        EP4CookedTableRowObservationError::TableNotFound, TEXT("table-row-observation-cooked-table-not-found"));
}

// Only complete native layouts whose file positions are either absent or handled by the
// texture relocator may move when the stored engine fields enter the cooked tag stream.
bool P4ValidateStockEngineCookRelocation(
    const std::vector<uint8>& Header, const std::vector<uint8>& Body, FString& Error)
{
    using namespace P4LevelContent;
    FFile File;
    File.Header = Header;
    File.Body = Body;
    if (!ReadNodes(File, FString(), Error))
        return false;
    bool Map = false;
    for (const FNode& Node : File.Nodes)
        Map = Map || Node.Class == TEXT("/Script/Engine.World");
    if (Map)
    {
        File = FFile();
        File.Header = Header;
        File.Body = Body;
        if (!Read(File, FString(), Error))
            return false;
    }
    TSet<int32> Code;
    for (const FNode& Node : File.Nodes)
        if (Node.Class == TEXT("/Script/Engine.BlueprintGeneratedClass"))
        {
            try
            {
                const auto Structure = P4MapKit::Blueprint::ReadClassStructure(File.Package, File.Body);
                if (Structure["kind"].S() != "Blueprint")
                    break;
                Code.Add(int32(Structure["class"]["index"].U()));
                for (const auto& Name : Structure["functions"].Keys())
                    Code.Add(int32(Structure["functions"][Name]["index"].U()));
            }
            catch (const std::exception& Why)
            {
                Error = TEXT("stock-engine-field-cook-code-unreadable: ") + Text(Why.what());
                return false;
            }
            break;
        }
    for (int32 Index = 1; Index <= File.Nodes.Num(); ++Index)
    {
        const FNode& Node = File.Node(Index);
        if (!Node.Undecoded.IsEmpty())
        {
            Error = TEXT("stock-engine-field-cook-properties-unreadable: ") + Node.Path;
            return false;
        }
        // Skeletons, skinned meshes and sequences are read whole by the skinned reader: their arrays are
        // written inline in one piece and a stream outside the file refuses, so they hold no file positions.
        // A particle module's required data is its cutout geometry, read whole (P4OriginalParticleCutout).
        // Static foliage contains only identity and package indices, read in full by Read().
        // Appending imports preserves those indices; it has no absolute file offsets to relocate.
        if (Node.PlainTail || Code.Contains(Index) || Node.Lods >= 0 || File.Instanced.Contains(Index) ||
            File.Brushes.Contains(Index) || File.Foliage.Contains(Index) || Node.Physics || Node.PhysicsBody ||
            Node.Skinned || Node.ParticleRequired || Index == File.World || Index == File.Level ||
            Node.Class == TEXT("/Script/Engine.Texture2D"))
            continue;
        // A sequence the skinned reader does not decode (curves, another codec) still holds no file position: its
        // cooked data is written inline (FCompressedAnimSequence::SerializeCompressedData), and the bulk form is
        // only for a target with memory-mapped animation, which the export's WindowsNoEditor cook is not.
        if (Node.Class == TEXT("/Script/Engine.AnimSequence"))
            continue;
        if (Node.Class == TEXT("/Script/Landscape.LandscapeMaterialInstanceConstant"))
        {
            // UMaterialInstance::Serialize writes its resource count after UObject identity.
            // Nonempty resources are a FMaterialResourceMemoryWriter archive: a local name
            // table, relative resource locations and one length-prefixed memory buffer.
            // Its Tell/Seek and FNames are relative to that buffer, not the enclosing package
            // (Material.cpp SerializeInlineShaderMaps; MaterialShared.cpp SerializeToParentArchive).
            P4MapKit::FByteReader Reader(Body, Node.TailStart, Node.TailEnd);
            std::size_t Resources = 0;
            bool Safe = P4MapKit::LevelNative::ObjectId(Reader) && Reader.Count(Resources, 64);
            if (Safe && Resources)
            {
                std::size_t Names = 0, Locations = 0, Bytes = 0;
                std::string Name;
                Safe = Reader.Count(Names, 1000000);
                for (std::size_t At = 0; Safe && At < Names; ++At)
                    Safe = Reader.String(Name) && Reader.Skip(4);
                Safe = Safe && Reader.Count(Locations, 64) && Locations == Resources;
                std::vector<uint32> Offsets;
                for (std::size_t At = 0; Safe && At < Locations; ++At)
                {
                    uint32 Offset = 0;
                    uint64 Feature = 0, Quality = 0;
                    Safe = Reader.U32(Offset) && Reader.Unsigned(1, Feature) && Reader.Unsigned(1, Quality) &&
                        Feature < uint64(ERHIFeatureLevel::Num) && Quality <= uint64(EMaterialQualityLevel::Num) &&
                        (At ? Offset > Offsets.back() : Offset == 0);
                    if (Safe)
                        Offsets.push_back(Offset);
                }
                Safe = Safe && Reader.Count(Bytes, 64 * 1024 * 1024) && Bytes == Reader.Limit() - Reader.Tell();
                for (uint32 Offset : Offsets)
                    Safe = Safe && Offset < Bytes;
                if (Safe)
                    Safe = Reader.Skip(Bytes);
            }
            if (Safe && Reader.Tell() == Node.TailEnd)
                continue;
        }
        if (Node.Class == TEXT("/Script/Engine.Model"))
        {
            const auto Model = P4MapKit::ReadModelNative(Body, Node.TailStart, Node.TailEnd);
            if (Model.Error.Code.empty() && Model.End == Node.TailEnd)
                continue;
        }
        if (Node.EngineTail == TEXT("the id of a lighting build") ||
            Node.EngineTail == TEXT("the navigation mesh of a navigation build") ||
            Node.EngineTail == TEXT("a landscape component's grass data, none, and the flags of a cook") ||
            Node.EngineTail == TEXT("the collision a cook makes from a landscape's heights"))
            continue;
        if (Node.Class == TEXT("/Script/Engine.BodySetup"))
        {
            P4MapKit::FByteBulkContext Context;
            Context.HeaderSize = File.Package.HeaderSize;
            Context.FileSizes[0] = int64(Body.size());
            const auto Bulk = P4MapKit::ReadInlinePhysicsBodyBulk(
                Body, File.Package.Names, Node.TailStart, Node.TailEnd, Context);
            if (Bulk.Error.Code.empty())
                continue; // Its absolute bulk headers are rebased by the package relocator.
        }
        Error = TEXT("stock-engine-field-cook-native-tail-relocation-unqualified: ") + Node.Path + TEXT(" (") +
            Node.Class + TEXT(")");
        return false;
    }
    Error.Reset();
    return true;
}
