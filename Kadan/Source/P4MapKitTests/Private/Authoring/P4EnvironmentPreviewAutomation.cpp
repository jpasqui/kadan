#if P4_MAPKIT_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "Components/DirectionalLightComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"
#include "P4GameNames.h"
#include "P4NativeConstructionPreview.h"

// A controller shows the environment it has now. A changed Env Param Scene Day used to show only once the map was
// opened again.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4EnvironmentPreviewTest, "P4MapKit.Editor.EnvironmentPreview",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4EnvironmentPreviewTest::RunTest(const FString&)
{
    UClass* Controller = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".EnvController"));
    UClass* Scene = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".EnvParamScene"));
    UClass* Shadow = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".EnvParamProjectionShadow"));
    UClass* Lighting = FindObject<UClass>(nullptr, TEXT(P4_GAME_SCRIPT_PACKAGE ".EnvParamLighting"));
    if (!Controller || Controller->HasAnyClassFlags(CLASS_Abstract) || !Scene || !Shadow || !Lighting)
    {
        AddWarning(TEXT("P4MapKit test not run. The project has no game types (P4Stubs)."));
        return true;
    }
    UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, false,
        FName(*(TEXT("EnvironmentPreview_") + FGuid::NewGuid().ToString(EGuidFormats::Digits))), GetTransientPackage());
    if (!TestNotNull(TEXT("The owned preview world exists"), World))
        return false;
    ON_SCOPE_EXIT
    {
        P4ForgetNativePreviews(World);
        World->DestroyWorld(false);
    };

    const auto Point = [this](UObject* On, const TCHAR* Name, UObject* To)
    {
        if (const FSoftObjectProperty* Soft = FindFProperty<FSoftObjectProperty>(On->GetClass(), Name))
            Soft->SetPropertyValue_InContainer(On, FSoftObjectPtr(To));
        else if (const FObjectPropertyBase* Hard = FindFProperty<FObjectPropertyBase>(On->GetClass(), Name))
            Hard->SetObjectPropertyValue_InContainer(On, To);
        else
        {
            AddError(FString::Printf(TEXT("%s holds no object in %s"), *On->GetClass()->GetName(), Name));
            return false;
        }
        return true;
    };
    // A plain number, or the Value of the game's FEnvParamFloat.
    const auto Number = [this](UObject* On, const TCHAR* Name, float Value)
    {
        FProperty* Field = FindFProperty<FProperty>(On->GetClass(), Name);
        void* At = Field ? Field->ContainerPtrToValuePtr<void>(On) : nullptr;
        if (const FStructProperty* Struct = CastField<FStructProperty>(Field))
        {
            Field = FindFProperty<FProperty>(Struct->Struct, TEXT("Value"));
            At = Field ? Field->ContainerPtrToValuePtr<void>(At) : nullptr;
        }
        const FNumericProperty* Numeric = CastField<FNumericProperty>(Field);
        if (!Numeric || !Numeric->IsFloatingPoint())
        {
            AddError(FString::Printf(TEXT("%s holds no number in %s"), *On->GetClass()->GetName(), Name));
            return false;
        }
        Numeric->SetFloatingPointPropertyValue(At, Value);
        return true;
    };
    // An environment with a sun this bright and a light function fading out this far, and a second sun as bright as
    // an area's.
    bool Made = true;
    const auto Environment = [&](float Sun, float Fade, UObject*& Section)
    {
        UObject* Day = NewObject<UObject>(GetTransientPackage(), Scene);
        UObject* Lights = NewObject<UObject>(GetTransientPackage(), Lighting);
        Section = NewObject<UObject>(GetTransientPackage(), Shadow);
        Made &= Number(Lights, TEXT("DirectionalLightIntensity"), Sun) &&
            Number(Lights, TEXT("StaticDirectionalLightIntensity"), 1.f) &&
            Number(Section, TEXT("LightFunctionFadeDistance"), Fade) && Point(Day, TEXT("EnvParamLighting"), Lights) &&
            Point(Day, TEXT("EnvParamProjectionShadow"), Section);
        return Day;
    };
    UObject *FirstSection = nullptr, *SecondSection = nullptr;
    UObject* First = Environment(7.f, 4000.f, FirstSection);
    UObject* Second = Environment(11.f, 9000.f, SecondSection);
    FActorSpawnParameters Spawn;
    Spawn.ObjectFlags = RF_Transient;
    AActor* Placed = World->SpawnActor<AActor>(Controller, FTransform::Identity, Spawn);
    const auto Light = [&](const TCHAR* Name)
    {
        const FObjectPropertyBase* Held = Placed ? FindFProperty<FObjectPropertyBase>(Controller, Name) : nullptr;
        return Held ? Cast<UDirectionalLightComponent>(Held->GetObjectPropertyValue_InContainer(Placed)) : nullptr;
    };
    UDirectionalLightComponent* Sun = Light(TEXT("SunLight"));
    UDirectionalLightComponent* Other = Light(TEXT("StaticSunLight"));
    FProperty* Day = Placed ? FindFProperty<FProperty>(Controller, TEXT("EnvParamSceneDay")) : nullptr;
    if (!TestTrue(TEXT("The game's environments are made"), Made) ||
        !TestNotNull(TEXT("The game's environment controller is placed"), Placed) ||
        !TestTrue(TEXT("It has its two suns and its day environment"), Sun && Other && Day))
        return false;
    const float OwnIntensity = Sun->Intensity, OwnFade = Sun->LightFunctionFadeDistance;
    // As the Details panel gives a value.
    const auto Give = [&](UObject* On, FProperty* Field, TFunctionRef<void()> Change)
    {
        On->PreEditChange(Field);
        Change();
        FPropertyChangedEvent Event(Field, EPropertyChangeType::ValueSet);
        On->PostEditChangeProperty(Event);
    };

    Point(Placed, TEXT("EnvParamSceneDay"), First);
    TestTrue(TEXT("A map that is opened shows its environment"), P4ApplyNativeEnvironmentPreviews(World) > 0);
    TestEqual(TEXT("The sun is as bright as its environment says"), Sun->Intensity, 7.f);
    TestEqual(TEXT("Its light function fades where its environment says"), Sun->LightFunctionFadeDistance, 4000.f);
    TestEqual(TEXT("The second sun is as bright as its environment says"), Other->Intensity, 1.f);
    TestTrue(TEXT("The second sun is a static light, as the game has it"), Other->Mobility == EComponentMobility::Static);

    Give(Placed, Day, [&] { Point(Placed, TEXT("EnvParamSceneDay"), Second); });
    TestEqual(TEXT("Another environment shows at once: the sun"), Sun->Intensity, 11.f);
    TestEqual(TEXT("Another environment shows at once: the light function"), Sun->LightFunctionFadeDistance, 9000.f);

    Give(SecondSection, FindFProperty<FProperty>(Shadow, TEXT("LightFunctionFadeDistance")),
        [&] { Number(SecondSection, TEXT("LightFunctionFadeDistance"), 9500.f); });
    TestEqual(TEXT("A changed value of the environment shows at once"), Sun->LightFunctionFadeDistance, 9500.f);

    {
        FP4SuspendNativePreviews Save;
        TestEqual(TEXT("A save has the map's own sun"), Sun->Intensity, OwnIntensity);
        TestEqual(TEXT("A save has the map's own light function"), Sun->LightFunctionFadeDistance, OwnFade);
    }
    TestEqual(TEXT("The environment is shown again after the save"), Sun->LightFunctionFadeDistance, 9500.f);

    Give(Placed, Day, [&] { Point(Placed, TEXT("EnvParamSceneDay"), nullptr); });
    TestEqual(TEXT("A controller without an environment has the map's own sun"), Sun->Intensity, OwnIntensity);
    TestEqual(TEXT("And the map's own light function"), Sun->LightFunctionFadeDistance, OwnFade);
    return !HasAnyErrors();
}
#endif
