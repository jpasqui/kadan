#include "P4MaterialNotDrawn.h"
#include "P4Common.h"
#include "P4ExportContainer.h"
#include "P4GamePaths.h"
#include "P4GameReplacement.h"
#include "P4KadanContainerIndex.h"
#include "P4MaterialGameSettings.h"
#include "P4MaterialReferenceContext.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstance.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "StaticMeshResources.h"
#include "UObject/Package.h"
#include "P4MapKitCore/package_reader.h"

namespace NotDrawn = P4MapKit::MaterialNotDrawn;

namespace
{
FString FromUtf8(const std::string& Value) { return UTF8_TO_TCHAR(Value.c_str()); }
std::string ToUtf8(const FString& Value) { return TCHAR_TO_UTF8(*Value); }

NotDrawn::FLink DecidingLink(NotDrawn::EOrder Order, const std::string& Name)
{
    NotDrawn::FLink Out;
    Out.Decides = true;
    Out.Result = {Order, Name, std::string()};
    return Out;
}

// An asset by its package; a material inside another asset by its object path.
FString KeyOf(const UMaterialInterface* Material)
{
    return Material->GetOuter() && Material->GetOuter()->IsA<UPackage>() ? Material->GetOutermost()->GetName()
                                                                         : Material->GetPathName();
}

NotDrawn::EOrder OrderOf(EC4MaterialDrawOrder Order)
{
    return Order == C4MDO_Default ? NotDrawn::EOrder::Default
        : Order == C4MDO_GroundSoft ? NotDrawn::EOrder::GroundSoft
        : Order == C4MDO_XluUseSceneColor ? NotDrawn::EOrder::SceneColor
                                          : NotDrawn::EOrder::Unknown;
}
} // namespace

FP4MaterialNotDrawn::FP4MaterialNotDrawn() = default;

FP4MaterialNotDrawn::FP4MaterialNotDrawn(const FP4KadanImportSettings& InContainers,
                                         const FP4ExportGameInventory& InInventory)
    : Containers(InContainers), Inventory(&InInventory)
{}

FP4MaterialNotDrawn::~FP4MaterialNotDrawn() = default;

FString FP4MaterialNotDrawn::Summary(TArray<FString> Issues)
{
    if (Issues.Num() == 0)
        return FString();
    Issues.Sort();
    if (Issues.Num() == 1)
        return Issues[0];
    return Issues[0] + (Issues.Num() == 2 ? FString(TEXT(" 1 more mesh component has the same problem."))
                                          : FString::Printf(TEXT(" %d more mesh components have the same problem."),
                                                Issues.Num() - 1));
}

FString FP4MaterialNotDrawn::ReviewNote(UObject* Asset)
{
    FP4MaterialNotDrawn Check;
    TArray<FString> Issues;
    if (UWorld* World = Cast<UWorld>(Asset))
        Check.LevelIssues(World, FString(), Issues);
    else if (UBlueprint* Blueprint = Cast<UBlueprint>(Asset))
        Check.BlueprintIssues(Blueprint, FString(), Issues);
    return Summary(MoveTemp(Issues));
}

void FP4MaterialNotDrawn::LevelIssues(UWorld* World, const FString& Name, TArray<FString>& Out)
{
    if (IsValid(World) && World->PersistentLevel)
        ObjectsIssues(World, Name, false, Out);
}

void FP4MaterialNotDrawn::ActorIssues(AActor* Actor, const FString& Name, TArray<FString>& Out)
{
    if (IsValid(Actor))
        ObjectsIssues(Actor, Name, false, Out);
}

void FP4MaterialNotDrawn::BlueprintIssues(UBlueprint* Blueprint, const FString& Name, TArray<FString>& Out)
{
    if (IsValid(Blueprint))
        ObjectsIssues(Blueprint, Name, true, Out);
}

void FP4MaterialNotDrawn::ObjectsIssues(UObject* Root, const FString& Name, bool Templates, TArray<FString>& Out)
{
    // The same objects the export's review of the creator's references reads, which refuses what this cannot gather.
    TArray<UObject*> Objects;
    FString Error;
    if (!P4GatherCreatorReferenceObjects(Root, Objects, Error))
        return;
    for (UObject* Object : Objects)
    {
        // Only static meshes: the rule is not known for other kinds of mesh.
        UStaticMeshComponent* Component = Cast<UStaticMeshComponent>(Object);
        if (!Component || Component->IsEditorOnly())
            continue;
        FString Actor;
        if (!Templates)
        {
            const AActor* Owner = Component->GetOwner();
            if (Component->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject) || !Owner || Owner->IsEditorOnly() ||
                Owner->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject))
                continue;
            Actor = Owner->GetActorLabel();
        }
        ComponentIssues(Component, Name, Actor, Out);
    }
}

void FP4MaterialNotDrawn::ComponentIssues(
    UStaticMeshComponent* Component, const FString& Name, const FString& Actor, TArray<FString>& Out)
{
    UStaticMesh* Mesh = Component->GetStaticMesh();
    if (!Mesh || !Mesh->RenderData)
        return;
    const int32 Count = FMath::Min(Component->GetNumMaterials(), 256);
    // A component that keeps its template's mesh and materials is checked where they are set: in the creator's
    // Blueprint, or not at all in one of the game's.
    const UStaticMeshComponent* Template = Cast<UStaticMeshComponent>(Component->GetArchetype());
    if (Template && Template != Component && Template->GetStaticMesh() == Mesh)
    {
        int32 Slot = 0;
        while (Slot < Count && Template->GetMaterial(Slot) == Component->GetMaterial(Slot))
            ++Slot;
        if (Slot == Count)
            return;
    }
    const TArray<FName> SlotNames = Component->GetMaterialSlotNames();
    // A component Blueprint's defaults go by the Blueprint's name.
    const bool Defaults = Component->HasAnyFlags(RF_ClassDefaultObject);
    FString ComponentName = Defaults ? Component->GetClass()->GetName() : Component->GetName();
    ComponentName.RemoveFromEnd(Defaults ? TEXT("_C") : TEXT("_GEN_VARIABLE"));
    NotDrawn::FWhere Where;
    Where.Level = ToUtf8(Name);
    Where.Actor = ToUtf8(Actor);
    Where.Component = ToUtf8(ComponentName);
    Where.Mesh = ToUtf8(Mesh->GetOutermost()->GetName());
    const auto UseOf = [&](int32 Slot)
    {
        NotDrawn::FUse Use;
        Use.Slot = Slot;
        if (SlotNames.IsValidIndex(Slot) && !SlotNames[Slot].IsNone())
            Use.SlotName = ToUtf8(SlotNames[Slot].ToString());
        const UMaterialInterface* Material = Component->GetMaterial(Slot);
        Use.Material = Material ? ToUtf8(KeyOf(Material)) : std::string("no material");
        return Use;
    };
    const auto& Lods = Mesh->RenderData->LODResources;
    for (int32 Lod = 0; Lod < Lods.Num(); ++Lod)
    {
        // The slots this LOD draws. A LOD that draws with one material is drawn whole, whatever its draw order.
        TArray<int32> Slots;
        TSet<UMaterialInterface*> Materials;
        for (const FStaticMeshSection& Section : Lods[Lod].Sections)
            if (Section.NumTriangles > 0 && Section.MaterialIndex >= 0 && Section.MaterialIndex < Count &&
                !Slots.Contains(Section.MaterialIndex))
            {
                Slots.Add(Section.MaterialIndex);
                Materials.Add(Component->GetMaterial(Section.MaterialIndex));
            }
        if (Materials.Num() < 2)
            continue;
        Slots.Sort();
        Where.Lod = Lod;
        std::vector<NotDrawn::FSection> Sections;
        bool Unread = false;
        for (const int32 Slot : Slots)
        {
            const NotDrawn::FResult Result = Decide(Component->GetMaterial(Slot));
            if (Result.Order == NotDrawn::EOrder::Unknown)
            {
                // The editor's check leaves what it cannot read to export, which says it could not read it.
                if (Containers)
                    Out.Add(FromUtf8(NotDrawn::Unreadable(Where, UseOf(Slot), Result.Why)));
                Unread = true;
                break;
            }
            Sections.push_back({Slot, Result.Order});
        }
        if (Unread)
        {
            if (Containers)
                return;
            continue;
        }
        const std::vector<int> Left = NotDrawn::LeftOut(Sections);
        if (Left.empty())
            continue;
        NotDrawn::FUse Soft;
        for (const NotDrawn::FSection& Section : Sections)
            if (Section.Order == NotDrawn::EOrder::GroundSoft)
            {
                Soft = UseOf(Section.Slot);
                break;
            }
        std::vector<NotDrawn::FUse> Uses;
        for (const int Slot : Left)
        {
            NotDrawn::FUse Use = UseOf(Slot);
            if (Component->GetMaterial(Slot))
                Use.Plain = ToUtf8(PlainFor(FromUtf8(Use.Material)));
            Uses.push_back(Use);
        }
        // One sentence for a component: its first LOD that the game will not draw whole.
        Out.Add(FromUtf8(NotDrawn::Note(Where, Soft, Uses)));
        return;
    }
}

NotDrawn::FResult FP4MaterialNotDrawn::Decide(UMaterialInterface* Material)
{
    if (!Material)
        return {NotDrawn::EOrder::Default, std::string(), std::string()};
    const FString Key = KeyOf(Material);
    Known.Add(Key, Material);
    return DecidePackage(Key);
}

NotDrawn::FResult FP4MaterialNotDrawn::DecidePackage(const FString& Key)
{
    if (const NotDrawn::FResult* Done = Decided.Find(Key))
        return *Done;
    const auto Read = [this](const std::string& Next, NotDrawn::FLink& Out, std::string& Why)
    {
        FString Problem;
        const bool Found = ReadLink(FromUtf8(Next), Out, Problem);
        Why = ToUtf8(Problem);
        return Found;
    };
    const NotDrawn::FResult Result = NotDrawn::DrawOrder(ToUtf8(Key), Read);
    Decided.Add(Key, Result);
    return Result;
}

bool FP4MaterialNotDrawn::ReadLink(const FString& Key, NotDrawn::FLink& Out, FString& Why)
{
    const FString Package = FPackageName::ObjectPathToPackageName(Key);
    if (IsGameLink(Package))
        return ReadCooked(Package, Out, Why);
    UMaterialInterface* Material = Known.FindRef(Key);
    if (!Material)
    {
        Material = LoadObject<UMaterialInterface>(nullptr, *P4ObjectPathOf(Package), nullptr, LOAD_NoWarn | LOAD_Quiet);
        if (!Material)
        {
            Why = TEXT("it is not a material of the project");
            return false;
        }
        Known.Add(Key, Material);
    }
    const std::string Name = ToUtf8(Key);
    if (const UMaterialInstance* Instance = Cast<UMaterialInstance>(Material))
    {
        // An instance without a parent draws with the engine's default material.
        if (!Instance->Parent)
        {
            Out = DecidingLink(NotDrawn::EOrder::Default, Name);
            return true;
        }
        const FString Parent = KeyOf(Instance->Parent);
        Known.Add(Parent, Instance->Parent);
        Out.Parent = ToUtf8(Parent);
        return true;
    }
    if (const UMaterial* Master = Cast<UMaterial>(Material))
    {
        // What Kadan cooks: the master's settings, or the defaults when it has none. The editor's check cannot tell
        // such a master of the mod's from an import of the game's that kept no settings, so it does not decide it.
        const UP4MaterialGameSettings* Settings = UP4MaterialGameSettings::Find(Master);
        if (!Settings && !Containers)
        {
            Why = TEXT("the project holds no C4 settings for it");
            return false;
        }
        Out = DecidingLink(Settings ? OrderOf(Settings->C4MaterialDrawOrder) : NotDrawn::EOrder::Default, Name);
        if (Out.Result.Order == NotDrawn::EOrder::Unknown)
            Out.Result.Why = Name + ": Kadan does not know its draw order";
        return true;
    }
    Why = TEXT("it is not a material");
    return false;
}

bool FP4MaterialNotDrawn::IsGameLink(const FString& Package)
{
    if (!Inventory || !Inventory->Contains(FName(*Package)))
        return false;
    if (const bool* Game = GameLinks.Find(Package))
        return *Game;
    // The mod's edited copy of a game instance ships in place of the game's, so it is read as Kadan cooks it.
    const bool Game = !P4IsGameReplacementPackage(Package);
    GameLinks.Add(Package, Game);
    return Game;
}

bool FP4MaterialNotDrawn::ReadCooked(const FString& Package, NotDrawn::FLink& Out, FString& Why)
{
    if (const auto* Done = Cooked.Find(Package))
    {
        Out = Done->Key;
        Why = Done->Value;
        return Why.IsEmpty();
    }
    NotDrawn::FLink Link;
    FString Problem;
    const bool Read = [&] {
        if (!Containers)
            return false;
        if (!Index && IndexError.IsEmpty())
        {
            auto Listed = MakeUnique<FP4KadanContainerIndex>();
            if (P4KadanReadContainerIndex(*Containers, *Listed, IndexError))
                Index = MoveTemp(Listed);
            else if (IndexError.IsEmpty())
                IndexError = TEXT("the game's containers could not be listed");
        }
        if (!Index)
        {
            Problem = IndexError;
            return false;
        }
        // The importer's converted copy of the game's package, as FP4GameMaterialUsage reads a master's.
        FString Relative;
        const FString Root =
            FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Kadan/Preview/BootstrapSource"));
        if (!Index->Resolve(Package, Relative, Problem) ||
            !P4KadanConvertOriginal(*Containers, *Index, Package, Root, Problem) ||
            !P4KadanExtractedPackageReady(Root / Relative, Package, Problem))
            return false;
        std::vector<std::uint8_t> Head, Body;
        if (!P4LoadFileBytes(Root / Relative, Head) ||
            !P4LoadFileBytes(FPaths::ChangeExtension(Root / Relative, TEXT("uexp")), Body))
            return false;
        const P4MapKit::FPackageInventory Header = P4MapKit::ReadPackageHeader(Head, Body.size());
        P4MapKit::FMaterialCookedRecord Record;
        P4MapKit::FReadError Error;
        if (!P4MapKit::ReadMaterialCookedRecord(Header, Body, Record, Error))
        {
            Problem = FromUtf8(Error.Code);
            return false;
        }
        Record.Package = ToUtf8(Package);
        Link = NotDrawn::CookedLink(Record);
        return true;
    }();
    if (!Read && Problem.IsEmpty())
        Problem = TEXT("its files could not be read");
    Cooked.Add(Package, TPair<NotDrawn::FLink, FString>(Link, Read ? FString() : Problem));
    Out = Link;
    Why = Read ? FString() : Problem;
    return Read;
}

FString FP4MaterialNotDrawn::PlainFor(const FString& Material)
{
    const FString Plain = FromUtf8(NotDrawn::PlainName(ToUtf8(Material)));
    if (Plain.IsEmpty() || Plain.Contains(TEXT(".")))
        return FString();
    // Named only when the game or the project has it, and its draw order is GroundSoft.
    if (!(Inventory && Inventory->Contains(FName(*Plain))) && !FindPackage(nullptr, *Plain) &&
        !FPackageName::DoesPackageExist(Plain))
        return FString();
    return DecidePackage(Plain).Order == NotDrawn::EOrder::GroundSoft ? Plain : FString();
}
