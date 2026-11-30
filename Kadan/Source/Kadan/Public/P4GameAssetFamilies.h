#pragma once

// What export writes at a game asset's own path when the creator edits it. Every imported asset can be
// edited; a family without a row is refused at export. Levels and tables ship as changes with Tsuchi and
// whole without it. A WholePackage row ships the edited asset whole only when the editor holds all of it
// (P4Kadan::HoldsWholeGameAsset). Each row says whether a whole edited asset has been seen in the game.
namespace P4Kadan
{
enum class EGameAssetFamily
{
    Level,
    DataTable,
    ActorBlueprint,
    AnimationBlueprint,
    WidgetBlueprint,
    BlueprintInterface,
    OtherBlueprint,
    Texture,
    StaticMesh,
    SkeletalMesh,
    Material,
    MaterialInstance,
    MaterialParameters,
    Animation,
    Skeleton,
    PhysicsAsset,
    Particle,
    Niagara,
    Sound,
    AudioEvent,
    Sequence,
    Curve,
    Font,
    DataAsset,
    UserStruct,
    UserEnum,
    Other,
    Count
};
enum class EGameAssetShipping
{
    Unsupported,
    LevelChanges,
    TableFields,
    WholePackage
};
struct FGameAssetFamilyPolicy
{
    EGameAssetFamily Family;
    EGameAssetShipping Shipping;
};
constexpr FGameAssetFamilyPolicy GameAssetFamilies[] = {
    {EGameAssetFamily::Level, EGameAssetShipping::LevelChanges},
    {EGameAssetFamily::DataTable, EGameAssetShipping::TableFields},
    // GCrackPotS whole-package value/component/BeginPlay edits observed in Cave000, 2026-10-25.
    {EGameAssetFamily::ActorBlueprint, EGameAssetShipping::WholePackage},
    // Whole original parameter, texture, base, static-switch and C4 edits observed in game, 2026-10-25.
    {EGameAssetFamily::MaterialInstance, EGameAssetShipping::WholePackage},
    // Cooked whole from the editor's asset, as the creator's own of these classes are. Not yet seen in the game
    // as edited game assets (decided 2026-11-30: ship them, test in the game).
    {EGameAssetFamily::Texture, EGameAssetShipping::WholePackage},
    {EGameAssetFamily::StaticMesh, EGameAssetShipping::WholePackage},
    {EGameAssetFamily::SkeletalMesh, EGameAssetShipping::WholePackage},
    {EGameAssetFamily::Skeleton, EGameAssetShipping::WholePackage},
    {EGameAssetFamily::Animation, EGameAssetShipping::WholePackage},
    // Not Material: export compiles a material through a runtime copy in the mod's folder that it changes for the
    // game (usage, decal rewrites). A recovered master at its game path needs those changes made and undone on the
    // creator's own asset around the cook.
};
constexpr EGameAssetShipping GameAssetShipping(EGameAssetFamily Family)
{
    for (const auto& Row : GameAssetFamilies)
        if (Row.Family == Family)
            return Row.Shipping;
    return EGameAssetShipping::Unsupported;
}
} //namespace P4Kadan
