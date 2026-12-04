#if P4_MAPKIT_TESTS
#include "P4ExportDriverTestShared.h"
#include "P4BuildObjectPreview.h"
#include "P4ExportNavigation.h"
#include "P4ExportNavigationWorld.h"
#include "P4GameNavigationTestSupport.h"
#include "P4GamePreviewNavigation.h"
#include "P4NativeConstructionPreview.h"
#include "AI/Navigation/NavLinkDefinition.h"
#include "Components/ChildActorComponent.h"
#include "Containers/Ticker.h"
#include "Editor.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"
#include "NavLinkComponent.h"

namespace P4ExportNavigationTest
{
// The .nav file's navigation meshes (P4ExportNavigationAutomation.cpp).
bool Meshes(const TArray<uint8>& File, FString& Package, TMap<FString, P4MapKit::NavigationExport::BuiltMesh>& Out);
}

namespace
{
bool Derives(const UClass* Class, const TCHAR* Name)
{
    for (; Class; Class = Class->GetSuperClass())
        if (Class->GetName() == Name)
            return true;
    return false;
}

bool IsGeyser(const AActor* Actor)
{
    if (!Actor)
        return false;
    for (const UActorComponent* Component : Actor->GetComponents())
        if (Component && Derives(Component->GetClass(), TEXT("GeyserAIComponent")))
            return true;
    return false;
}

// The first point link of the geyser's one link proxy, read by its fields as the preview reads it.
FNavigationLink* ProxyLink(AActor* Geyser, AActor*& Proxy)
{
    FNavigationLink* Found = nullptr;
    Proxy = nullptr;
    TInlineComponentArray<UChildActorComponent*> Children(Geyser);
    for (UChildActorComponent* Child : Children)
    {
        AActor* Each = Child ? Child->GetChildActor() : nullptr;
        FArrayProperty* Field = Each && Derives(Each->GetClass(), TEXT("CarrotNavLinkProxy"))
            ? FindFProperty<FArrayProperty>(Each->GetClass(), TEXT("PointLinks"))
            : nullptr;
        const FStructProperty* Inner = Field ? CastField<FStructProperty>(Field->Inner) : nullptr;
        if (!Inner || Inner->Struct != FNavigationLink::StaticStruct())
            continue;
        FScriptArrayHelper Held(Field, Field->ContainerPtrToValuePtr<void>(Each));
        if (!Held.Num())
            continue;
        if (Found)
            return nullptr;
        Found = reinterpret_cast<FNavigationLink*>(Held.GetRawPtr(0));
        Proxy = Each;
    }
    return Found;
}

// Where the geyser's NavLink lands, in the world.
bool Landing(AActor* Geyser, FVector& Out)
{
    const UNavLinkComponent* NavLink = Geyser->FindComponentByClass<UNavLinkComponent>();
    if (!NavLink || !NavLink->Links.Num())
        return false;
    Out = NavLink->GetComponentTransform().TransformPosition(NavLink->Links[0].Right);
    return true;
}

FString Describe(const FNavigationLink& Link)
{
    const UClass* Area = Link.GetAreaClass();
    return FString::Printf(TEXT("%s to %s, direction %d, snap %d, area %s"), *Link.Left.ToString(), *Link.Right.ToString(),
        int32(Link.Direction), int32(Link.bUseSnapHeight), Area ? *Area->GetName() : TEXT("none"));
}

// The proxy's link runs from the proxy to the NavLink's landing.
bool Placed(AActor* Geyser)
{
    AActor* Proxy = nullptr;
    const FNavigationLink* Link = ProxyLink(Geyser, Proxy);
    FVector World;
    if (!Link || !Landing(Geyser, World))
        return false;
    return Link->Left.Equals(FVector::ZeroVector, 0.01f) &&
        Link->Right.Equals(Proxy->GetActorTransform().InverseTransformPosition(World), 0.01f);
}

// Recast's x is Unreal's -X and its z Unreal's -Y.
bool Above(const float* Recast, const FVector& Point)
{
    return FMath::Abs(Recast[0] + Point.X) < 2.f && FMath::Abs(Recast[2] + Point.Y) < 2.f;
}

// The point links of the file's meshes that run from From to To, seen from above, each told in Notes: its mesh, its
// ends from From and To, and its polygon's area.
int32 LinksBetween(const TMap<FString, P4MapKit::NavigationExport::BuiltMesh>& Meshes, const FVector& From,
    const FVector& To, TArray<FString>& Notes)
{
    const auto Unreal = [](const float* Recast) { return FVector(-Recast[0], -Recast[2], Recast[1]); };
    int32 Count = 0;
    for (const auto& Mesh : Meshes)
        if (!Mesh.Key.Contains(TEXT("Hero")))
            for (const auto& Tile : Mesh.Value.Tiles)
                for (const auto& Link : Tile.PointLinks)
                    if (Above(Link.Pos.data(), From) && Above(Link.Pos.data() + 3, To))
                    {
                        ++Count;
                        FString Area = TEXT("?");
                        uint16 PolyFlags = 0;
                        if (Link.Polygon < Tile.Polys.size())
                        {
                            const auto& Poly = Tile.Polys[Link.Polygon];
                            PolyFlags = Poly.Flags;
                            Area = FString::FromInt(Poly.Area);
                            for (const auto& Id : Mesh.Value.AreaIds)
                                if (Id.second == Poly.Area)
                                    Area = UTF8_TO_TCHAR(Id.first.c_str());
                        }
                        Notes.Add(FString::Printf(TEXT("%s: start %s from it, end %s from the landing, area %s, flags %d, ")
                                                      TEXT("link flags %d, user id %u"),
                            *Mesh.Key, *(Unreal(Link.Pos.data()) - From).ToString(),
                            *(Unreal(Link.Pos.data() + 3) - To).ToString(), *Area, int32(PolyFlags),
                            int32(Link.Flags), Link.UserId));
                    }
    return Count;
}
} // namespace

// The geyser of Cave011_F00 (GGeyser_C). The first link of its NavLinkProxy child is the geyser's link in the
// navigation (core/geyser_link.h): the game's levels hold it from the proxy to the landing of the geyser's NavLink
// component, and its class holds 50 units of it. The preview puts it there for a new or changed geyser. The geyser keeps
// the map's own link while previews are out. A copy of the map, which the navigation export builds, makes the proxies
// again from their templates; the previews put their links back there too, and the export's file then has the link of
// a geyser added to the map. (Cave018 has more geysers, but its Objects layer is not imported: a C4Stencil value on a
// spline mesh.)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4GeyserLinkPreviewTest, "P4MapKit.Editor.GeyserLinkPreviewCave011",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4GeyserLinkPreviewTest::RunTest(const FString&)
{
    using namespace P4ExportDriverTest;
    const TCHAR* const Cave = TEXT("/Game/Carrot4/Maps/Madori/Cave/Cave011/Cave011_F00/Cave011_F00_P");
    const FString Root = FPlatformMisc::GetEnvironmentVariable(TEXT("P4_NATIVE_ROOT"));
    if (Root.IsEmpty() || FPlatformMisc::GetEnvironmentVariable(TEXT("P4_NATIVE_ORIGINAL_CONTAINERS")).IsEmpty())
    {
        AddWarning(TEXT("P4MapKit test not run. GeyserLinkPreviewCave011 was not exercised. Set P4_NATIVE_ROOT and ")
                       TEXT("P4_NATIVE_ORIGINAL_CONTAINERS."));
        return true;
    }
    FP4ExportModRequest Request;
    FP4ModNames Names;
    if (!P4ExportDriverTest::Request(*this, TEXT("native.geyser.test"), TEXT("Native Geyser Test"), Request, Names))
        return false;
    FP4KadanImportSettings Settings;
    Settings.GameFolder = Root / TEXT("host/Saved/P4MapKit/FullNativeCave000/game");
    Settings.GamePaks = Request.GamePaksDirectory;
    Settings.Retoc = Request.Tools.Retoc;
    Settings.Repak = Request.Tools.Repak;
    Settings.AllowGameBackedLevels = true;
    TUniquePtr<FImported> Imported;
    if (!FPackageName::DoesPackageExist(Cave))
    {
        Imported = MakeUnique<FImported>(TEXT("GeyserLinkPreviewCave011"));
        if (!TestTrue(TEXT("the test can keep its import cleanup list"), Imported->Ready))
            return false;
        const FP4KadanImportResult Import = P4KadanImportMap(Settings, Cave, true);
        for (const FString& Problem : Import.Problems)
            AddInfo(TEXT("Not imported. ") + Problem);
        if (!KeepImport(*this, TEXT("GeyserLinkPreviewCave011"), Import))
            return false;
    }
    if (!TestTrue(TEXT("the project has Cave011_F00"), FPackageName::DoesPackageExist(Cave)))
        return false;
    UWorld* World = UEditorLoadingAndSavingUtils::LoadMap(Cave);
    if (!TestNotNull(TEXT("the map opens in the editor"), World))
        return false;
    TArray<AActor*> Geysers;
    for (ULevel* Level : World->GetLevels())
        for (AActor* Actor : Level ? Level->Actors : TArray<AActor*>())
            if (IsGeyser(Actor) && !Actor->IsChildActor())
                Geysers.Add(Actor);
    if (!TestTrue(TEXT("the cave has geysers"), Geysers.Num() > 0))
        return false;
    TestFalse(TEXT("a geyser is not an object Pikmin build"), P4IsPreviewBuildObject(Geysers[0]));

    // What the map holds, and the preview: from the proxy to the landing.
    int32 Saved = 0;
    for (AActor* Geyser : Geysers)
    {
        const UNavLinkComponent* NavLink = Geyser->FindComponentByClass<UNavLinkComponent>();
        AActor* Proxy = nullptr;
        if (!TestTrue(Geyser->GetName() + TEXT(" has a NavLink and one link proxy"),
                NavLink && NavLink->Links.Num() && ProxyLink(Geyser, Proxy)))
            continue;
        AddInfo(FString::Printf(TEXT("%s: NavLink %s, at %s of the geyser, affects navigation %d; proxy at %s of it"),
            *Geyser->GetName(), *Describe(NavLink->Links[0]),
            *NavLink->GetComponentTransform().GetRelativeTransform(Geyser->GetActorTransform()).ToString(),
            int32(NavLink->CanEverAffectNavigation()),
            *Proxy->GetActorTransform().GetRelativeTransform(Geyser->GetActorTransform()).ToString()));
        AddInfo(TEXT("  previewed: ") + Describe(*ProxyLink(Geyser, Proxy)));
        TestTrue(Geyser->GetName() + TEXT("'s proxy link runs from the proxy to the landing"), Placed(Geyser));
        {
            FP4SuspendNativePreviews Out;
            const FNavigationLink* Own = ProxyLink(Geyser, Proxy);
            AddInfo(TEXT("  the map's own: ") + (Own ? Describe(*Own) : FString(TEXT("none"))));
            Saved += Own && Placed(Geyser);
        }
    }
    AddInfo(FString::Printf(TEXT("%d of %d geysers have the link there in the map itself"), Saved, Geysers.Num()));
    {
        AActor* First = nullptr;
        const UClass* ProxyClass = ProxyLink(Geysers[0], First) ? First->GetClass() : nullptr;
        FArrayProperty* Field = ProxyClass ? FindFProperty<FArrayProperty>(ProxyClass, TEXT("PointLinks")) : nullptr;
        if (Field)
        {
            FScriptArrayHelper Held(Field, Field->ContainerPtrToValuePtr<void>(ProxyClass->GetDefaultObject()));
            if (Held.Num())
                AddInfo(TEXT("the proxy class's link: ") +
                    Describe(*reinterpret_cast<const FNavigationLink*>(Held.GetRawPtr(0))));
        }
    }

    // A new landing, set in the Details panel on the geyser's NavLink. The change runs the geyser's construction again;
    // the preview draws it on the next frame.
    AActor* Geyser = Geysers[0];
    const auto SetLanding = [&](const FVector& Right)
    {
        UNavLinkComponent* NavLink = Geyser->FindComponentByClass<UNavLinkComponent>();
        FArrayProperty* Links = FindFProperty<FArrayProperty>(UNavLinkComponent::StaticClass(), TEXT("Links"));
        if (!NavLink || !Links || !NavLink->Links.Num())
            return false;
        FEditPropertyChain Chain;
        Chain.AddHead(Links);
        static_cast<UObject*>(NavLink)->PreEditChange(Chain);
        NavLink->Links[0].Right = Right;
        FPropertyChangedEvent Event(Links, EPropertyChangeType::ValueSet);
        FPropertyChangedChainEvent ChainEvent(Chain, Event);
        NavLink->PostEditChangeChainProperty(ChainEvent);
        FTicker::GetCoreTicker().Tick(0.f);
        return true;
    };
    const FVector SavedLanding = Geyser->FindComponentByClass<UNavLinkComponent>()->Links[0].Right;
    AActor* Proxy = nullptr;
    FNavigationLink OwnLink;
    {
        FP4SuspendNativePreviews Out;
        const FNavigationLink* Own = ProxyLink(Geyser, Proxy);
        if (!TestNotNull(TEXT("the first geyser has its link"), Own))
            return false;
        OwnLink = *Own;
    }
    const FVector Farther = SavedLanding + FVector(120.f, -80.f, 60.f);
    if (TestTrue(TEXT("the landing is changed"), SetLanding(Farther)))
    {
        FVector Where;
        TestTrue(TEXT("the NavLink keeps the new landing"), Landing(Geyser, Where) &&
            Geyser->FindComponentByClass<UNavLinkComponent>()->Links[0].Right.Equals(Farther, 0.01f));
        TestTrue(TEXT("the proxy link follows the new landing"), Placed(Geyser));
        {
            FP4SuspendNativePreviews Out;
            const FNavigationLink* Own = ProxyLink(Geyser, Proxy);
            TestTrue(TEXT("a save sees the map's own proxy link"),
                Own && Own->Left.Equals(OwnLink.Left, 0.01f) && Own->Right.Equals(OwnLink.Right, 0.01f));
        }
        TestTrue(TEXT("the preview comes back after the save"), Placed(Geyser));
        SetLanding(SavedLanding);
        TestTrue(TEXT("the saved landing puts the link back"), Placed(Geyser));
    }

    // A geyser added to the map, with a landing of its own.
    FActorSpawnParameters Spawn;
    Spawn.Template = Geyser;
    Spawn.OverrideLevel = Geyser->GetLevel();
    const FTransform At(Geyser->GetActorRotation(), Geyser->GetActorLocation() + FVector(150.f, 0.f, 0.f));
    AActor* Added = World->SpawnActor(Geyser->GetClass(), &At, Spawn);
    UPackage* AddedPackage = Added ? Added->GetOutermost() : nullptr;
    const bool AddedDirty = AddedPackage && AddedPackage->IsDirty();
    ON_SCOPE_EXIT
    {
        if (IsValid(Added))
            Added->GetWorld()->EditorDestroyActor(Added, false);
        if (AddedPackage)
            AddedPackage->SetDirtyFlag(AddedDirty);
    };
    UNavLinkComponent* AddedLink = Added ? Added->FindComponentByClass<UNavLinkComponent>() : nullptr;
    if (!TestTrue(TEXT("a geyser is added with a NavLink"), AddedLink && AddedLink->Links.Num()))
        return false;
    AddedLink->Links[0].Right = FVector(0.f, 700.f, 250.f);
    TestTrue(TEXT("the added geyser is drawn"), P4ApplyBuildObjectPreview(Added));
    TestTrue(TEXT("the added geyser's proxy link runs to its landing"), Placed(Added));

    // A copy of the map, as export builds it, while the previews are out (as they are while an export runs).
    {
        FP4SuspendNativePreviews Out;
        FP4ExportNavigationWorld Snapshot;
        FString Error;
        UWorld* Copy = Snapshot.Load(Cave, Error);
        if (!TestNotNull(TEXT("the map is copied: ") + Error, Copy))
            return false;
        TArray<AActor*> Copied;
        for (ULevel* Level : Copy->GetLevels())
            for (AActor* Actor : Level ? Level->Actors : TArray<AActor*>())
                if (IsGeyser(Actor) && !Actor->IsChildActor())
                    Copied.Add(Actor);
        TestEqual(TEXT("the copy has the geysers"), Copied.Num(), Geysers.Num() + 1);
        int32 Before = 0;
        for (AActor* Each : Copied)
        {
            const FNavigationLink* Link = ProxyLink(Each, Proxy);
            AddInfo(Each->GetName() + TEXT(" in the copy: ") + (Link ? Describe(*Link) : FString(TEXT("no link"))));
            Before += Placed(Each);
        }
        AddInfo(FString::Printf(TEXT("%d of %d geysers of the copy have the link at the landing before the previews"),
            Before, Copied.Num()));
        {
            FP4ResumeNativePreviews In;
            TestTrue(TEXT("the previews draw the copy's objects"), P4ApplyNavigationPreviews(Copy) >= Copied.Num());
            for (AActor* Each : Copied)
                TestTrue(Each->GetName() + TEXT("'s link runs to its landing in the copy"), Placed(Each));
            // As the export does before it throws the copy away.
            P4ForgetNativePreviews(Copy);
        }
        TestTrue(TEXT("the copy keeps the previews' links once they are forgotten"), Copied.Num() && Placed(Copied[0]));
    }

    // Export's navigation file for the map has the added geyser's link, from its proxy to its landing.
    // A test host without the game's agents gets them here; a project Kadan set up has them.
    P4GameNavigationTest::FAgents GameAgents;
    FP4MapNavigation Made;
    FString Error;
    if (!TestTrue(TEXT("the map's navigation is built for the game"),
            P4BuildMapNavigation(Cave, Settings.GameFolder / TEXT("Carrot4/Content"), Made, Error, &Settings)))
    {
        AddError(Error);
        return false;
    }
    for (const FString& Line : Made.Told)
        AddInfo(TEXT("told: ") + Line);
    FString Package;
    TMap<FString, P4MapKit::NavigationExport::BuiltMesh> Meshes;
    if (!TestTrue(TEXT("the .nav file reads back"), P4ExportNavigationTest::Meshes(Made.Bytes, Package, Meshes)))
        return false;
    FVector AddedLanding;
    if (!TestTrue(TEXT("the added geyser keeps its landing and proxy"),
            Landing(Added, AddedLanding) && ProxyLink(Added, Proxy)))
        return false;
    TArray<FString> Notes;
    const int32 AddedLinks = LinksBetween(Meshes, Proxy->GetActorLocation(), AddedLanding, Notes);
    AddInfo(FString::Printf(TEXT("the added geyser's links in the file: %d"), AddedLinks));
    for (const FString& Note : Notes)
        AddInfo(TEXT("  ") + Note);
    TestTrue(TEXT("the file has the added geyser's link"), AddedLinks > 0);
    // A geyser of the game's: its links are carried over from the game's navigation, and built again here. The file
    // has each of them once, as the game's navigation has them.
    FVector StockLanding;
    if (!TestTrue(TEXT("the game's geyser keeps its landing and proxy"),
            Landing(Geyser, StockLanding) && ProxyLink(Geyser, Proxy)))
        return false;
    Notes.Reset();
    const int32 StockLinks = LinksBetween(Meshes, Proxy->GetActorLocation(), StockLanding, Notes);
    AddInfo(FString::Printf(TEXT("%s's links in the file: %d"), *Geyser->GetName(), StockLinks));
    for (const FString& Note : Notes)
        AddInfo(TEXT("  ") + Note);
    // Where the export reads it: the game folder, or the game's containers converted.
    FString Base = Settings.GameFolder / TEXT("Carrot4/Content") / FString(Cave).Mid(6) + TEXT(".umap"), Why;
    if (!FPaths::FileExists(Base) && !P4AcquireGamePreviewSource(Settings, Cave, Base, Why))
        AddError(TEXT("The game's map is not found: ") + Why);
    TArray<uint8> Header, Body;
    std::vector<P4MapKit::NavigationExport::StockActor> Stock;
    P4MapKit::NavigationExport::Problem Problem;
    if (!TestTrue(TEXT("the game's navigation of the map is read"),
            FFileHelper::LoadFileToArray(Header, *Base) &&
                FFileHelper::LoadFileToArray(Body, *FPaths::ChangeExtension(Base, TEXT("uexp"))) &&
                P4MapKit::NavigationExport::ReadStockMap(
                    std::vector<uint8>(Header.GetData(), Header.GetData() + Header.Num()),
                    std::vector<uint8>(Body.GetData(), Body.GetData() + Body.Num()), Stock, Problem)))
        return false;
    TMap<FString, P4MapKit::NavigationExport::BuiltMesh> Game;
    for (const auto& Actor : Stock)
        Game.Add(UTF8_TO_TCHAR(Actor.Name.c_str()), Actor.Mesh);
    Notes.Reset();
    const int32 GameLinks = LinksBetween(Game, Proxy->GetActorLocation(), StockLanding, Notes);
    for (const FString& Note : Notes)
        AddInfo(TEXT("  the game's: ") + Note);
    TestTrue(TEXT("the game's navigation has the geyser's links"), GameLinks > 0);
    TestEqual(TEXT("the file has the game's geyser's links once each"), StockLinks, GameLinks);
    return !HasAnyErrors();
}
#endif
