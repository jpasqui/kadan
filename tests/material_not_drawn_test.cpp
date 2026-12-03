#include "core/material_not_drawn.h"
#include <iostream>
#include <map>
using namespace P4MapKit;
using namespace P4MapKit::MaterialNotDrawn;
#define CHECK(X) do { if (!(X)) { std::cerr << __LINE__ << ": " << #X << '\n'; return 1; } } while (false)

namespace {
using EKind = FDecodedValue::EKind;
// A master as the cook writes it: the draw order only where it is not the default.
FMaterialCookedRecord Master(const std::string& Package, const FDecodedValue* Order = nullptr)
{
    FMaterialCookedRecord R;
    R.Package = Package;
    R.Class = "Material";
    R.Properties.Fields.push_back({"C4MaterialMeshType", FDecodedValue::Atom(EKind::Enum, "C4MMT_Terrain")});
    if (Order)
        R.Properties.Fields.push_back({"C4MaterialDrawOrder", *Order});
    return R;
}
FMaterialCookedRecord Instance(const std::string& Package, const std::string& Parent)
{
    FMaterialCookedRecord R;
    R.Package = Package;
    R.Class = "MaterialInstanceConstant";
    if (!Parent.empty())
    {
        const auto Name = Parent.substr(Parent.find_last_of('/') + 1);
        R.Properties.Fields.push_back({"Parent", FDecodedValue::Atom(EKind::HardReference, Parent + "." + Name)});
    }
    return R;
}
struct FGame
{
    std::map<std::string, FMaterialCookedRecord> Records;
    int Reads = 0;
    FRead Reader()
    {
        return [this](const std::string& Package, FMaterialCookedRecord& Out, std::string& Why) {
            ++Reads;
            const auto Found = Records.find(Package);
            if (Found == Records.end())
            {
                Why = "not in the game's files";
                return false;
            }
            Out = Found->second;
            return true;
        };
    }
    void Add(const FMaterialCookedRecord& R) { Records[R.Package] = R; }
};
const std::string Folder = "/Game/Carrot4/Terrain/Area/Area003/Grounds/Bases/Materials/";
const std::string Opaque = "/Game/Carrot4/Materials/M_stg_Ground_Layer_Opaque_00_Master";
const std::string Soft = "/Game/Carrot4/Materials/M_stg_Ground_Layer_Soft_Opaque_00_Master";
} // namespace

int main()
{
    FGame Game;
    const auto GroundSoft = FDecodedValue::Atom(EKind::Enum, "C4MDO_GroundSoft");
    // As the game's 1.1.1 files have them: the plain instance on the master that sets GroundSoft, its _SoftOff and
    // _LOD1 copies on the master that leaves the draw order at its default.
    Game.Add(Master(Opaque));
    Game.Add(Master(Soft, &GroundSoft));
    Game.Add(Instance(Folder + "MI_stg_Area003_G_Ground60", Soft));
    Game.Add(Instance(Folder + "MI_stg_Area003_G_Ground60_SoftOff", Opaque));
    Game.Add(Instance(Folder + "MI_stg_Area003_G_Ground60_LOD1", Opaque));

    auto R = CookedDrawOrder(Folder + "MI_stg_Area003_G_Ground60", Game.Reader());
    CHECK(R.Order == EOrder::GroundSoft && R.Master == Soft && R.Why.empty());
    R = CookedDrawOrder(Folder + "MI_stg_Area003_G_Ground60_SoftOff", Game.Reader());
    CHECK(R.Order == EOrder::Default && R.Master == Opaque && R.Why.empty());
    CHECK(CookedDrawOrder(Folder + "MI_stg_Area003_G_Ground60_LOD1", Game.Reader()).Order == EOrder::Default);
    CHECK(CookedDrawOrder(Soft, Game.Reader()).Order == EOrder::GroundSoft);
    // The order is the master's, through any number of instances.
    Game.Add(Instance("/Game/MI_Child", Folder + "MI_stg_Area003_G_Ground60"));
    R = CookedDrawOrder("/Game/MI_Child", Game.Reader());
    CHECK(R.Order == EOrder::GroundSoft && R.Master == Soft);

    // Each value by its name, with or without the enum's name before it, and as a byte.
    const auto SceneColor = FDecodedValue::Atom(EKind::Enum, "EC4MaterialDrawOrder::C4MDO_XluUseSceneColor");
    const auto Default = FDecodedValue::Atom(EKind::Name, "C4MDO_Default");
    auto Byte = FDecodedValue::Atom(EKind::Enum, "1");
    Byte.EnumNumeric = true;
    Game.Add(Master("/Game/M_Water", &SceneColor));
    Game.Add(Master("/Game/M_Default", &Default));
    Game.Add(Master("/Game/M_Byte", &Byte));
    CHECK(CookedDrawOrder("/Game/M_Water", Game.Reader()).Order == EOrder::SceneColor);
    CHECK(CookedDrawOrder("/Game/M_Default", Game.Reader()).Order == EOrder::Default);
    CHECK(CookedDrawOrder("/Game/M_Byte", Game.Reader()).Order == EOrder::GroundSoft);

    // What cannot be read is unknown, never the default.
    const auto Number = FDecodedValue::Atom(EKind::Number, "1");
    const auto Other = FDecodedValue::Atom(EKind::Enum, "C4MDO_Later");
    const auto BareNumber = FDecodedValue::Atom(EKind::Enum, "1");
    Game.Add(Master("/Game/M_Number", &Number));
    Game.Add(Master("/Game/M_Other", &Other));
    Game.Add(Master("/Game/M_BareNumber", &BareNumber));
    Game.Add(Instance("/Game/MI_NoParent", ""));
    Game.Add(Instance("/Game/MI_Missing", "/Game/M_NotThere"));
    Game.Add(Instance("/Game/MI_LoopA", "/Game/MI_LoopB"));
    Game.Add(Instance("/Game/MI_LoopB", "/Game/MI_LoopA"));
    auto Texture = Master("/Game/T_Texture");
    Texture.Class = "Texture2D";
    Game.Add(Texture);
    Game.Add(Instance("/Game/MI_OnTexture", "/Game/T_Texture"));
    for (const char* Package : {"/Game/M_Number", "/Game/M_Other", "/Game/M_BareNumber", "/Game/MI_NoParent",
                                "/Game/MI_Missing", "/Game/MI_LoopA", "/Game/MI_OnTexture", "/Game/Nowhere"})
    {
        R = CookedDrawOrder(Package, Game.Reader());
        CHECK(R.Order == EOrder::Unknown && !R.Why.empty());
    }
    CHECK(CookedDrawOrder("/Game/MI_Missing", Game.Reader()).Why.find("/Game/M_NotThere") != std::string::npos);
    CHECK(CookedDrawOrder("/Game/MI_Child", FRead()).Order == EOrder::Unknown);
    // A parent chain is read once per link.
    Game.Reads = 0;
    CookedDrawOrder("/Game/MI_Child", Game.Reader());
    CHECK(Game.Reads == 3);

    // A chain whose links come from two places: a master the mod ships, as Kadan holds it, above the game's instance.
    Game.Add(Instance("/Game/MI_OnShipped", "/Game/Mods/x/M_Mine"));
    FLink Held;
    Held.Decides = true;
    Held.Result = {EOrder::GroundSoft, "/Game/Mods/x/M_Mine", ""};
    R = DrawOrder("/Game/MI_OnShipped", [&](const std::string& Package, FLink& Out, std::string& Why) {
        if (Package == "/Game/Mods/x/M_Mine")
        {
            Out = Held;
            return true;
        }
        FMaterialCookedRecord Record;
        if (!Game.Reader()(Package, Record, Why))
            return false;
        Out = CookedLink(Record);
        return true;
    });
    CHECK(R.Order == EOrder::GroundSoft && R.Master == "/Game/Mods/x/M_Mine");
    CHECK(DrawOrder("/Game/MI_OnShipped", FReadLink()).Order == EOrder::Unknown);

    // The rule, as seen in the game: a LOD with a GroundSoft slot draws only its GroundSoft slots.
    const auto G = EOrder::GroundSoft, D = EOrder::Default, X = EOrder::SceneColor;
    CHECK(LeftOut({{0, D}, {1, D}, {2, D}, {3, D}, {4, G}}) == (std::vector<int>{0, 1, 2, 3}));
    CHECK(LeftOut({{0, G}, {1, G}, {2, D}}) == std::vector<int>{2});
    CHECK(LeftOut({{2, X}, {0, G}}) == std::vector<int>{2});
    // One slot in two sections counts once.
    CHECK(LeftOut({{3, D}, {0, G}, {3, D}}) == std::vector<int>{3});
    // A LOD of one draw order draws whole: the game's ground meshes are GroundSoft in LOD 0 and default below it.
    CHECK(LeftOut({{0, G}, {1, G}}).empty() && LeftOut({{0, D}, {1, D}}).empty() && LeftOut({{0, D}, {1, X}}).empty());
    CHECK(LeftOut({{0, G}}).empty() && LeftOut({}).empty());

    CHECK(PackageOf("/Game/A/M.M") == "/Game/A/M" && PackageOf("/Game/A/M") == "/Game/A/M");
    // Some of the game's names spell the suffix _SoftOfF.
    CHECK(PlainName("MI_stg_Area003_G_Ground60_SoftOff") == "MI_stg_Area003_G_Ground60");
    CHECK(PlainName(Folder + "MI_stg_Area003_G_Ground33_SoftOfF") == Folder + "MI_stg_Area003_G_Ground33");
    CHECK(PlainName("MI_stg_Area003_G_Ground06_LOD1") == "MI_stg_Area003_G_Ground06" &&
          PlainName("MI_stg_Area003_G_Ground06_LOD2") == "MI_stg_Area003_G_Ground06");
    CHECK(PlainName("MI_stg_Area003_G_Ground60").empty() && PlainName("_SoftOff").empty() &&
          PlainName("MI_Rock_LODAll").empty() && PlainName("").empty());

    CHECK(Listed({"a"}) == "a" && Listed({"a", "b"}) == "a and b" && Listed({"a", "b", "c"}) == "a, b and c");
    const FWhere Where{"Beach_P", "Beach", "StaticMeshComponent0", "/Game/Mods/demo/SM_Beach", 0};
    CHECK(Owner(Where) == "Beach's component StaticMeshComponent0");
    CHECK(Owner(FWhere{"BP_Rock", "", "Mesh", "/Game/SM", 0}) == "component Mesh");
    CHECK(Start(Where, "The game", " draws") == "Beach_P: the game draws");
    CHECK(Start(FWhere{"", "Beach", "Mesh", "/Game/SM", 0}, "The game", " draws") == "The game draws");
    const auto SoftOff = Folder + "MI_stg_Area003_G_Ground60_SoftOff", Plain = Folder + "MI_stg_Area003_G_Ground60";
    const FUse Ground63{4, "Ground63", Folder + "MI_stg_Area003_G_Ground63", ""};
    // Every slot the game leaves out has a GroundSoft instance to use: the note names each swap once.
    CHECK(Note(Where, Ground63, {{0, "Ground60", SoftOff, Plain}, {1, "", SoftOff, Plain}}) ==
          "Beach_P: the game will not draw material slots 0 (Ground60) and 1 of Beach's component "
          "StaticMeshComponent0. In LOD 0 of its mesh /Game/Mods/demo/SM_Beach, slot 4 (Ground63) uses " +
              Ground63.Material + ", whose draw order is GroundSoft, and those slots' materials have another draw "
              "order. The game draws only the GroundSoft slots of such a LOD. Use " + Plain + " in place of " +
              SoftOff + ", or move those slots to a mesh of their own.");
    // One slot of a Blueprint's component, with nothing to swap in.
    CHECK(Note(FWhere{"", "", "Mesh", "/Game/SM", 2}, Ground63, {{1, "", "/Game/Mods/x/MI_Mine", ""}}) ==
          "The game will not draw material slot 1 of component Mesh. In LOD 2 of its mesh /Game/SM, slot 4 "
          "(Ground63) uses " + Ground63.Material + ", whose draw order is GroundSoft, and that slot's material has "
          "another draw order. The game draws only the GroundSoft slots of such a LOD. Give that slot a GroundSoft "
          "material too, or move that slot to a mesh of its own.");
    // Only some have one.
    CHECK(Note(Where, Ground63, {{0, "", SoftOff, Plain}, {1, "", "/Game/Mods/x/MI_Mine", ""}})
              .find("Give those slots GroundSoft materials too (" + Plain + " in place of " + SoftOff +
                    "), or move those slots to a mesh of their own.") != std::string::npos);
    const auto Text = Unreadable(Where, FUse{1, "Ground60", SoftOff, ""}, "it names no parent");
    CHECK(Text.find("Beach_P: material slot 1 (Ground60) of Beach's component StaticMeshComponent0 uses " + SoftOff +
                    ". Kadan could not read that material's draw order") == 0 &&
          Text.find("(it names no parent), so it cannot tell whether the game draws the whole mesh. Check") !=
              std::string::npos);
    CHECK(Unreadable(FWhere{"", "Beach", "Mesh", "/Game/SM", 0}, FUse{0, "", SoftOff, ""}, "x")
              .find("Material slot 0 of Beach's component Mesh uses ") == 0);
    std::cout << "material_not_drawn_test passed\n";
    return 0;
}
