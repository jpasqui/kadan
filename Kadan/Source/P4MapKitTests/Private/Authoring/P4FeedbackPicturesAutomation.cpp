#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/OutputDevice.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Level.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "GameFramework/WorldSettings.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "ImageUtils.h"
#include "Materials/MaterialInterface.h"
#include "Input/Events.h"
#include "P4ModDescriptor.h"
#include "P4NewLevel.h"
#include "Serialization/JsonSerializer.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

// Pictures and measurements of what a creator sees, for people to look at: the New level dialog when its ID cannot be
// used, and levels made by New level and by Set up level. Diagnostics, not checks: each runs by name and says that it
// did not run without P4_NATIVE_FEEDBACK_OUT, the folder its files go to.
namespace P4FeedbackPictures
{
FString OutFolder()
{
    return FPlatformMisc::GetEnvironmentVariable(TEXT("P4_NATIVE_FEEDBACK_OUT")).TrimStartAndEnd();
}

// The mod the pictures' levels are made in: the project's first, or one made here.
bool PicturesMod(FP4ModDescriptor& Mod, FString& Error)
{
    if (P4ReadModDescriptor(FPaths::ProjectDir(), TEXT("feedback.pictures"), Mod, Error))
        return true;
    Mod = FP4ModDescriptor();
    Mod.Id = TEXT("feedback.pictures");
    Mod.Name = TEXT("Feedback pictures");
    Mod.Version = TEXT("1.0.0");
    return P4WriteModDescriptor(FPaths::ProjectDir(), Mod, nullptr, Error);
}

void Walk(const TSharedRef<SWidget>& Root, TFunctionRef<void(const TSharedRef<SWidget>&)> Each)
{
    Each(Root);
    FChildren* Children = Root->GetChildren();
    for (int32 Index = 0; Children && Index < Children->Num(); ++Index)
        Walk(Children->GetChildAt(Index), Each);
}

// Every text a widget shows, in order.
TArray<FString> Texts(const TSharedRef<SWidget>& Root)
{
    TArray<FString> Out;
    Walk(Root, [&](const TSharedRef<SWidget>& Widget) {
        if (Widget->GetType() == FName(TEXT("STextBlock")) && Widget->GetVisibility().IsVisible())
            Out.Add(StaticCastSharedRef<STextBlock>(Widget)->GetText().ToString());
    });
    return Out;
}

bool SavePicture(const TSharedRef<SWidget>& Widget, const FString& File, FString& Error)
{
    TArray<FColor> Pixels;
    FIntVector Size;
    if (!FSlateApplication::Get().TakeScreenshot(Widget, Pixels, Size) || Size.X < 16 || Size.Y < 16)
    {
        Error = TEXT("the editor drew no picture of the window");
        return false;
    }
    for (FColor& Pixel : Pixels)
        Pixel.A = 255;
    TArray<uint8> Png;
    FImageUtils::CompressImageArray(Size.X, Size.Y, Pixels, Png);
    if (!FFileHelper::SaveArrayToFile(Png, *File))
    {
        Error = TEXT("cannot write ") + File;
        return false;
    }
    return true;
}

// What a message window would have said: an editor nobody is at writes it to the log instead of showing it.
class FMessages final : public FOutputDevice
{
public:
    TArray<FString> Lines;
    void Serialize(const TCHAR* Text, ELogVerbosity::Type, const FName&) override
    {
        const FString Line(Text);
        if (Line.Contains(TEXT("Message dialog closed")))
            Lines.Add(Line);
    }
};

// The New level dialog for a Dandori Challenge, shown as a window of its own (the menu shows it modal): a picture as
// it opens, one with an ID that cannot be used typed in, and one after Make level.
class FDialogPictures final : public IAutomationLatentCommand
{
    FAutomationTestBase& Test;
    FString Out;
    TSharedPtr<SWindow> Window;
    TSharedPtr<FJsonObject> Report = MakeShared<FJsonObject>();
    FMessages Messages;
    int32 Phase = 0;
    double Ready = 0;

    void Save()
    {
        FString Json;
        FJsonSerializer::Serialize(Report.ToSharedRef(), TJsonWriterFactory<>::Create(&Json));
        FFileHelper::SaveStringToFile(Json, *(Out / TEXT("dialog.json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    }
    bool Stop(const FString& Error)
    {
        if (!Error.IsEmpty())
        {
            Report->SetStringField(TEXT("error"), Error);
            Test.AddError(Error);
        }
        Save();
        if (Window.IsValid())
            Window->RequestDestroyWindow();
        Window.Reset();
        return true;
    }
    bool Shown() const
    {
        return Window.IsValid() && Window->IsVisible() &&
            FSlateApplication::Get().GetInteractiveTopLevelWindows().Contains(Window.ToSharedRef());
    }
    void Picture(const TCHAR* Name)
    {
        FString Error;
        auto Row = MakeShared<FJsonObject>();
        Row->SetBoolField(TEXT("dialog_open"), Shown());
        TSharedPtr<SWidget> Drawn = Window;
        if (!Shown())
            Drawn = FGlobalTabmanager::Get()->GetRootWindow();
        else
        {
            TArray<TSharedPtr<FJsonValue>> Shows;
            for (const FString& Text : Texts(Window.ToSharedRef()))
                Shows.Add(MakeShared<FJsonValueString>(Text));
            Row->SetArrayField(TEXT("texts"), Shows);
            Row->SetStringField(TEXT("title"), Window->GetTitle().ToString());
        }
        const FString File = Out / (FString(Name) + TEXT(".png"));
        if (Drawn.IsValid() && SavePicture(Drawn.ToSharedRef(), File, Error))
            Row->SetStringField(TEXT("picture"), File);
        else
            Row->SetStringField(TEXT("picture_error"), Error);
        Report->SetObjectField(Name, Row);
        Test.AddInfo(FString(TEXT("Dialog picture: ")) + File);
    }

public:
    FDialogPictures(FAutomationTestBase& InTest, const FString& InOut) : Test(InTest), Out(InOut) {}
    bool Update() override
    {
        const double Now = FPlatformTime::Seconds();
        if (Now < Ready)
            return false;
        Ready = Now + 1.0;
        switch (Phase++)
        {
        case 0:
        {
            Window = P4NewLevelWindow(EP4LevelKind::Challenge);
            FSlateApplication::Get().AddWindow(Window.ToSharedRef());
            return false;
        }
        case 1:
            Picture(TEXT("1-opened"));
            return false;
        case 2:
        {
            TSharedPtr<SEditableTextBox> Id;
            Walk(Window.ToSharedRef(), [&](const TSharedRef<SWidget>& Widget) {
                if (Widget->GetType() == FName(TEXT("SEditableTextBox")))
                    Id = StaticCastSharedRef<SEditableTextBox>(Widget);
            });
            if (!Id.IsValid())
                return Stop(TEXT("The dialog has no ID field"));
            Id->SetText(FText::FromString(TEXT("Beach 002!")));
            return false;
        }
        case 3:
            Picture(TEXT("2-typed-a-bad-id"));
            return false;
        case 4:
        {
            TSharedPtr<SButton> Make;
            Walk(Window.ToSharedRef(), [&](const TSharedRef<SWidget>& Widget) {
                if (Widget->GetType() == FName(TEXT("SButton")) && Texts(Widget).Contains(TEXT("Make level")))
                    Make = StaticCastSharedRef<SButton>(Widget);
            });
            if (!Make.IsValid() || !Make->IsEnabled())
                return Stop(TEXT("The dialog has no Make level button to press"));
            GLog->AddOutputDevice(&Messages);
            const FKeyEvent Enter(EKeys::Enter, FModifierKeysState(), 0, false, 0, 0);
            Make->OnKeyDown(Make->GetCachedGeometry(), Enter);
            Make->OnKeyUp(Make->GetCachedGeometry(), Enter);
            GLog->RemoveOutputDevice(&Messages);
            TArray<TSharedPtr<FJsonValue>> Said;
            for (const FString& Line : Messages.Lines)
                Said.Add(MakeShared<FJsonValueString>(Line));
            Report->SetArrayField(TEXT("message_windows"), Said);
            return false;
        }
        case 5:
            Picture(TEXT("3-after-make-level"));
            return Stop(FString());
        default:
            return Stop(FString());
        }
    }
};

// An actor's place and the box around what it draws and what it collides with.
TSharedRef<FJsonObject> Measured(const AActor* Actor)
{
    auto Row = MakeShared<FJsonObject>();
    FVector Origin, Extent;
    Actor->GetActorBounds(false, Origin, Extent, true);
    Row->SetStringField(TEXT("name"), Actor->GetName());
    Row->SetStringField(TEXT("class"), Actor->GetClass()->GetName());
    Row->SetStringField(TEXT("level"), FPackageName::GetShortName(Actor->GetLevel()->GetOutermost()->GetName()));
    Row->SetNumberField(TEXT("z"), Actor->GetActorLocation().Z);
    Row->SetNumberField(TEXT("bottom"), Origin.Z - Extent.Z);
    Row->SetNumberField(TEXT("top"), Origin.Z + Extent.Z);
    Row->SetStringField(TEXT("location"), Actor->GetActorLocation().ToString());
    Row->SetStringField(TEXT("extent"), Extent.ToString());
    TArray<TSharedPtr<FJsonValue>> Parts;
    for (const UActorComponent* Component : Actor->GetComponents())
        if (const UPrimitiveComponent* Part = Cast<UPrimitiveComponent>(Component))
        {
            auto One = MakeShared<FJsonObject>();
            One->SetStringField(TEXT("name"), Part->GetName());
            One->SetStringField(TEXT("class"), Part->GetClass()->GetName());
            One->SetNumberField(TEXT("bottom"), Part->Bounds.Origin.Z - Part->Bounds.BoxExtent.Z);
            One->SetNumberField(TEXT("top"), Part->Bounds.Origin.Z + Part->Bounds.BoxExtent.Z);
            One->SetBoolField(TEXT("visible"), Part->IsVisible());
            if (const UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Part))
                One->SetStringField(TEXT("mesh"), GetPathNameSafe(Mesh->GetStaticMesh()));
            Parts.Add(MakeShared<FJsonValueObject>(One));
        }
    Row->SetArrayField(TEXT("parts"), Parts);
    // What an environment controller's lights, fog and post process hold: what the editor draws the level with.
    if (Actor->GetClass()->GetName().Contains(TEXT("EnvController")))
    {
        auto Env = MakeShared<FJsonObject>();
        for (const UActorComponent* Component : Actor->GetComponents())
        {
            if (!Component)
                continue;
            auto One = MakeShared<FJsonObject>();
            One->SetStringField(TEXT("class"), Component->GetClass()->GetName());
            const auto Text = [&](const TCHAR* Name)
            {
                if (const FProperty* Property = FindFProperty<FProperty>(Component->GetClass(), Name))
                {
                    FString Value;
                    Property->ExportTextItem(Value, Property->ContainerPtrToValuePtr<void>(Component), nullptr, nullptr, PPF_None);
                    One->SetStringField(Name, Value);
                }
            };
            for (const TCHAR* Name : {TEXT("Intensity"), TEXT("LightColor"), TEXT("Mobility"), TEXT("bVisible"), TEXT("FogDensity"),
                     TEXT("FogInscatteringColor"), TEXT("FogMaxOpacity"), TEXT("FogCutoffDistance"), TEXT("StartDistance"),
                     TEXT("bEnabled"), TEXT("bUnbound"), TEXT("BlendWeight"), TEXT("Priority"), TEXT("SourceType")})
                Text(Name);
            if (const FStructProperty* Settings = FindFProperty<FStructProperty>(Component->GetClass(), TEXT("Settings")))
            {
                const void* At = Settings->ContainerPtrToValuePtr<void>(Component);
                auto Overridden = MakeShared<FJsonObject>();
                for (TFieldIterator<FBoolProperty> It(Settings->Struct); It; ++It)
                {
                    const FString Flag = It->GetName();
                    if (!Flag.StartsWith(TEXT("bOverride_")) || !It->GetPropertyValue_InContainer(At))
                        continue;
                    const FString Name = Flag.RightChop(10);
                    FString Value;
                    if (const FProperty* Held = FindFProperty<FProperty>(Settings->Struct, *Name))
                        Held->ExportTextItem(Value, Held->ContainerPtrToValuePtr<void>(At), nullptr, nullptr, PPF_None);
                    Overridden->SetStringField(Name, Value.Left(120));
                }
                One->SetObjectField(TEXT("overridden_settings"), Overridden);
            }
            Env->SetObjectField(Component->GetName(), One);
        }
        Row->SetObjectField(TEXT("environment"), Env);
    }
    return Row;
}

TArray<TSharedPtr<FJsonValue>> MeasuredActors(UWorld* World)
{
    TArray<TSharedPtr<FJsonValue>> Out;
    for (ULevel* Level : World->GetLevels())
        if (Level)
            for (AActor* Actor : Level->Actors)
                if (IsValid(Actor) && !Actor->IsA(AWorldSettings::StaticClass()) && Actor->GetRootComponent())
                    Out.Add(MakeShared<FJsonValueObject>(Measured(Actor)));
    return Out;
}

TArray<TSharedPtr<FJsonValue>> List(const TArray<FString>& Texts)
{
    TArray<TSharedPtr<FJsonValue>> Out;
    for (const FString& Text : Texts)
        Out.Add(MakeShared<FJsonValueString>(Text));
    return Out;
}
} // namespace P4FeedbackPictures

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4FeedbackDialogPictures, "P4MapKit.Editor.FeedbackDialogPictures",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4FeedbackDialogPictures::RunTest(const FString&)
{
    const FString Out = P4FeedbackPictures::OutFolder();
    if (Out.IsEmpty())
    {
        AddWarning(TEXT("P4MapKit test not run. Set P4_NATIVE_FEEDBACK_OUT to a folder for the pictures"));
        return true;
    }
    IFileManager::Get().MakeDirectory(*Out, true);
    FP4ModDescriptor Mod;
    FString Error;
    if (!TestTrue(TEXT("The pictures' mod is there: ") + Error, P4FeedbackPictures::PicturesMod(Mod, Error)))
        return false;
    FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<P4FeedbackPictures::FDialogPictures>(*this, Out));
    return true;
}

// Makes the levels the pictures are of, in the pictures' mod, and writes levels.json with what each one holds and
// where: a Dandori Challenge made by New level (Beachtest_P), a level made by hand with its own sun and sky light
// (Handmade_P), and that level after Set up level (Handmadeset_P). P4MapKit.Editor.MapScreenshots draws them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4FeedbackLevels, "P4MapKit.Editor.FeedbackLevels",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4FeedbackLevels::RunTest(const FString&)
{
    using namespace P4FeedbackPictures;
    const FString Out = OutFolder();
    if (Out.IsEmpty())
    {
        AddWarning(TEXT("P4MapKit test not run. Set P4_NATIVE_FEEDBACK_OUT to a folder for the levels' report"));
        return true;
    }
    IFileManager::Get().MakeDirectory(*Out, true);
    FP4ModDescriptor Mod;
    FP4ModNames Names;
    FString Error;
    if (!TestTrue(TEXT("The pictures' mod is there: ") + Error, PicturesMod(Mod, Error) && P4ModDerivedNames(Mod, Names, Error)))
        return false;
    auto Report = MakeShared<FJsonObject>();
    const auto Save = [&]
    {
        FString Json;
        FJsonSerializer::Serialize(Report, TJsonWriterFactory<>::Create(&Json));
        FFileHelper::SaveStringToFile(Json, *(Out / TEXT("levels.json")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    };
    const FString Stages = Names.PackageRoot / TEXT("Stages");

    // P4_NATIVE_FEEDBACK_MATERIAL: one of the game's materials, imported. Only a level of the creator's own meshes
    // drawn with it is made (Ownmesh_P): a ground and three blocks of the engine's cube, a sun and a sky light.
    const FString MaterialPath = FPlatformMisc::GetEnvironmentVariable(TEXT("P4_NATIVE_FEEDBACK_MATERIAL")).TrimStartAndEnd();
    if (!MaterialPath.IsEmpty())
    {
        auto Row = MakeShared<FJsonObject>();
        UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr, *MaterialPath);
        UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
        UWorld* World = Material && Cube ? GEditor->NewMap() : nullptr;
        if (World)
        {
            const auto Block = [&](const FVector& At, const FVector& Scale)
            {
                AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(At, FRotator::ZeroRotator);
                Actor->GetStaticMeshComponent()->SetStaticMesh(Cube);
                Actor->GetStaticMeshComponent()->SetMaterial(0, Material);
                Actor->SetActorScale3D(Scale);
            };
            Block(FVector(0, 0, -50), FVector(60, 60, 1));
            Block(FVector(600, 300, 100), FVector(2, 2, 2));
            Block(FVector(-500, -700, 150), FVector(3, 3, 3));
            Block(FVector(900, -900, 50), FVector(4, 1, 1));
            ADirectionalLight* Sun = World->SpawnActor<ADirectionalLight>(FVector(0, 0, 800), FRotator(-50, 30, 0));
            Sun->SetMobility(EComponentMobility::Movable);
            ASkyLight* Sky = World->SpawnActor<ASkyLight>(FVector(0, 0, 900), FRotator::ZeroRotator);
            Sky->GetLightComponent()->SetMobility(EComponentMobility::Movable);
        }
        const FString Own = Stages / TEXT("Ownmesh_P");
        const bool Saved = World &&
            FEditorFileUtils::SaveMap(World, FPackageName::LongPackageNameToFilename(Own, FPackageName::GetMapPackageExtension()));
        Row->SetStringField(TEXT("material"), MaterialPath);
        Row->SetBoolField(TEXT("material_found"), Material != nullptr);
        Row->SetBoolField(TEXT("saved"), Saved);
        Row->SetStringField(TEXT("world"), Own);
        Report->SetObjectField(TEXT("own_mesh"), Row);
        Save();
        return TestTrue(TEXT("The level of the creator's own meshes with the game's material is saved"), Saved);
    }

    // 1. A Dandori Challenge by New level, with the game's own classes.
    {
        auto Row = MakeShared<FJsonObject>();
        FP4NewLevelOptions Options;
        Options.AskToSave = false;
        FP4NewLevelResult Made;
        const FString ChallengeId = FPlatformMisc::GetEnvironmentVariable(TEXT("P4_NATIVE_FEEDBACK_ID")).IsEmpty()
            ? FString(TEXT("beachtest"))
            : FPlatformMisc::GetEnvironmentVariable(TEXT("P4_NATIVE_FEEDBACK_ID"));
        const bool Ok = P4MakeNewLevel(EP4LevelKind::Challenge, Mod, ChallengeId, Options, Made, Error);
        Row->SetBoolField(TEXT("made"), Ok);
        Row->SetStringField(TEXT("error"), Error);
        Row->SetStringField(TEXT("world"), Made.World);
        Row->SetStringField(TEXT("form"), Made.Form);
        Row->SetArrayField(TEXT("sublevels"), List(Made.Sublevels));
        Row->SetArrayField(TEXT("added"), List(Made.Added));
        Row->SetArrayField(TEXT("problems"), List(Made.Problems));
        if (UWorld* World = Ok && GEditor ? GEditor->GetEditorWorldContext().World() : nullptr)
            Row->SetArrayField(TEXT("actors"), MeasuredActors(World));
        Report->SetObjectField(TEXT("challenge"), Row);
        Save();
        if (!TestTrue(TEXT("New level makes the challenge: ") + Error, Ok))
            return false;
    }

    // 2. A level made by hand: ground, a few blocks, a sun and a sky light.
    const FString Handmade = Stages / TEXT("Handmade_P"), HandmadeSet = Stages / TEXT("Handmadeset_P");
    {
        auto Row = MakeShared<FJsonObject>();
        UWorld* World = GEditor->NewMap();
        UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
        const auto Block = [&](const FVector& At, const FVector& Scale)
        {
            AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(At, FRotator::ZeroRotator);
            Actor->GetStaticMeshComponent()->SetStaticMesh(Cube);
            Actor->SetActorScale3D(Scale);
            return Actor;
        };
        if (World && Cube)
        {
            Block(FVector(0, 0, -50), FVector(60, 60, 1))->SetActorLabel(TEXT("Ground"));
            Block(FVector(600, 300, 100), FVector(2, 2, 2));
            Block(FVector(-500, -700, 150), FVector(3, 3, 3));
            Block(FVector(900, -900, 50), FVector(4, 1, 1));
            ADirectionalLight* Sun = World->SpawnActor<ADirectionalLight>(FVector(0, 0, 800), FRotator(-50, 30, 0));
            Sun->SetMobility(EComponentMobility::Movable);
            ASkyLight* Sky = World->SpawnActor<ASkyLight>(FVector(0, 0, 900), FRotator::ZeroRotator);
            Sky->GetLightComponent()->SetMobility(EComponentMobility::Movable);
        }
        const bool Saved = World && Cube &&
            FEditorFileUtils::SaveMap(World, FPackageName::LongPackageNameToFilename(Handmade, FPackageName::GetMapPackageExtension()));
        Row->SetBoolField(TEXT("saved"), Saved);
        Row->SetStringField(TEXT("world"), Handmade);
        Report->SetObjectField(TEXT("handmade"), Row);
        Save();
        if (!TestTrue(TEXT("The level made by hand is saved"), Saved))
            return false;
    }

    // 3. The same level after Set up level, saved beside it.
    {
        auto Row = MakeShared<FJsonObject>();
        UWorld* World = GEditor->GetEditorWorldContext().World();
        FP4NewLevelResult Set;
        const bool Ok = P4SetUpLevel(World, EP4LevelKind::Challenge, true, Set, Error);
        Row->SetBoolField(TEXT("set_up"), Ok);
        Row->SetStringField(TEXT("error"), Error);
        Row->SetArrayField(TEXT("added"), List(Set.Added));
        Row->SetArrayField(TEXT("problems"), List(Set.Problems));
        Row->SetArrayField(TEXT("actors"), MeasuredActors(World));
        const bool Saved = Ok &&
            FEditorFileUtils::SaveMap(World, FPackageName::LongPackageNameToFilename(HandmadeSet, FPackageName::GetMapPackageExtension()));
        Row->SetBoolField(TEXT("saved"), Saved);
        Row->SetStringField(TEXT("world"), HandmadeSet);
        Report->SetObjectField(TEXT("handmade_set_up"), Row);
        Save();
        TestTrue(TEXT("Set up level runs on the level made by hand: ") + Error, Ok);
        TestTrue(TEXT("The set up level is saved"), Saved);
    }
    return !HasAnyErrors();
}
#endif
