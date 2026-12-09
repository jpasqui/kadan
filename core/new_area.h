#pragma once
// A creator's new area, as Tsuchi's "new_maps" section takes it. From the area's settings this names what Kadan
// generates for its level (built for one number the game has no area of: 5, 7, 8, 9 or 13 to 31) and writes the
// area's manifest entry. Tsuchi's rules are map_well_formed and radar_well_formed in
// tsuchi/framework/game/new_maps.cpp. Tsuchi gives the area its own number when that one is taken and renames
// the files as they load (Area005_P loads as Area013_P).
#include "dandori_stage.h"
#include <cctype>
#include <iterator>

namespace P4MapKit { namespace NewArea {

// The numbers an added area can be built for: the ones the game has no area of.
inline bool FreeNumber(unsigned Area) { return Area == 5 || Area == 7 || Area == 8 || Area == 9 || (Area >= 13 && Area <= 31); }
constexpr std::size_t kNights = 3;
constexpr long kMostTotal = 10000;

template <class T>
struct Maybe {
    bool Set = false;
    T Value{};
};

struct Radar {
    std::string Texture;                      // object path; empty for no radar
    Maybe<double> Size, Angle, Scale;
    Maybe<std::array<double, 2>> Offset;
    Maybe<std::array<double, 4>> Limits;      // left, top, right, bottom
};

// A Night Expedition. Its starting Pikmin and points are a row of the area's own table of nights, which export makes.
struct Night {
    int Difficulty = 0;                       // 0 to 5
    int Points = 0;                           // the row's MaxNightPoint, at least 1
};
// A limit of Tsuchi's for now, not known to be the game's (docs/internals/game-levels.md, Night expeditions): it runs an area with
// nights only at these numbers. One built for another number is given one of them, a fifth such area is refused, and
// so is one whose progress a save keeps under another number. Only what export tells uses this: once Tsuchi lifts the
// limit, take out NightNumber, kNightAreas and the notices that use them.
inline bool NightNumber(unsigned Area) { return Area == 5 || Area == 7 || Area == 8 || Area == 9; }
constexpr std::size_t kNightAreas = 4;
constexpr int kNightCamp = 0;                 // the area's first base, where Tsuchi has every added night start
constexpr int kMostNightPoints = 1000000;
inline std::string NightRow(std::size_t Index) { return "Night" + std::to_string(Index + 1); }
// Which of the day and the night a level's gameplay objects are for, by its name, as the game names its own
// sublevels (Area001_Objects, Area001_Objects_Day, Area001_Objects_Night): both, unless a part of the name says.
enum class Time { Both, Day, Night };
inline Time TimeOf(const std::string& Leaf) {
    std::string Part;
    for (std::size_t I = 0; I <= Leaf.size(); ++I) {
        if (I < Leaf.size() && Leaf[I] != '_') { Part += Leaf[I]; continue; }
        const std::string Word = DandoriStage::Fold(Part);
        if (Word == "night") return Time::Night;
        if (Word == "day") return Time::Day;
        Part.clear();
    }
    return Time::Both;
}

// One of the creator's levels, made for one free area: its world is named for the area (Area005_P), and each of
// its sublevels' names contains the area's (Area005_Ground).
struct Level {
    std::string World;                        // package path
    std::vector<std::string> Sublevels;       // package paths
};

struct Input {
    std::string ModId, Id, Name, PackageRoot;
    std::vector<Level> Builds;                // the area's one level
    std::string Preview;                      // object path of a texture, or empty
    Radar Map;
    std::vector<std::string> Pikmin;          // red, blue, yellow, rock, wing, purple, white, ice, or another mod's type ID
    Maybe<long> Treasures, Castaways, Flarlic;
    bool Explore = true, Olimar = false;
    bool Unlocked = false;                    // Tsuchi's record of the area starts with its first base open
    std::string Message;                      // Collin's line beside the area in Explore before the first visit, UTF-8
    std::vector<Night> Nights;
    std::string CampName;                     // the first camp's name in the night picker, or empty
    std::string NightMessage;                 // Collin's line beside the area in Night Expeditions, UTF-8
    std::string OpensAfter = "Main_02_Kira_Child_01"; // the game's quest row whose end opens the area
};

// One build: the creator's level, and what Kadan generates for it under <mod content>/Areas/<id>/AreaNNN/.
struct Build {
    unsigned Area = 0;
    std::string Number;                       // "005"
    std::string Token;                        // "Area005", the part the world and scene share
    std::string WorldPackage, World;          // the creator's AreaNNN_P
    std::string ScenePackage, Scene;          // SD_AreaNNN
    std::string CountsPackage, Counts;        // APN_AreaNNN_P
    std::string ListsPackage, Lists;          // APL_AreaNNN_P: the level's own list of placement lists, empty
    std::string NightsPackage, Nights;        // DT_AreaNNN_Nights, or empty without nights
    std::string Folder;
};

using DandoriStage::Refusal;
using DandoriStage::Fail;

inline std::string Three(unsigned Area) {
    std::string N = std::to_string(Area);
    while (N.size() < 3) N = "0" + N;
    return N;
}
inline bool Finite(double X) { return X == X && X > -1e300 && X < 1e300; }
// A number as Tsuchi's JSON reader reads it back: shortest round trip.
inline std::string Number(double X) {
    if (X == std::floor(X) && std::fabs(X) < 1e15) return std::to_string(static_cast<long long>(X));
    std::ostringstream Out;
    Out.imbue(std::locale::classic());
    Out << std::setprecision(17) << X;
    std::string Long = Out.str();
    for (int Digits = 1; Digits < 17; ++Digits) {
        std::ostringstream Short;
        Short.imbue(std::locale::classic());
        Short << std::setprecision(Digits) << X;
        if (std::stod(Short.str()) == X) return Short.str();
    }
    return Long;
}

// Collin's message as the Explore and Night panels show it: broken into lines of about 45 characters, as the game's own
// lines are, since the panel does not wrap (Tsuchi session, 2026-11-28).
inline std::string MessageLines(const Input& In) { return DandoriStage::Lines(In.Message, 45); }
inline std::string NightMessageLines(const Input& In) { return DandoriStage::Lines(In.NightMessage, 45); }

// The names of every build, or a refusal that says what to change.
inline bool Plan(const Input& In, std::vector<Build>& Out, Refusal& E) {
    E = {};
    if (!DandoriStage::Id(In.ModId)) return Fail(E, "area-mod-id", "Give the mod an ID before adding an area.");
    if (!DandoriStage::Id(In.Id))
        return Fail(E, "area-id", "Give the area a short ID of lowercase letters and digits, with dots, underscores or hyphens inside.");
    const long Units = DandoriStage::Units(In.Name);
    if (Units < 1 || std::size_t(Units) > DandoriStage::kNameUnits)
        return Fail(E, "area-name", "Give the area a display name of up to 160 characters.");
    std::string Plain = In.Id;
    for (char& C : Plain) if (C == '.') C = '_';
    const std::string Here = In.PackageRoot + "/Areas/" + Plain;
    if (!Export::PackageName(In.PackageRoot) || !Export::PackageName(Here))
        return Fail(E, "area-folder", "The mod's content folder has no usable path.");
    if (In.Builds.size() != 1)
        return Fail(E, "area-builds", "Choose the area's level. An area is one level, built for one number the game has no area of.");
    std::vector<Build> All;
    std::set<unsigned> Seen;
    for (const Level& L : In.Builds) {
        if (!Export::PackageName(L.World))
            return Fail(E, "area-level", "Choose the area's level.");
        if (L.World.compare(0, In.PackageRoot.size() + 1, In.PackageRoot + "/") != 0)
            return Fail(E, "area-level-folder", "Keep the area's level in this mod's content folder.");
        const std::string Leaf = DandoriStage::Leaf(L.World);
        unsigned Area = 0;
        const bool Named = Leaf.size() == 9 && Leaf.compare(0, 4, "Area") == 0 && Leaf.compare(7, 2, "_P") == 0 &&
            std::isdigit(static_cast<unsigned char>(Leaf[4])) && std::isdigit(static_cast<unsigned char>(Leaf[5])) &&
            std::isdigit(static_cast<unsigned char>(Leaf[6]));
        if (Named) Area = unsigned(std::stoul(Leaf.substr(4, 3)));
        if (!Named || !FreeNumber(Area))
            return Fail(E, "area-slot",
                "Name the area's level for a number the game has no area of, 5, 7, 8, 9 or 13 to 31, such as Area005_P. " +
                    Leaf + " is not.");
        if (!Seen.insert(Area).second)
            return Fail(E, "area-slot", "Two of the mod's areas are built for area " + std::to_string(Area) + ".");
        const std::string Token = "Area" + Three(Area);
        for (const std::string& Sublevel : L.Sublevels)
            if (!Export::PackageName(Sublevel) || !DandoriStage::Contains(DandoriStage::Leaf(Sublevel), Token))
                return Fail(E, "area-sublevel-name",
                    "Rename the sublevel " + DandoriStage::Leaf(Sublevel) + " of " + Leaf + " so its name contains " + Token +
                        ", such as " + Token + "_Ground. The game names a build's levels by its area.");
        Build B;
        B.Area = Area;
        B.Number = Three(Area);
        B.Token = "Area" + B.Number;
        B.Folder = Here + "/" + B.Token;
        auto Object = [](const std::string& Package) { return Package + "." + DandoriStage::Leaf(Package); };
        B.WorldPackage = L.World;
        B.World = Object(B.WorldPackage);
        B.ScenePackage = B.Folder + "/SD_" + B.Token;
        B.Scene = Object(B.ScenePackage);
        B.CountsPackage = B.Folder + "/APN_" + B.Token + "_P";
        B.Counts = Object(B.CountsPackage);
        B.ListsPackage = B.Folder + "/APL_" + B.Token + "_P";
        B.Lists = Object(B.ListsPackage);
        if (!In.Nights.empty()) {
            B.NightsPackage = B.Folder + "/DT_" + B.Token + "_Nights";
            B.Nights = Object(B.NightsPackage);
        }
        All.push_back(std::move(B));
    }
    std::sort(All.begin(), All.end(), [](const Build& A, const Build& B) { return A.Area < B.Area; });
    auto ObjectPath = [](const std::string& Path) {
        const auto Dot = Path.rfind('.');
        return Dot != std::string::npos && Dot > Path.rfind('/') && Export::PackageName(Path.substr(0, Dot)) &&
            Export::Plain(Path.substr(Dot + 1));
    };
    if (!In.Preview.empty() && !ObjectPath(In.Preview))
        return Fail(E, "area-preview", "Choose a texture for the area's preview picture.");
    if (!In.Message.empty()) {
        if (!In.Explore)
            return Fail(E, "area-message", "Collin's message shows in Explore. Offer the area in Explore, or leave the message empty.");
        const long Of = DandoriStage::TextUnits(MessageLines(In));
        if (Of < 0 || std::size_t(Of) > DandoriStage::kTextUnits)
            return Fail(E, "area-message", "Give the area a message of up to 600 characters, line breaks included.");
    }
    const Radar& R = In.Map;
    if (!R.Texture.empty()) {
        if (!ObjectPath(R.Texture)) return Fail(E, "area-radar", "Choose a texture for the area's radar.");
        if (R.Size.Set && !(Finite(R.Size.Value) && R.Size.Value > 0 && R.Size.Value <= 1e7))
            return Fail(E, "area-radar-size", "The radar's size is the pictured width in centimeters, above 0.");
        if (R.Angle.Set && !(Finite(R.Angle.Value) && R.Angle.Value >= -360 && R.Angle.Value <= 360))
            return Fail(E, "area-radar-angle", "The radar's angle is from -360 to 360 degrees.");
        if (R.Scale.Set && !(Finite(R.Scale.Value) && R.Scale.Value > 0 && R.Scale.Value <= 100))
            return Fail(E, "area-radar-scale", "The radar's starting zoom is above 0, up to 100.");
        if (R.Offset.Set && !(Finite(R.Offset.Value[0]) && Finite(R.Offset.Value[1])))
            return Fail(E, "area-radar-offset", "The radar's offset is two numbers.");
        if (R.Limits.Set) {
            const auto& L = R.Limits.Value;
            if (!(Finite(L[0]) && Finite(L[1]) && Finite(L[2]) && Finite(L[3]) && L[0] < L[2] && L[3] < L[1]))
                return Fail(E, "area-radar-limits", "The radar's limits are left, top, right and bottom, with left below right and bottom below top.");
        }
    } else if (R.Size.Set || R.Angle.Set || R.Scale.Set || R.Offset.Set || R.Limits.Set)
        return Fail(E, "area-radar", "Choose the radar's texture before its size and position.");
    std::set<std::string> Kinds;
    for (const std::string& Kind : In.Pikmin) {
        const auto Colon = Kind.find(':');
        const bool Right = Colon == std::string::npos ? DandoriStage::Id(Kind)
                                                      : DandoriStage::Id(Kind.substr(0, Colon)) && DandoriStage::Id(Kind.substr(Colon + 1));
        if (!Right || !Kinds.insert(DandoriStage::Fold(Kind)).second)
            return Fail(E, "area-pikmin", "List each type of Pikmin the area shows once, by its ID, such as red or ice.");
    }
    for (const Maybe<long>* Total : {&In.Treasures, &In.Castaways, &In.Flarlic})
        if (Total->Set && (Total->Value < 0 || Total->Value > kMostTotal))
            return Fail(E, "area-totals", "Each of the area's totals is a whole number from 0 to 10000.");
    if (In.Nights.size() > kNights) return Fail(E, "area-nights", "An area offers one to three Night Expeditions.");
    for (const Night& N : In.Nights)
        if (N.Difficulty < 0 || N.Difficulty > 5 || N.Points < 1 || N.Points > kMostNightPoints)
            return Fail(E, "area-night", "Each Night Expedition needs a difficulty from 0 to 5 and from 1 to 1000000 points.");
    if (!In.CampName.empty()) {
        const long Camp = DandoriStage::Units(In.CampName);
        if (In.Nights.empty() || Camp < 1 || std::size_t(Camp) > DandoriStage::kNameUnits)
            return Fail(E, "area-camp", "The camp's name is for Night Expeditions, up to 160 characters.");
    }
    if (!In.NightMessage.empty()) {
        if (In.Nights.empty())
            return Fail(E, "area-night-message", "Night message shows in Night Expeditions. Add a Night Expedition, or leave it empty.");
        const long Of = DandoriStage::TextUnits(NightMessageLines(In));
        if (Of < 0 || std::size_t(Of) > DandoriStage::kTextUnits)
            return Fail(E, "area-night-message", "Give the area a night message of up to 600 characters, line breaks included.");
    }
    if (!In.Explore && !In.Olimar && In.Nights.empty())
        return Fail(E, "area-menus", "Offer the area in at least one expedition menu: daytime Explore, Olimar's or Night.");
    Out = std::move(All);
    return true;
}

// The area's entry under "new_maps".
inline std::string Entry(const Input& In, const std::vector<Build>& Builds) {
    using Export::Quote;
    std::string J = "{\"name\":" + Quote(In.Name);
    if (!Builds.empty())
        J += ",\"world\":" + Quote(Builds[0].WorldPackage) + ",\"scene\":" + Quote(Builds[0].Scene);
    if (!In.Preview.empty()) J += ",\"preview\":" + Quote(In.Preview);
    const Radar& R = In.Map;
    if (!R.Texture.empty()) {
        J += ",\"radar\":{\"texture\":" + Quote(R.Texture);
        if (R.Size.Set) J += ",\"size\":" + Number(R.Size.Value);
        if (R.Offset.Set) J += ",\"offset\":[" + Number(R.Offset.Value[0]) + "," + Number(R.Offset.Value[1]) + "]";
        if (R.Angle.Set) J += ",\"angle\":" + Number(R.Angle.Value);
        if (R.Scale.Set) J += ",\"scale\":" + Number(R.Scale.Value);
        if (R.Limits.Set) {
            J += ",\"limits\":[";
            for (int I = 0; I < 4; ++I) J += std::string(I ? "," : "") + Number(R.Limits.Value[I]);
            J += "]";
        }
        J += "}";
    }
    if (!In.Pikmin.empty()) J += ",\"pikmin\":" + Export::StringList(In.Pikmin);
    if (In.Treasures.Set || In.Castaways.Set || In.Flarlic.Set) {
        J += ",\"totals\":{";
        bool First = true;
        const std::pair<const char*, const Maybe<long>*> Totals[] = {
            {"treasures", &In.Treasures}, {"castaways", &In.Castaways}, {"flarlic", &In.Flarlic}};
        for (const auto& Total : Totals)
            if (Total.second->Set) {
                J += std::string(First ? "" : ",") + Quote(Total.first) + ":" + std::to_string(Total.second->Value);
                First = false;
            }
        J += "}";
    }
    if (!In.Explore) J += ",\"explore\":false";
    if (In.Olimar) J += ",\"olimar\":true";
    if (In.Unlocked) J += ",\"unlocked\":true";
    if (!In.Message.empty()) J += ",\"message\":" + Quote(MessageLines(In));
    if (!In.Nights.empty() && !Builds.empty()) {
        J += ",\"night\":[";
        for (std::size_t I = 0; I < In.Nights.size(); ++I)
            J += std::string(I ? "," : "") + "{\"preset\":" + Quote(Builds[0].Nights) + ",\"row\":" + Quote(NightRow(I)) +
                ",\"difficulty\":" + std::to_string(In.Nights[I].Difficulty) + "}";
        J += "]";
        if (!In.CampName.empty()) J += ",\"camp_name\":" + Quote(In.CampName);
        if (!In.NightMessage.empty()) J += ",\"night_message\":" + Quote(NightMessageLines(In));
    }
    return J + "}";
}

// The quest that opens an area: a row Tsuchi adds to the game's DT_QuestEtc while the mod runs, a copy of the
// game's UnlockArea002 (a quest that waits for another to end, then runs UnlockArea with the area's number), with
// both of its maps held whole: it waits for OpensAfter and opens the area. Where UnlockArea takes the number it
// names the map's ID, and Tsuchi puts in the number it gave the area.
constexpr char kQuestTable[] = "/Game/Carrot4/Core/Quest/DT_QuestEtc.DT_QuestEtc";
constexpr char kQuestFrom[] = "UnlockArea002";

// Whether Name can name one of the game's quest rows: letters, digits and underscores.
inline bool QuestName(const std::string& Name) {
    if (Name.empty() || Name.size() > 128) return false;
    for (char C : Name)
        if (!std::isalnum(static_cast<unsigned char>(C)) && C != '_') return false;
    return true;
}

struct Quest {
    std::string Row;                          // "<mod id>:unlock_<area id>"
    std::string Json;                         // the row's override under the table's object path
};

// The quest that opens the area.
inline bool Quests(const Input& In, std::vector<Quest>& Out, Refusal& E) {
    E = {};
    Out.clear();
    if (!QuestName(In.OpensAfter))
        return Fail(E, "area-opens-after", "Name the game's quest whose end opens the area, such as Main_02_Kira_Child_01.");
    Quest Q;
    Q.Row = In.ModId + ":unlock_" + In.Id;
    if (Q.Row.size() - In.ModId.size() - 1 > DandoriStage::kIdBytes || Q.Row.size() > 95)
        return Fail(E, "area-id-length", "Use a shorter area ID: the quest that opens the area is named after it, and that name is too long.");
    Q.Json = std::string("{\"from\":") + Export::Quote(kQuestFrom) + ",\"JudgeEventNames\":{\"entries\":{" +
        Export::Quote(In.OpensAfter) + ":0}},\"EndEventNames\":{\"entries\":{\"UnlockArea\":" +
        Export::Quote(In.ModId + ":" + In.Id) + "}}}";
    Out.push_back(std::move(Q));
    return true;
}

// The "new_maps" section of a mod's areas. Two areas may not share an ID, or be built for the same number.
inline bool Section(const std::vector<Input>& Areas, std::string& Json, std::vector<std::vector<Build>>& Planned, Refusal& E) {
    E = {};
    std::string J = "{";
    std::vector<std::vector<Build>> All;
    std::set<std::string> Ids;
    for (const Input& In : Areas) {
        std::vector<Build> Builds;
        if (!Plan(In, Builds, E)) return false;
        if (!Ids.insert(In.Id).second) return Fail(E, "area-id-twice", "Two areas use the ID " + In.Id + ". Give each its own.");
        for (const auto& Other : All)
            if (!Other.empty() && !Builds.empty() && Other[0].Area == Builds[0].Area)
                return Fail(E, "area-number-twice", "Two of the mod's areas are built for area " +
                    std::to_string(Builds[0].Area) + ". Build each for a different number.");
        if (All.size()) J += ',';
        J += Export::Quote(In.Id) + ':' + Entry(In, Builds);
        All.push_back(std::move(Builds));
    }
    if (All.empty()) return Fail(E, "area-none", "There is no area to declare.");
    Json = J + '}';
    Planned = std::move(All);
    return true;
}

} } // namespace P4MapKit::NewArea
