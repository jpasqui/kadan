#if P4_MAPKIT_TESTS
// Kadan's game scene reads (Game Scene Depth, Game Scene Color) compile for the game only in Surface materials drawn
// translucent and in post process materials: the game's other passes bind no scene textures, and an opaque material
// reading the scene depth crashed the game. For a surface the rule is the blend mode the material draws with, an
// instance's override included; a UI, decal or volume material is refused whatever its blend mode. Inside a material
// function the node cannot see the material, so the game compile checks the whole graph.
#include "P4ExportDriverTestShared.h"
#include "P4CreatorMaterialFactories.h"
#include "P4KadanMaterialExpressions.h"
#include "P4MaterialInstance.h"
#include "AssetToolsModule.h"
#include "P4NativeCustomCompilerBridge.h"
#include "P4OriginalRecord.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionFunctionOutput.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialFunction.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

namespace
{
template <typename T> T* Node(UMaterial* Graph)
{
    T* Made = NewObject<T>(Graph);
    Made->Material = Graph;
    Graph->Expressions.Add(Made);
    return Made;
}

enum class ERead
{
    Depth,
    Color
};

// An unlit material (a surface unless told otherwise) whose emissive is the scene depth or colour, read directly or
// through a material function. A creator's material in the mod's folder, made as Kadan's material action makes one.
UMaterial* SceneReadMaterial(const FString& Root, const TCHAR* Leaf, EBlendMode Blend, bool bInFunction, ERead Read,
    TArray<TStrongObjectPtr<UObject>>& Keep, EMaterialDomain Domain = MD_Surface)
{
    auto& Tools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
    TStrongObjectPtr<UP4CreatorMaterialFactory> Factory(NewObject<UP4CreatorMaterialFactory>());
    UMaterial* Graph = Cast<UMaterial>(Tools.CreateAsset(Leaf, Root, UMaterial::StaticClass(), Factory.Get()));
    if (!Graph)
        return nullptr;
    Keep.Emplace(Graph);
    Graph->MaterialDomain = Domain;
    Graph->BlendMode = Blend;
    Graph->SetShadingModel(MSM_Unlit);
    auto* One = Node<UMaterialExpressionConstant>(Graph);
    One->R = 1.f;
    Graph->Opacity.Expression = One;
    if (!bInFunction)
    {
        Graph->EmissiveColor.Expression = Read == ERead::Depth
            ? static_cast<UMaterialExpression*>(Node<UMaterialExpressionKadanSceneDepth>(Graph))
            : Node<UMaterialExpressionKadanSceneColor>(Graph);
    }
    else
    {
        UMaterialFunction* Function = NewObject<UMaterialFunction>(GetTransientPackage(), MakeUniqueObjectName(
            GetTransientPackage(), UMaterialFunction::StaticClass(), TEXT("MF_KadanSceneRead")), RF_Transient);
        Keep.Emplace(Function);
        UMaterialExpression* Scene = Read == ERead::Depth
            ? static_cast<UMaterialExpression*>(NewObject<UMaterialExpressionKadanSceneDepth>(Function))
            : NewObject<UMaterialExpressionKadanSceneColor>(Function);
        auto* Output = NewObject<UMaterialExpressionFunctionOutput>(Function);
        Output->OutputName = TEXT("Scene");
        Output->A.Expression = Scene;
        Function->FunctionExpressions.Add(Scene);
        Function->FunctionExpressions.Add(Output);
        auto* Call = Node<UMaterialExpressionMaterialFunctionCall>(Graph);
        Call->SetMaterialFunction(Function);
        Graph->EmissiveColor.Expression = Call;
    }
    Graph->PostEditChange();
    return Graph;
}

FP4CreatorMaterialCompileResult Compile(UMaterial* Graph, UMaterialInstanceConstant* Instance = nullptr)
{
    if (!Graph)
    {
        FP4CreatorMaterialCompileResult None;
        None.Error = TEXT("the material was not made");
        return None;
    }
    FP4CreatorMaterialCompileRequest Request;
    Request.CreatorMaterial = Graph;
    Request.CreatorInstance = Instance;
    Request.RuntimeObjectPath = (Instance ? static_cast<UObject*>(Instance) : Graph)->GetPathName();
    return P4CompileCreatorMaterial(Request);
}

// A creator instance of the material whose blend mode overrides the material's.
UMaterialInstanceConstant* BlendInstance(UMaterial* Graph, const FString& Package, EBlendMode Blend,
    TArray<TStrongObjectPtr<UObject>>& Keep, FString& Error)
{
    if (!Graph)
        return nullptr;
    TArray<FString> Missing;
    UMaterialInstanceConstant* Instance =
        P4BuildMaterialInstance(TEXT("{\"parent\":\"") + Graph->GetPathName() + TEXT("\"}"), Package, Missing, Error);
    if (!Instance)
        return nullptr;
    Keep.Emplace(Instance);
    Instance->BasePropertyOverrides.bOverride_BlendMode = true;
    Instance->BasePropertyOverrides.BlendMode = Blend;
    Instance->UpdateOverridableBaseProperties();
    return Instance;
}
} //namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4SceneReadRefusalTest, "P4MapKit.Materials.SceneReadRefusal",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4SceneReadRefusalTest::RunTest(const FString&)
{
    if (!P4UseSwitchShaderRoute())
    {
        AddWarning(TEXT("P4MapKit test not run. Creator materials are exported through UE's shaders only."));
        return true;
    }
    using namespace P4ExportDriverTest;
    FP4ExportModRequest RequestData;
    FP4ModNames Names;
    if (!Request(*this, TEXT("kadan.scene.read"), TEXT("Scene read"), RequestData, Names))
        return false;
    TArray<TStrongObjectPtr<UObject>> Keep;
    const TCHAR* const Refusal =
        TEXT("Only Surface materials drawn translucent and post process materials can read the game's scene");
    const auto Refused = [this, Refusal](const FString& What, const FP4CreatorMaterialCompileResult& Result)
    {
        TestFalse(What + TEXT(": refused"), Result.Succeeded);
        TestTrue(What + TEXT(": the reason (") + Result.Error + TEXT(")"), Result.Error.Contains(Refusal));
    };
    const auto Compiles = [this](const FString& What, const FP4CreatorMaterialCompileResult& Result)
    {
        TestTrue(What + TEXT(": compiles (") + Result.Error + TEXT(")"), Result.Succeeded);
    };
    const FString& Root = Names.PackageRoot;
    for (const ERead Read : {ERead::Depth, ERead::Color})
    {
        const FString Kind = Read == ERead::Depth ? TEXT("depth") : TEXT("color");
        const auto Leaf = [&Kind](const TCHAR* Name) { return FString(Name) + TEXT("_") + Kind; };
        const auto Say = [&Kind](const TCHAR* What) { return Kind + TEXT(", ") + What; };
        Refused(Say(TEXT("opaque, read directly")),
            Compile(SceneReadMaterial(Root, *Leaf(TEXT("M_OpaqueDirect")), BLEND_Opaque, false, Read, Keep)));
        Refused(Say(TEXT("opaque, read in a material function")),
            Compile(SceneReadMaterial(Root, *Leaf(TEXT("M_OpaqueInFunction")), BLEND_Opaque, true, Read, Keep)));
        Compiles(Say(TEXT("translucent, read directly")),
            Compile(SceneReadMaterial(Root, *Leaf(TEXT("M_TranslucentDirect")), BLEND_Translucent, false, Read, Keep)));
        Compiles(Say(TEXT("translucent, read in a material function")),
            Compile(SceneReadMaterial(Root, *Leaf(TEXT("M_TranslucentInFunction")), BLEND_Translucent, true, Read, Keep)));
        // The blend mode an instance draws with decides, not its parent's: an opaque parent's translucent instance
        // reads the scene, a translucent parent's opaque instance does not.
        FString Error;
        UMaterial* Opaque = SceneReadMaterial(Root, *Leaf(TEXT("M_OpaqueParent")), BLEND_Opaque, false, Read, Keep);
        UMaterialInstanceConstant* Translucent =
            BlendInstance(Opaque, Root / Leaf(TEXT("MI_TranslucentChild")), BLEND_Translucent, Keep, Error);
        if (TestNotNull(Say(TEXT("translucent instance made: ")) + Error, Translucent))
            Compiles(Say(TEXT("an opaque material's translucent instance")), Compile(Opaque, Translucent));
        UMaterial* Clear =
            SceneReadMaterial(Root, *Leaf(TEXT("M_TranslucentParent")), BLEND_Translucent, false, Read, Keep);
        UMaterialInstanceConstant* Solid =
            BlendInstance(Clear, Root / Leaf(TEXT("MI_OpaqueChild")), BLEND_Opaque, Keep, Error);
        if (TestNotNull(Say(TEXT("opaque instance made: ")) + Error, Solid))
            Refused(Say(TEXT("a translucent material's opaque instance")), Compile(Clear, Solid));
        // Only a surface's blend mode decides: the game draws UI, decal and volume materials where no scene texture
        // is bound, though their blend modes are translucent (a volume's additive).
        Refused(Say(TEXT("translucent UI material")),
            Compile(SceneReadMaterial(
                Root, *Leaf(TEXT("M_UserInterface")), BLEND_Translucent, false, Read, Keep, MD_UI)));
        Refused(Say(TEXT("translucent UI material, read in a material function")),
            Compile(SceneReadMaterial(
                Root, *Leaf(TEXT("M_UserInterfaceInFunction")), BLEND_Translucent, true, Read, Keep, MD_UI)));
        Refused(Say(TEXT("translucent deferred decal")),
            Compile(SceneReadMaterial(
                Root, *Leaf(TEXT("M_DeferredDecal")), BLEND_Translucent, false, Read, Keep, MD_DeferredDecal)));
        Refused(Say(TEXT("additive volume material")),
            Compile(SceneReadMaterial(Root, *Leaf(TEXT("M_Volume")), BLEND_Additive, false, Read, Keep, MD_Volume)));
    }
    return true;
}

// The game's own "Soft" materials are opaque and masked materials that read the scene (drawn after the ground, where
// the game's engine binds it). The editor draws an imported one with the nodes' stand-in values. With the rules for a
// creator's material applied to them too they failed to compile for the editor, and Unreal drew its default grid in
// their place: the ground of an area near the camera. A material that is not the game's keeps the rule in the editor,
// so its maker sees at once that it cannot read the scene.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FP4GameSceneReadPreviewTest, "P4MapKit.Materials.GameSceneReadPreview",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FP4GameSceneReadPreviewTest::RunTest(const FString&)
{
    if (GUsingNullRHI)
    {
        AddWarning(TEXT("P4MapKit test not run. The editor has no renderer to compile a material for."));
        return true;
    }
    struct FMade
    {
        UPackage* Package = nullptr;
        UMaterial* Graph = nullptr;
        ~FMade()
        {
            if (Graph)
            {
                Graph->ClearFlags(RF_Public | RF_Standalone);
                Graph->MarkPendingKill();
            }
            if (Package)
            {
                Package->SetDirtyFlag(false);
                Package->MarkPendingKill();
            }
        }
    };
    const FString Run = FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower().Left(8);
    const auto Make = [&](FMade& Out, const TCHAR* Leaf, EBlendMode Blend, bool bGames) -> TArray<FString>
    {
        const FString Name = FString(Leaf) + TEXT("_") + Run;
        Out.Package = CreatePackage(*(TEXT("/Game/KadanTests/SceneReadPreview/") + Name));
        Out.Graph = NewObject<UMaterial>(Out.Package, *Name, RF_Public | RF_Standalone);
        Out.Graph->BlendMode = Blend;
        Out.Graph->SetShadingModel(MSM_Unlit);
        // Both reads reach the pixel shader: the depth scales the colour.
        auto* Depth = Node<UMaterialExpressionKadanSceneDepth>(Out.Graph);
        auto* Color = Node<UMaterialExpressionKadanSceneColor>(Out.Graph);
        auto* Both = Node<UMaterialExpressionMultiply>(Out.Graph);
        Both->A.Expression = Color;
        Both->B.Expression = Depth;
        Out.Graph->EmissiveColor.Expression = Both;
        if (bGames)
        {
            FP4OriginalRecord Record;
            Record.Package = Out.Package->GetName();
            Record.Class = Out.Graph->GetClass()->GetPathName();
            Record.Kind = TEXT("material");
            FString Error;
            TestTrue(TEXT("The material is recorded as the game's: ") + Error, P4MarkOriginalAsset(Out.Graph, Record, Error));
        }
        Out.Graph->PostEditChange();
        const FMaterialResource* Resource = Out.Graph->GetMaterialResource(GMaxRHIFeatureLevel);
        return Resource ? Resource->GetCompileErrors() : TArray<FString>{TEXT("the material has no resource")};
    };
    {
        FMade Soft;
        const TArray<FString> Errors = Make(Soft, TEXT("M_GameSoftOpaque"), BLEND_Opaque, true);
        TestEqual(TEXT("An opaque material of the game's that reads the scene compiles for the editor (") +
                      FString::Join(Errors, TEXT(" | ")) + TEXT(")"),
            Errors.Num(), 0);
    }
    {
        FMade Soft;
        const TArray<FString> Errors = Make(Soft, TEXT("M_GameSoftMasked"), BLEND_Masked, true);
        TestEqual(TEXT("A masked material of the game's that reads the scene compiles for the editor (") +
                      FString::Join(Errors, TEXT(" | ")) + TEXT(")"),
            Errors.Num(), 0);
    }
    {
        FMade Own;
        const TArray<FString> Errors = Make(Own, TEXT("M_OwnOpaque"), BLEND_Opaque, false);
        TestTrue(TEXT("An opaque material that is not the game's is still refused in the editor (") +
                     FString::Join(Errors, TEXT(" | ")) + TEXT(")"),
            Errors.Num() > 0);
    }
    return !HasAnyErrors();
}
#endif
