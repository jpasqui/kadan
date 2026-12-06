#include "P4KadanReadOnly.h"
#include "P4GamePaths.h"
#include "P4KadanAssetPolicy.h"
#include "P4CreatorMaterialFactories.h"
#include "P4GameReplacement.h"
#include "AssetToolsModule.h"
#include "ContentBrowserModule.h"
#include "DesktopPlatformModule.h"
#include "EditorStyleSet.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "IAssetTools.h"
#include "IAssetTypeActions.h"
#include "IDesktopPlatform.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "Modules/ModuleManager.h"
#include "ToolMenuEntry.h"
#include "ToolMenuSection.h"
#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include "Windows/WindowsHWrapper.h"
#include "Windows/HideWindowsPlatformTypes.h"
#endif

namespace P4Kadan
{
namespace
{
using FWeakAssets = TArray<TWeakObjectPtr<UObject>>;

FWeakAssets WeakAssets(const TArray<UObject*>& Objects)
{
    FWeakAssets Out;
    for (UObject* Object : Objects)
        if (Object)
            Out.Add(Object);
    return Out;
}

TArray<UObject*> LiveAssets(const FWeakAssets& Objects)
{
    TArray<UObject*> Out;
    for (const auto& Object : Objects)
        if (UObject* Live = Object.Get())
            Out.Add(Live);
    return Out;
}

FWeakAssets MaterialParents(const TArray<UObject*>& Objects)
{
    FWeakAssets Out;
    for (UObject* Object : Objects)
        if (IsValid(Object) && Object->IsA<UMaterialInterface>() && !GetAssetPolicy(Object).StandIn)
            Out.Add(Object);
    return Out;
}

FWeakAssets MaterialTextures(const TArray<UObject*>& Objects)
{
    FWeakAssets Out;
    for (UObject* Object : Objects)
        if (IsValid(Object) && Object->IsA<UTexture>() && !GetAssetPolicy(Object).StandIn)
            Out.Add(Object);
    return Out;
}

FUIAction CreatorMaterialAction(const FWeakAssets& Textures)
{
    return FUIAction(FExecuteAction::CreateLambda(
                         [Textures]()
                         {
                             P4CreateCreatorMaterials(LiveAssets(Textures));
                         }),
        FCanExecuteAction::CreateLambda(
            [Textures]()
            {
                for (const auto& Texture : Textures)
                    if (Texture.IsValid())
                        return true;
                return false;
            }));
}

FUIAction CreatorInstanceAction(const FWeakAssets& Parents)
{
    return FUIAction(FExecuteAction::CreateLambda(
                         [Parents]()
                         {
                             P4CreateCreatorMaterialInstances(LiveAssets(Parents));
                         }),
        FCanExecuteAction::CreateLambda(
            [Parents]()
            {
                for (const auto& Parent : Parents)
                    if (Parent.IsValid())
                        return true;
                return false;
            }));
}

// The program file an object's code is in, from its table of virtual functions. Null when it is not loaded.
void* CodeOf(const void* Object)
{
#if PLATFORM_WINDOWS
    HMODULE Module = nullptr;
    const void* Table = *static_cast<void* const*>(Object);
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            static_cast<LPCWSTR>(Table), &Module))
        return Module;
#endif
    return nullptr;
}

// Wraps material/texture AssetTypeActions to route "Create Material" and "Create Material Instance"
// through Kadan's owned factories and show PreviewDescription on approximate game material previews.
class FMaterialAssetActions final : public IAssetTypeActions
{
public:
    explicit FMaterialAssetActions(TSharedRef<IAssetTypeActions> InPrevious)
        : Previous(InPrevious), Code(CodeOf(&InPrevious.Get()))
    {}
    TSharedRef<IAssetTypeActions> Previous;
    void* Code;
    virtual FText GetName() const override { return Previous->GetName(); }
    virtual UClass* GetSupportedClass() const override { return Previous->GetSupportedClass(); }
    virtual FColor GetTypeColor() const override { return Previous->GetTypeColor(); }
    virtual bool HasActions(const TArray<UObject*>& Objects) const override { return Previous->HasActions(Objects); }
    virtual void GetActions(const TArray<UObject*>& Objects, FMenuBuilder& Menu) override
    {
        const FWeakAssets Selected = WeakAssets(Objects);
        Previous->GetActions(Objects, Menu);
        const TArray<UObject*> Surviving = LiveAssets(Selected);
        const auto Parents = MaterialParents(Surviving);
        if (Parents.Num())
            Menu.AddMenuEntry(FText::FromString(TEXT("Create Material Instance")),
                FText::FromString(TEXT("Create an instance that uses the selected material as its parent.")),
                FSlateIcon(), CreatorInstanceAction(Parents));
        const auto Textures = MaterialTextures(Surviving);
        if (Textures.Num())
            Menu.AddMenuEntry(FText::FromString(TEXT("Create Material")),
                FText::FromString(TEXT("Create a material that uses the selected texture.")), FSlateIcon(),
                CreatorMaterialAction(Textures));
    }
    virtual void GetActions(const TArray<UObject*>& Objects, FToolMenuSection& Section) override
    {
        const FWeakAssets Selected = WeakAssets(Objects);
        Previous->GetActions(Objects, Section);
        const TArray<UObject*> Surviving = LiveAssets(Selected);
        const auto Parents = MaterialParents(Surviving);
        if (Parents.Num())
        {
            if (FToolMenuEntry* Entry = Section.FindEntry(TEXT("Material_NewMIC")))
                *Entry = FToolMenuEntry::InitMenuEntry(TEXT("Material_NewMIC"),
                    FText::FromString(TEXT("Create Material Instance")),
                    FText::FromString(TEXT("Create an instance that uses the selected material as its parent.")),
                    FSlateIcon(FEditorStyle::GetStyleSetName(), TEXT("ClassIcon.MaterialInstanceConstant")),
                    FToolUIActionChoice(CreatorInstanceAction(Parents)));
            else
                Section.AddMenuEntry(TEXT("Material_NewMIC"), FText::FromString(TEXT("Create Material Instance")),
                    FText::FromString(TEXT("Create an instance that uses the selected material as its parent.")),
                    FSlateIcon(), FToolUIActionChoice(CreatorInstanceAction(Parents)));
        }
        const auto Textures = MaterialTextures(Surviving);
        if (Textures.Num())
        {
            if (FToolMenuEntry* Entry = Section.FindEntry(TEXT("Texture_CreateMaterial")))
                *Entry = FToolMenuEntry::InitMenuEntry(TEXT("Texture_CreateMaterial"),
                    FText::FromString(TEXT("Create Material")),
                    FText::FromString(TEXT("Create a material that uses the selected texture.")),
                    FSlateIcon(FEditorStyle::GetStyleSetName(), TEXT("ClassIcon.Material")),
                    FToolUIActionChoice(CreatorMaterialAction(Textures)));
            else
                Section.AddMenuEntry(TEXT("Texture_CreateMaterial"), FText::FromString(TEXT("Create Material")),
                    FText::FromString(TEXT("Create a material that uses the selected texture.")), FSlateIcon(),
                    FToolUIActionChoice(CreatorMaterialAction(Textures)));
        }
    }
    virtual void OpenAssetEditor(
        const TArray<UObject*>& Objects, TSharedPtr<IToolkitHost> Host = TSharedPtr<IToolkitHost>()) override
    {
        Previous->OpenAssetEditor(Objects, Host);
    }
    virtual void AssetsActivated(const TArray<UObject*>& Objects, EAssetTypeActivationMethod::Type Type) override
    {
        Previous->AssetsActivated(Objects, Type);
    }
    virtual bool AssetsActivatedOverride(
        const TArray<UObject*>& Objects, EAssetTypeActivationMethod::Type Type) override
    {
        return Previous->AssetsActivatedOverride(Objects, Type);
    }
    virtual TArray<FAssetData> GetValidAssetsForPreviewOrEdit(TArrayView<const FAssetData> Data, bool Preview) override
    {
        return Previous->GetValidAssetsForPreviewOrEdit(Data, Preview);
    }
    virtual bool CanFilter() override { return Previous->CanFilter(); }
    virtual bool CanLocalize() const override { return Previous->CanLocalize(); }
    virtual bool CanMerge() const override { return Previous->CanMerge(); }
    virtual void Merge(UObject* Object) override { Previous->Merge(Object); }
    virtual void Merge(UObject* Base, UObject* Remote, UObject* Local, const FOnMergeResolved& Done) override
    {
        Previous->Merge(Base, Remote, Local, Done);
    }
    virtual uint32 GetCategories() override { return Previous->GetCategories(); }
    virtual FString GetObjectDisplayName(UObject* Object) const override
    {
        return Previous->GetObjectDisplayName(Object);
    }
    virtual const TArray<FText>& GetSubMenus() const override { return Previous->GetSubMenus(); }
    virtual bool ShouldForceWorldCentric() override { return Previous->ShouldForceWorldCentric(); }
    virtual void PerformAssetDiff(
        UObject* Old, UObject* New, const FRevisionInfo& OldRevision, const FRevisionInfo& NewRevision) const override
    {
        Previous->PerformAssetDiff(Old, New, OldRevision, NewRevision);
    }
    virtual UThumbnailInfo* GetThumbnailInfo(UObject* Asset) const override
    {
        return Previous->GetThumbnailInfo(Asset);
    }
    virtual EThumbnailPrimType GetDefaultThumbnailPrimitiveType(UObject* Asset) const override
    {
        return Previous->GetDefaultThumbnailPrimitiveType(Asset);
    }
    virtual TSharedPtr<SWidget> GetThumbnailOverlay(const FAssetData& Data) const override
    {
        return Previous->GetThumbnailOverlay(Data);
    }
    virtual FText GetAssetDescription(const FAssetData& Data) const override
    {
        const FText Stock = Previous->GetAssetDescription(Data);
        UObject* Asset = Data.IsAssetLoaded() ? Data.GetAsset() : nullptr;
        return Asset ? PreviewDescription(Asset, Stock) : Stock;
    }
    virtual bool IsImportedAsset() const override { return Previous->IsImportedAsset(); }
    virtual void GetResolvedSourceFilePaths(const TArray<UObject*>& Objects, TArray<FString>& Paths) const override
    {
        Previous->GetResolvedSourceFilePaths(Objects, Paths);
    }
    virtual void GetSourceFileLabels(const TArray<UObject*>& Objects, TArray<FString>& Labels) const override
    {
        Previous->GetSourceFileLabels(Objects, Labels);
    }
    virtual void BuildBackendFilter(FARFilter& Filter) override { Previous->BuildBackendFilter(Filter); }
    virtual FText GetDisplayNameFromAssetData(const FAssetData& Data) const override
    {
        return Previous->GetDisplayNameFromAssetData(Data);
    }
    virtual void SetSupported(bool Value) override { Previous->SetSupported(Value); }
    virtual bool IsSupported() const override { return Previous->IsSupported(); }
};

TArray<TSharedPtr<FMaterialAssetActions>> Routed;
FDelegateHandle ModulesChanged, MenuExtender;

bool IsRouted(const TSharedPtr<IAssetTypeActions>& Action)
{
    for (const auto& Wrapper : Routed)
        if (static_cast<IAssetTypeActions*>(Wrapper.Get()) == Action.Get())
            return true;
    return false;
}

void RouteMaterialAndTextureActions()
{
    if (!FModuleManager::Get().IsModuleLoaded("AssetTools"))
        return;
    IAssetTools& Tools = FModuleManager::GetModuleChecked<FAssetToolsModule>("AssetTools").Get();
    TArray<TWeakPtr<IAssetTypeActions>> Existing;
    Tools.GetAssetTypeActionsList(Existing);
    for (const auto& Weak : Existing)
    {
        const auto Action = Weak.Pin();
        UClass* Supported = Action ? Action->GetSupportedClass() : nullptr;
        if (!Action || IsRouted(Action) || !Supported)
            continue;
        if (!Supported->IsChildOf(UMaterialInterface::StaticClass()) && !Supported->IsChildOf(UTexture::StaticClass()))
            continue;
        auto Wrapper = MakeShared<FMaterialAssetActions>(Action.ToSharedRef());
        Tools.UnregisterAssetTypeActions(Action.ToSharedRef());
        Tools.RegisterAssetTypeActions(Wrapper);
        Routed.Add(Wrapper);
    }
}

void ForgetUnloaded()
{
    if (!FModuleManager::Get().IsModuleLoaded("AssetTools"))
        return;
    IAssetTools& Tools = FModuleManager::GetModuleChecked<FAssetToolsModule>("AssetTools").Get();
    for (int32 Index = Routed.Num() - 1; Index >= 0; --Index)
    {
        const TSharedPtr<FMaterialAssetActions> Wrapper = Routed[Index];
        if (!Wrapper->Code || CodeOf(&Wrapper->Previous.Get()) == Wrapper->Code)
            continue;
        Tools.UnregisterAssetTypeActions(Wrapper.ToSharedRef());
        new TSharedRef<IAssetTypeActions>(Wrapper->Previous);
        Routed.RemoveAt(Index);
    }
}

// "Replace with my own file" on one of the game's textures or static meshes (K9): the person's image or FBX
// is imported as the asset at the game's path, so everywhere the game uses it gets theirs.
void ReplaceWithOwnFile(const FSoftObjectPath& Path)
{
    UObject* Asset = Path.TryLoad();
    FString Why;
    if (!P4CanReplaceGameAsset(Asset, &Why))
    {
        Tell(Why);
        return;
    }
    IDesktopPlatform* Desktop = FDesktopPlatformModule::Get();
    if (!Desktop)
    {
        Tell(TEXT("Kadan cannot open a file dialog here."));
        return;
    }
    const bool Texture = Asset->IsA<UTexture2D>();
    TArray<FString> Files;
    const void* Parent = FSlateApplication::IsInitialized()
        ? FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr)
        : nullptr;
    if (!Desktop->OpenFileDialog(Parent, FString::Printf(TEXT("Replace %s with your own file"), *Asset->GetName()),
            FString(), FString(),
            Texture
                ? TEXT(
                      "Image files (*.png;*.jpg;*.jpeg;*.tga;*.bmp;*.psd;*.exr)|*.png;*.jpg;*.jpeg;*.tga;*.bmp;*.psd;*.exr")
                : TEXT("FBX or OBJ files (*.fbx;*.obj)|*.fbx;*.obj"),
            EFileDialogFlags::None, Files) ||
        Files.Num() != 1)
        return;
    FString Error;
    UObject* Made = P4ReplaceGameAsset(Asset, Files[0], Error);
    if (!Made)
    {
        Tell(Error);
        return;
    }
    Tell(Made->GetName() +
        (Texture
                ? TEXT(
                      " is now your own texture at the game's path. Save it, and export ships it in place of the game's.")
                : TEXT(
                      " is now your own mesh at the game's path. Its shape and collision come from your file. Save it, and export ships it in place of the game's.")));
}

TSharedRef<FExtender> ReplaceMenu(const TArray<FAssetData>& Selected)
{
    TSharedRef<FExtender> Extender = MakeShared<FExtender>();
    if (Selected.Num() == 1 &&
        (Selected[0].AssetClass == FName(TEXT("Texture2D")) || Selected[0].AssetClass == FName(TEXT("StaticMesh"))))
    {
        const FString Package = Selected[0].PackageName.ToString();
        if (P4IsContentPackage(Package) && !P4IsModFolderPackage(Package))
        {
            const FSoftObjectPath Path = Selected[0].ToSoftObjectPath();
            Extender->AddMenuExtension(TEXT("GetAssetActions"), EExtensionHook::First, nullptr,
                FMenuExtensionDelegate::CreateLambda(
                    [Path](FMenuBuilder& Menu)
                    {
                        Menu.AddMenuEntry(FText::FromString(TEXT("Replace with my own file")),
                            FText::FromString(TEXT(
                                "Imports your image or FBX file in place of this game asset. Everywhere the game uses it gets yours.")),
                            FSlateIcon(),
                            FUIAction(FExecuteAction::CreateLambda([Path]() { ReplaceWithOwnFile(Path); })));
                    }));
        }
    }
    return Extender;
}
} //namespace

void InitializeAssetActions()
{
    if (Routed.Num() || MenuExtender.IsValid() || IsRunningCommandlet() || !IsInGameThread() || !FApp::CanEverRender())
        return;
    RouteMaterialAndTextureActions();
    FContentBrowserModule& Browser = FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"));
    auto Extender = FContentBrowserMenuExtender_SelectedAssets::CreateStatic(&ReplaceMenu);
    MenuExtender = Extender.GetHandle();
    Browser.GetAllAssetViewContextMenuExtenders().Add(Extender);
    ModulesChanged = FModuleManager::Get().OnModulesChanged().AddLambda(
        [](FName, EModuleChangeReason Reason)
        {
            if (Reason == EModuleChangeReason::ModuleUnloaded)
                ForgetUnloaded();
            else if (Reason == EModuleChangeReason::ModuleLoaded)
                RouteMaterialAndTextureActions();
        });
}

void ShutdownAssetActions()
{
    FModuleManager::Get().OnModulesChanged().Remove(ModulesChanged);
    if (FModuleManager::Get().IsModuleLoaded(TEXT("ContentBrowser")))
    {
        FContentBrowserModule& Browser = FModuleManager::GetModuleChecked<FContentBrowserModule>(
            TEXT("ContentBrowser"));
        const FDelegateHandle Handle = MenuExtender;
        Browser.GetAllAssetViewContextMenuExtenders().RemoveAll(
            [Handle](const FContentBrowserMenuExtender_SelectedAssets& One) { return One.GetHandle() == Handle; });
    }
    MenuExtender.Reset();
    ModulesChanged.Reset();
    if (FModuleManager::Get().IsModuleLoaded("AssetTools"))
    {
        IAssetTools& Tools = FModuleManager::GetModuleChecked<FAssetToolsModule>("AssetTools").Get();
        for (const auto& Wrapper : Routed)
        {
            const auto Current = Tools.GetAssetTypeActionsForClass(Wrapper->GetSupportedClass()).Pin();
            Tools.UnregisterAssetTypeActions(Wrapper.ToSharedRef());
            Tools.RegisterAssetTypeActions(Wrapper->Previous);
            if (Current && Current != Wrapper)
            {
                Tools.UnregisterAssetTypeActions(Current.ToSharedRef());
                Tools.RegisterAssetTypeActions(Current.ToSharedRef());
            }
        }
    }
    Routed.Empty();
}
} //namespace P4Kadan
