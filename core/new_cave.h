#pragma once
// A creator's new story cave, as Tsuchi's "new_caves" section takes it. From the cave's settings this names the game
// assets Kadan generates for it (a parent scene, a scene and counts for each floor, a menu row) and writes the cave's
// manifest entry. Tsuchi's rules are in its DESIGN.md, "Added caves" (2026-11-28), and new_caves.cpp.
#include "dandori_stage.h"
#include <map>

namespace P4MapKit { namespace NewCave {

using DandoriStage::Refusal;
using DandoriStage::Fail;

constexpr std::size_t kMostFloors = 16;   // Tsuchi takes one to sixteen floors
constexpr std::size_t kCavesPerArea = 7;  // the list of areas shows seven caves of an area and crashes past them
// The game's scene a cave's parent scene inherits from: SD_Cave, so the story's initializer, which walks an area's
// stock caves (SD_CaveAreaNNN), passes over it.
inline constexpr const char* kStockParent = "/Game/Carrot4/GameScene/Game/SD_Cave.SD_Cave";
// The game's table the cave's menu row is copied from.
inline constexpr const char* kMenuTable = "/Game/Carrot4/Core/Cave/DT_UICaveInfo.DT_UICaveInfo";

struct Input {
    std::string ModId;                  // the mod's ID, as in mod.json
    std::string Id;                     // the cave's short ID, the key of its manifest entry
    std::string Name;                   // the cave's name, UTF-8, as the game shows it (MapName.<key>)
    std::string PackageRoot;            // the mod's content folder, such as /Game/Mods/example_course
    std::vector<std::string> Floors;    // each floor's persistent level, a package path, from the first down
    std::string Area;                   // the map whose story record holds the cave's, "<mod>:<map>", or empty for the hub
    std::vector<std::string> Pictures;  // one to three textures' object paths for the cave's screen, or none
};

struct Floor {
    std::string World;                  // the floor's level
    std::string Key;                    // <cave key>_F00: what an entrance's or a hole's ToLevelName names
    std::string ScenePackage, Scene;    // SD_<key>, its parent the cave's scene, opening World
    std::string CountsPackage, Counts;  // APN_<key>, what the floor holds
    std::string ListFolder;             // where the floor's placement list goes
    std::string ListsPackage, Lists;    // APL_<level>, in ListFolder: the floor's own list of placement lists, empty
};

// What Kadan generates for a cave, and where. Every path is in the cave's folder of the mod's content.
struct Names {
    std::string Key;                    // Cave_<mod>_<id>: the parent scene's name without SD_
    std::string ScenePackage, Scene;
    std::vector<Floor> Floors;
    std::string MenuPackage, MenuTable, MenuRow; // the cave's DT_UICaveInfo row, named after the key
};

inline std::string Object(const std::string& Package) { return Package + "." + Package.substr(Package.rfind('/') + 1); }
inline std::string Two(std::size_t N) { return std::string(1, char('0' + N / 10)) + char('0' + N % 10); }

// The cave's key, Cave_<mod>_<id>. It starts Cave_, so it is no stock cave's (CaveNNN), and joins the mod's ID and
// the cave's, so caves of two mods do not share a scene name. Empty when a floor's scene name would not fit.
inline std::string CaveKey(const std::string& ModId, const std::string& Id) {
    const std::string Key = DandoriStage::JoinKey("Cave_", ModId, Id);
    return 3 + Key.size() + 4 > DandoriStage::kKeyBytes ? std::string() : Key;
}
// A floor's key adds _F and two digits.
inline std::string FloorKey(const std::string& Cave, std::size_t Index) { return Cave + "_F" + Two(Index); }
// The floors' keys from the IDs alone, for a list of destinations: none when Plan refuses the IDs, and no more than
// the floors a cave may have.
inline std::vector<std::string> FloorKeys(const std::string& ModId, const std::string& Id, std::size_t Floors) {
    std::vector<std::string> Keys;
    const std::string Cave = DandoriStage::Id(ModId) && DandoriStage::Id(Id) ? CaveKey(ModId, Id) : std::string();
    for (std::size_t I = 0; !Cave.empty() && I < Floors && I < kMostFloors; ++I) Keys.push_back(FloorKey(Cave, I));
    return Keys;
}

// The names of everything generated for one cave, or a refusal that says what to change.
inline bool Plan(const Input& In, Names& Out, Refusal& E) {
    E = {};
    if (!DandoriStage::Id(In.ModId)) return Fail(E, "cave-mod-id", "Give the mod an ID before adding a cave.");
    if (!DandoriStage::Id(In.Id))
        return Fail(E, "cave-id", "Give the cave a short ID of lowercase letters and digits, with dots, underscores or hyphens inside.");
    const long Units = DandoriStage::Units(In.Name);
    if (Units < 1 || std::size_t(Units) > DandoriStage::kNameUnits)
        return Fail(E, "cave-name", "Give the cave a name of up to 160 characters.");
    if (In.Floors.empty() || In.Floors.size() > kMostFloors)
        return Fail(E, "cave-floors", "Give the cave one to sixteen floors, each a level of its own.");
    std::set<std::string> Worlds;
    for (const std::string& World : In.Floors) {
        if (!Export::PackageName(World)) return Fail(E, "cave-floors", "Choose a saved level for each of the cave's floors.");
        std::string Lower = World;
        for (char& C : Lower) C = DandoriStage::Lower(C);
        if (!Worlds.insert(Lower).second) return Fail(E, "cave-floors", "Give each floor of the cave a level of its own.");
    }
    if (!In.Area.empty() && !DandoriStage::AreaId(In.Area))
        return Fail(E, "cave-area", "Name the area that holds the cave as <mod ID>:<area ID>, or leave it empty for the Rescue Command Post.");
    if (In.Pictures.size() > 3) return Fail(E, "cave-pictures", "Choose up to three pictures for the cave's screen.");
    for (const std::string& Picture : In.Pictures)
        if (!DandoriStage::ObjectPath(Picture)) return Fail(E, "cave-pictures", "Choose a texture for each of the cave's pictures.");

    std::string Plain = In.Id;
    for (char& C : Plain) if (C == '.') C = '_';
    const std::string Here = In.PackageRoot + "/Caves/" + Plain;
    if (!Export::PackageName(In.PackageRoot) || !Export::PackageName(Here))
        return Fail(E, "cave-folder", "The mod's content folder has no usable path.");
    const std::string Key = CaveKey(In.ModId, In.Id);
    if (Key.empty())
        return Fail(E, "cave-key-length", "The mod's ID and the cave's ID are too long together. Use a shorter cave ID.");

    Names N;
    N.Key = Key;
    N.ScenePackage = Here + "/SD_" + Key;
    N.Scene = Object(N.ScenePackage);
    for (std::size_t I = 0; I < In.Floors.size(); ++I) {
        Floor F;
        F.World = In.Floors[I];
        F.Key = FloorKey(Key, I);
        F.ScenePackage = Here + "/SD_" + F.Key;
        F.Scene = Object(F.ScenePackage);
        F.CountsPackage = Here + "/APN_" + F.Key;
        F.Counts = Object(F.CountsPackage);
        F.ListFolder = Here + "/F" + Two(I);
        // Named after the floor's level, as the game's are (APL_Cave003_F00_P): the game names every object it makes
        // from these lists by this name without APL_ and _P, and puts to sleep those not named as the level is. In the
        // floor's own folder, since two floors' levels may share a name.
        F.ListsPackage = F.ListFolder + "/APL_" + DandoriStage::Leaf(F.World);
        F.Lists = Object(F.ListsPackage);
        N.Floors.push_back(std::move(F));
    }
    N.MenuPackage = Here + "/DT_" + Key + "_Menu";
    N.MenuTable = Object(N.MenuPackage);
    N.MenuRow = Key;
    Out = std::move(N);
    return true;
}

// The cave's entry under "new_caves".
inline std::string Entry(const Input& In, const Names& N) {
    using Export::Quote;
    std::string J = "{\"name\":" + Quote(In.Name) + ",\"scene\":" + Quote(N.Scene) + ",\"floors\":[";
    for (std::size_t I = 0; I < N.Floors.size(); ++I)
        J += std::string(I ? "," : "") + "{\"scene\":" + Quote(N.Floors[I].Scene) + ",\"world\":" + Quote(N.Floors[I].World) + "}";
    J += "],\"ui\":{\"table\":" + Quote(N.MenuTable) + ",\"row\":" + Quote(N.MenuRow) + "}";
    if (!In.Area.empty()) J += ",\"area\":" + Quote(In.Area);
    if (!In.Pictures.empty()) {
        J += ",\"pictures\":[";
        for (std::size_t I = 0; I < In.Pictures.size(); ++I) J += (I ? "," : "") + Quote(In.Pictures[I]);
        J += "]";
    }
    return J + "}";
}

// The "new_caves" section of a mod's caves. Two caves may not share an ID or a floor's level, and an area holds at most
// seven caves.
inline bool Section(const std::vector<Input>& Caves, std::string& Json, std::vector<Names>& Planned, Refusal& E) {
    E = {};
    std::string J = "{";
    std::vector<Names> All;
    std::set<std::string> Ids, Worlds;
    std::map<std::string, std::size_t> InArea;
    for (const Input& In : Caves) {
        Names N;
        if (!Plan(In, N, E)) return false;
        if (!Ids.insert(In.Id).second) return Fail(E, "cave-id", "Two caves use the ID " + In.Id + ". Give each its own.");
        for (const Floor& F : N.Floors) {
            std::string Lower = F.World;
            for (char& C : Lower) C = DandoriStage::Lower(C);
            if (!Worlds.insert(Lower).second)
                return Fail(E, "cave-floors", "Two caves use the level " + F.World + ". Give each floor a level of its own.");
        }
        if (!In.Area.empty() && ++InArea[In.Area] > kCavesPerArea)
            return Fail(E, "cave-area", "The area " + In.Area + " holds more than seven caves. The game's list shows seven.");
        J += std::string(All.empty() ? "" : ",") + Export::Quote(In.Id) + ":" + Entry(In, N);
        All.push_back(std::move(N));
    }
    if (All.empty()) return Fail(E, "cave-none", "There is no cave to declare.");
    Json = J + "}";
    Planned = std::move(All);
    return true;
}

}} // namespace P4MapKit::NewCave
