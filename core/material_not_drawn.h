#pragma once
// Mesh sections the game does not draw. When one LOD of a static mesh has a section whose material has the draw order
// GroundSoft (C4MaterialDrawOrder, a setting of the master alone), the game draws only that LOD's GroundSoft sections.
// docs/internals/materials.md says how that is known. Export ships a creator's mesh with such a LOD as it is and tells
// the creator. A draw order it cannot read is said to be unread, never taken for the default.
#include "material_cooked.h"
#include <cctype>
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace P4MapKit {
namespace MaterialNotDrawn {

enum class EOrder { Default, GroundSoft, SceneColor, Unknown };

struct FResult
{
    EOrder Order = EOrder::Unknown;
    // The package of the master the order is read from.
    std::string Master;
    // Why the order could not be read.
    std::string Why;
};

inline FResult Unknown(const std::string& Why) { return {EOrder::Unknown, std::string(), Why}; }

// The package of an object path ("/Game/A/M.M" gives "/Game/A/M").
inline std::string PackageOf(const std::string& ObjectPath) { return ObjectPath.substr(0, ObjectPath.find('.')); }

// The package a cooked instance names as its parent, or empty.
inline std::string ParentPackage(const FMaterialCookedRecord& Record)
{
    const auto* Parent = Record.Properties.Field("Parent");
    if (!Parent || Parent->Text.empty() || Parent->Text[0] != '/' ||
        (Parent->Kind != FDecodedValue::EKind::HardReference && Parent->Kind != FDecodedValue::EKind::SoftPath))
        return std::string();
    return PackageOf(Parent->Text);
}

// The draw order in a cooked master's properties. The cook leaves out a value equal to its default. It writes the
// value by name; a byte is read too.
inline FResult MasterOrder(const FMaterialCookedRecord& Record)
{
    const auto* Field = Record.Properties.Field("C4MaterialDrawOrder");
    if (!Field)
        return {EOrder::Default, Record.Package, std::string()};
    std::string Text;
    if (!MaterialEnum(*Field, Text))
        return Unknown(Record.Package + ": C4MaterialDrawOrder is not an enum");
    const auto Scope = Text.rfind("::");
    if (Scope != std::string::npos)
        Text = Text.substr(Scope + 2);
    static const std::pair<const char*, EOrder> Names[] = {{"C4MDO_Default", EOrder::Default},
        {"C4MDO_GroundSoft", EOrder::GroundSoft}, {"C4MDO_XluUseSceneColor", EOrder::SceneColor}};
    for (std::size_t At = 0; At < 3; ++At)
        if (Text == Names[At].first || (Field->EnumNumeric && Text == std::to_string(At)))
            return {Names[At].second, Record.Package, std::string()};
    return Unknown(Record.Package + ": Kadan does not know the C4MaterialDrawOrder " + Text);
}

// One material of a chain as whoever holds it says: a master's draw order, or an instance's parent.
struct FLink
{
    bool Decides = false;
    FResult Result;
    std::string Parent;
};
inline FLink CookedLink(const FMaterialCookedRecord& Record)
{
    FLink Out;
    if (Record.Class == "Material")
    {
        Out.Decides = true;
        Out.Result = MasterOrder(Record);
    }
    else if (Record.Class != "MaterialInstanceConstant")
    {
        Out.Decides = true;
        Out.Result = Unknown(Record.Package + " is a " + Record.Class + ", not a material");
    }
    else
        Out.Parent = ParentPackage(Record);
    return Out;
}

// Reads one material of a chain by its package, or says why it could not.
using FReadLink = std::function<bool(const std::string& Package, FLink& Out, std::string& Why)>;

// The draw order of a material: its master's. Each link may come from somewhere else: the game's cooked package, or
// Kadan's copy of a material the mod ships.
inline FResult DrawOrder(const std::string& Package, const FReadLink& Read)
{
    std::set<std::string> Seen;
    std::string Next = Package;
    for (int Depth = 0; Depth < 64; ++Depth)
    {
        if (Next.empty())
            return Unknown(Package + ": a material instance names no parent");
        if (!Seen.insert(PropertyIdentity(Next)).second)
            return Unknown(Package + ": its parents form a loop");
        FLink Link;
        std::string Why;
        if (!Read || !Read(Next, Link, Why))
            return Unknown(Next + (Why.empty() ? std::string(" could not be read") : ": " + Why));
        if (Link.Decides)
            return Link.Result;
        Next = Link.Parent;
    }
    return Unknown(Package + ": its parents go deeper than 64");
}

// Reads one cooked material of the game's by its package, or says why it could not.
using FRead = std::function<bool(const std::string& Package, FMaterialCookedRecord& Out, std::string& Why)>;

// The draw order of a game material as the game's cooked packages alone have it.
inline FResult CookedDrawOrder(const std::string& Package, const FRead& Read)
{
    return DrawOrder(Package, [&Read](const std::string& Next, FLink& Out, std::string& Why) {
        FMaterialCookedRecord Record;
        if (!Read || !Read(Next, Record, Why))
            return false;
        if (Record.Package.empty())
            Record.Package = Next;
        Out = CookedLink(Record);
        return true;
    });
}

// One section of a LOD: its material slot and that material's draw order.
struct FSection
{
    int Slot = 0;
    EOrder Order = EOrder::Unknown;
};

// The slots of one LOD the game leaves out: every slot whose order is not GroundSoft, when another slot's is. Empty
// when the game draws the whole LOD. An order that could not be read is the caller's to report first.
inline std::vector<int> LeftOut(const std::vector<FSection>& Sections)
{
    bool Soft = false;
    std::set<int> Others;
    for (const FSection& Section : Sections)
        if (Section.Order == EOrder::GroundSoft)
            Soft = true;
        else
            Others.insert(Section.Slot);
    return Soft ? std::vector<int>(Others.begin(), Others.end()) : std::vector<int>();
}

// The name of the game's GroundSoft instance beside one of its default-order copies ("MI_x_SoftOff", "MI_x_LOD1" and
// "MI_x_LOD2" give "MI_x"), or empty. Some of the game's names spell the first _SoftOfF.
inline std::string PlainName(const std::string& Name)
{
    for (const std::string Suffix : {"_softoff", "_lod1", "_lod2"})
    {
        if (Name.size() <= Suffix.size())
            continue;
        std::size_t At = 0;
        while (At < Suffix.size() &&
               std::tolower(static_cast<unsigned char>(Name[Name.size() - Suffix.size() + At])) == Suffix[At])
            ++At;
        if (At == Suffix.size())
            return Name.substr(0, Name.size() - Suffix.size());
    }
    return std::string();
}

// Where the LOD is: the level (or the Blueprint), the actor (empty in a Blueprint), the component, its mesh and the
// LOD.
struct FWhere
{
    std::string Level, Actor, Component, Mesh;
    int Lod = 0;
};

// One material slot of the LOD. Plain is the GroundSoft instance to use in place of Material, when there is one.
struct FUse
{
    int Slot = 0;
    std::string SlotName, Material, Plain;
};

inline std::string SlotLabel(const FUse& Use)
{
    return std::to_string(Use.Slot) + (Use.SlotName.empty() ? std::string() : " (" + Use.SlotName + ")");
}

// "a", "a and b", "a, b and c".
inline std::string Listed(const std::vector<std::string>& Items)
{
    std::string Out;
    for (std::size_t At = 0; At < Items.size(); ++At)
        Out += (At == 0 ? "" : At + 1 == Items.size() ? " and " : ", ") + Items[At];
    return Out;
}

// "Actor's component Name", or "component Name" in a Blueprint.
inline std::string Owner(const FWhere& Where)
{
    return (Where.Actor.empty() ? std::string("component ") : Where.Actor + "'s component ") + Where.Component;
}

// The start of a sentence about the level. Without a level it is a sentence of its own: the list of assets an export
// reviews says which asset it is about.
inline std::string Start(const FWhere& Where, const std::string& Capital, const std::string& Rest)
{
    return Where.Level.empty() ? Capital + Rest
                               : Where.Level + ": " + char(std::tolower(static_cast<unsigned char>(Capital[0]))) +
                                     Capital.substr(1) + Rest;
}

// What the creator is told. Soft is a slot of the LOD whose material is GroundSoft, Left the slots the game leaves out.
inline std::string Note(const FWhere& Where, const FUse& Soft, const std::vector<FUse>& Left)
{
    std::vector<std::string> Slots, Swaps;
    std::set<std::string> Swapped;
    bool Every = true;
    for (const FUse& Use : Left)
    {
        Slots.push_back(SlotLabel(Use));
        if (Use.Plain.empty())
            Every = false;
        else if (Swapped.insert(Use.Material).second)
            Swaps.push_back(Use.Plain + " in place of " + Use.Material);
    }
    const bool One = Left.size() == 1;
    std::string Out = Start(Where, "The game", " will not draw material slot") + (One ? " " : "s ") + Listed(Slots) +
        " of " + Owner(Where) + ". In LOD " + std::to_string(Where.Lod) + " of its mesh " + Where.Mesh + ", slot " +
        SlotLabel(Soft) + " uses " + Soft.Material + ", whose draw order is GroundSoft, and " +
        (One ? "that slot's material has another draw order" : "those slots' materials have another draw order") +
        ". The game draws only the GroundSoft slots of such a LOD. ";
    const std::string Move = One ? "move that slot to a mesh of its own." : "move those slots to a mesh of their own.";
    if (Every && !Swaps.empty())
        return Out + "Use " + Listed(Swaps) + ", or " + Move;
    return Out + (One ? "Give that slot a GroundSoft material too" : "Give those slots GroundSoft materials too") +
        (Swaps.empty() ? std::string() : " (" + Listed(Swaps) + ")") + ", or " + Move;
}

// What the creator is told when a draw order could not be read from the game's files.
inline std::string Unreadable(const FWhere& Where, const FUse& Use, const std::string& Why)
{
    return Start(Where, "Material", " slot ") + SlotLabel(Use) + " of " + Owner(Where) + " uses " + Use.Material +
        ". Kadan could not read that material's draw order from the game's files (" + Why +
        "), so it cannot tell whether the game draws the whole mesh. Check the game folder on the Import page of the "
        "Kadan panel.";
}

} // namespace MaterialNotDrawn
} // namespace P4MapKit
