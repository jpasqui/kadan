#pragma once
// A creator's Dandori stage, as Tsuchi's "new_stages" section takes it. From the stage's settings this names
// the game assets Kadan generates for it and writes the stage's manifest entry. Tsuchi's rules are in
// tsuchi/framework/game/new_stages.cpp (well_formed, stage_key) and new_maps.cpp (give_stage_scenes).
#include "export_contract.h"
#include <set>

namespace P4MapKit { namespace DandoriStage {

// The area whose story record keeps a hub stage's results. Tsuchi takes only the Rescue Command Post's, whose stage
// records the Explore menu's cave list never shows: records in a story area overflowed that list's seven cave widgets
// and crashed the game (Tsuchi session, 2026-11-27).
inline constexpr const char* kHubArea = "Area500_P";

// The menu the stage joins: the title screen's Dandori Battle, Corgwin's Dandori Battle or Jin's Dandori Challenge.
enum class Menu { TitleBattle, HubBattle, Challenge };

struct Input {
    Menu Kind = Menu::Challenge;
    std::string ModId;       // the mod's ID, as in mod.json
    std::string Id;          // the stage's short ID, the key of its manifest entry
    std::string Name;        // the stage's display name, UTF-8
    std::string PackageRoot; // the mod's content folder, a package path such as /Game/Mods/example_course
    std::string World;       // the stage's persistent level, a package path
    std::vector<std::string> Sublevels; // package paths of the world's sublevels
    int Difficulty = 1;      // hub stages: the menu's difficulty, 1 to 5
    long Bronze = 0, Silver = 0, Gold = 0; // challenges: the score each medal takes, or all 0 for none
    bool Unlocked = false;   // Tsuchi's record of the stage starts won (hub) or unlocked (title battle)
    std::string Description; // battles: the text under the stage's name in the menu, UTF-8, or empty
    std::vector<std::string> Pictures; // one to three textures' object paths for the stage's panel, or none
};

// What Kadan generates for a stage, and where. Every path is in the stage's folder of the mod's content.
struct Names {
    std::string Key;                       // what follows SD_ in the scene's name, such as CaveSP_example_course_riverbank
    std::string ScenePackage, Scene;       // the parent scene: SD_<Key>
    std::string FloorPackage, Floor;       // its first floor: SD_<Key>_F00
    std::string CountsPackage, Counts;     // the floor's placement counts
    std::string ListsPackage, Lists;       // APL_<level>: the level's own list of placement lists, empty as made
    std::string PresetPackage, Preset;     // the table of starting Pikmin, with one row
    std::string PresetRow;
    std::string MenuPackage, MenuTable;    // the menu's table row (UICaveInfoTable); none for a title-screen battle
    std::string MenuRow;
    std::string MedalsPackage, Medals;     // a challenge with medal scores: its medal table (CaveOtakaraCollectRank)
    std::string MedalsRow;                 // the table's one row, named after the stage's level, as the game finds it
};

struct Refusal { std::string Code, Message; };

constexpr std::size_t kIdBytes = 47;        // Tsuchi's longest ID
constexpr std::size_t kKeyBytes = 63;       // Tsuchi keeps a key and its terminator in 64 bytes
constexpr std::size_t kNameUnits = 160;     // UTF-16 units of a display name
constexpr std::size_t kTextUnits = 600;     // UTF-16 units of a menu's message or description, line breaks included
constexpr long kMostScore = 100000;         // the highest medal score Kadan takes; the game's highest is 1800

inline const char* Manifest(Menu Kind) {
    return Kind == Menu::TitleBattle ? "local_battle" : Kind == Menu::HubBattle ? "battle" : "challenge";
}
inline const char* Prefix(Menu Kind) {
    return Kind == Menu::TitleBattle ? "CaveLVS_" : Kind == Menu::HubBattle ? "CaveVS_" : "CaveSP_";
}
// The game's scene that the parent scene inherits from.
inline const char* StockParent(Menu Kind) { return Kind == Menu::TitleBattle ? "SD_CaveLVS" : "SD_Cave"; }

inline char Lower(char C) { return C >= 'A' && C <= 'Z' ? char(C + 32) : C; }
inline std::string Fold(std::string Text) {
    for (char& C : Text) C = Lower(C);
    return Text;
}
inline bool Contains(const std::string& Text, const std::string& Part) {
    if (Part.size() > Text.size()) return false;
    for (std::size_t At = 0; At + Part.size() <= Text.size(); ++At) {
        std::size_t I = 0;
        while (I < Part.size() && Lower(Text[At + I]) == Lower(Part[I])) ++I;
        if (I == Part.size()) return true;
    }
    return false;
}
inline std::string Leaf(const std::string& Package) {
    const auto Slash = Package.rfind('/');
    return Slash == std::string::npos ? Package : Package.substr(Slash + 1);
}
// Tsuchi's mod and stage IDs: 1 to 47 lowercase letters, digits, dots, underscores or hyphens, starting and
// ending with a letter or digit.
inline bool Id(const std::string& Text) {
    auto Plain = [](char C) { return (C >= 'a' && C <= 'z') || (C >= '0' && C <= '9'); };
    if (Text.empty() || Text.size() > kIdBytes || !Plain(Text.front()) || !Plain(Text.back())) return false;
    for (char C : Text) if (!Plain(C) && C != '.' && C != '_' && C != '-') return false;
    return true;
}
// An area as story.travel names it: one of the game's, by its level's name (Area001_P), or a mod's map, by
// its mod's ID and the map's (example.course:course).
inline bool AreaId(const std::string& Text) {
    if (Text.size() == 9 && Text.compare(0, 4, "Area") == 0 && Text.compare(7, 2, "_P") == 0) {
        for (std::size_t At = 4; At < 7; ++At) if (Text[At] < '0' || Text[At] > '9') return false;
        return true;
    }
    const auto Colon = Text.find(':');
    return Colon != std::string::npos && Id(Text.substr(0, Colon)) && Id(Text.substr(Colon + 1));
}
// The UTF-16 units of valid UTF-8 text without control characters, or -1.
inline long Units(const std::string& Text) {
    long Count = 0;
    for (std::size_t At = 0; At < Text.size();) {
        const unsigned char C = Text[At];
        std::size_t More = C < 0x80 ? 0 : (C >> 5) == 6 ? 1 : (C >> 4) == 14 ? 2 : (C >> 3) == 30 ? 3 : 9;
        if (More == 9 || At + More >= Text.size()) return -1;
        unsigned long Point = More == 0 ? C : More == 1 ? C & 31 : More == 2 ? C & 15 : C & 7;
        for (std::size_t I = 1; I <= More; ++I) {
            const unsigned char Next = Text[At + I];
            if ((Next >> 6) != 2) return -1;
            Point = Point << 6 | (Next & 63);
        }
        const unsigned long Least[] = {0, 0x80, 0x800, 0x10000};
        if (Point < Least[More] || Point > 0x10FFFF || (Point >= 0xD800 && Point <= 0xDFFF) || Point < 32 ||
            Point == 127)
            return -1;
        Count += Point >= 0x10000 ? 2 : 1;
        At += More + 1;
    }
    return Count;
}
// The UTF-16 units of text whose lines are broken with '\n' (each break counts one), or -1 as Units gives.
inline long TextUnits(const std::string& Text) {
    long Count = 0;
    for (std::size_t Start = 0;;) {
        const std::size_t End = Text.find('\n', Start);
        const std::string Line = Text.substr(Start, End == std::string::npos ? std::string::npos : End - Start);
        const long Of = Line.empty() ? 0 : Units(Line);
        if (Of < 0) return -1;
        Count += Of;
        if (End == std::string::npos) return Count;
        ++Count;
        Start = End + 1;
    }
}
// Text broken at spaces into lines of at most Width characters, as the game's menu panels need: they do not wrap.
// The creator's own line breaks stay, and a word longer than a line has a line of its own.
inline std::string Lines(const std::string& Text, std::size_t Width) {
    std::string Clean;
    for (std::size_t I = 0; I < Text.size(); ++I)
        if (Text[I] != '\r') Clean += Text[I];
        else if (I + 1 >= Text.size() || Text[I + 1] != '\n') Clean += '\n';
    auto Characters = [](const std::string& Word) {
        std::size_t Count = 0;
        for (unsigned char C : Word) Count += (C >> 6) != 2;
        return Count;
    };
    std::string Out;
    for (std::size_t Start = 0;;) {
        const std::size_t End = Clean.find('\n', Start);
        const std::string Para = Clean.substr(Start, End == std::string::npos ? std::string::npos : End - Start);
        std::string Line;
        std::size_t Length = 0;
        for (std::size_t At = 0; At <= Para.size();) {
            const std::size_t Space = Para.find(' ', At);
            const std::string Word = Para.substr(At, Space == std::string::npos ? std::string::npos : Space - At);
            At = Space == std::string::npos ? Para.size() + 1 : Space + 1;
            if (Word.empty()) continue;
            const std::size_t Of = Characters(Word);
            if (!Length) Line = Word, Length = Of;
            else if (Length + 1 + Of <= Width) Line += ' ' + Word, Length += 1 + Of;
            else Out += Line + '\n', Line = Word, Length = Of;
        }
        Out += Line;
        if (End == std::string::npos) return Out;
        Out += '\n';
        Start = End + 1;
    }
}
// An object path of a package's object, such as /Game/Mods/example_course/UI/T_Course.T_Course.
inline bool ObjectPath(const std::string& Path) {
    const auto Dot = Path.rfind('.');
    return Dot != std::string::npos && Dot > Path.rfind('/') && Export::PackageName(Path.substr(0, Dot)) &&
        Export::Plain(Path.substr(Dot + 1));
}

// The menu's time in seconds from the level's game rule (GameSettings Minutes and Seconds), or -1 when the rule
// gives none: its timer is off, or its minutes are unset (-1, as the game's rule Blueprints have them).
inline long MenuSeconds(double Minutes, double Seconds, bool Disabled) {
    if (Disabled || Minutes < 0) return -1;
    const double All = Minutes * 60 + (Seconds > 0 ? Seconds : 0);
    return All >= 1 && All < 100000 ? long(All + 0.5) : -1;
}

inline bool Fail(Refusal& E, const char* Code, std::string Message) {
    E.Code = Code;
    E.Message = std::move(Message);
    return false;
}

// A key joins its prefix, the mod's ID and the item's own, with a dot or a hyphen as an underscore.
inline std::string JoinKey(const char* Start, const std::string& ModId, const std::string& Own) {
    std::string Key = Start;
    for (const std::string& Part : {ModId, std::string("_"), Own})
        for (char C : Part) Key += (C == '.' || C == '-') ? '_' : C;
    return Key;
}
// The word the game reserves that a stage's key holds after its prefix, or null.
inline const char* ReservedWord(Menu Kind, const std::string& Key) {
    for (const char* Word : {"Transition", "CaveSP", "CaveVS", "CaveLVS"})
        if (Contains(Key.substr(std::string(Prefix(Kind)).size()), Word)) return Word;
    return nullptr;
}
// What a portal's ToLevelName names to lead to the stage: its first floor's key. Empty when Plan refuses the IDs, so
// a list of destinations offers the stages an export takes and no others.
inline std::string PortalKey(Menu Kind, const std::string& ModId, const std::string& StageId) {
    if (!Id(ModId) || !Id(StageId)) return {};
    const std::string Key = JoinKey(Prefix(Kind), ModId, StageId);
    return Key.size() > kKeyBytes || ReservedWord(Kind, Key) ? std::string() : Key + "_F00";
}

// The names of everything generated for one stage, or a refusal that says what to change.
inline bool Plan(const Input& In, Names& Out, Refusal& E) {
    E = {};
    if (!Id(In.ModId))
        return Fail(E, "stage-mod-id", "Give the mod an ID before adding a Dandori stage.");
    if (!Id(In.Id))
        return Fail(E, "stage-id",
            "Give the stage a short ID of lowercase letters and digits, with dots, underscores or hyphens inside.");
    const long Units = DandoriStage::Units(In.Name);
    if (Units < 1 || std::size_t(Units) > kNameUnits)
        return Fail(E, "stage-name", "Give the stage a display name of up to 160 characters.");
    if (!In.Description.empty()) {
        if (In.Kind == Menu::Challenge)
            return Fail(E, "stage-description", "Jin's list shows no description. Leave it empty for a challenge.");
        const long Of = TextUnits(In.Description);
        if (Of < 0 || std::size_t(Of) > kTextUnits)
            return Fail(E, "stage-description", "Give the stage a description of up to 600 characters.");
    }
    if (In.Pictures.size() > 3)
        return Fail(E, "stage-pictures", "Choose up to three pictures for the stage's panel.");
    for (const std::string& Picture : In.Pictures)
        if (!ObjectPath(Picture)) return Fail(E, "stage-pictures", "Choose a texture for each of the stage's pictures.");
    // Each stage's assets go in a folder named after its ID. A package path takes no dot.
    std::string Plain = In.Id;
    for (char& C : Plain) if (C == '.') C = '_';
    const std::string Here = In.PackageRoot + "/Stages/" + Plain;
    if (!Export::PackageName(In.PackageRoot) || !Export::PackageName(Here))
        return Fail(E, "stage-folder", "The mod's content folder has no usable path.");

    // The key joins the mod's ID and the stage's ID, so stages of two mods do not share a scene name.
    const std::string Key = JoinKey(Prefix(In.Kind), In.ModId, In.Id);
    if (Key.size() > kKeyBytes)
        return Fail(E, "stage-key-length",
            "The mod's ID and the stage's ID are too long together. Use a shorter stage ID.");
    if (const char* Word = ReservedWord(In.Kind, Key))
        return Fail(E, "stage-key-reserved",
            std::string("The game reserves \"") + Word +
                "\" in stage names. Choose a mod ID and stage ID that do not contain it.");

    if (!Export::PackageName(In.World))
        return Fail(E, "stage-world", "Choose the stage's level.");
    if (In.World.compare(0, In.PackageRoot.size() + 1, In.PackageRoot + "/") != 0)
        return Fail(E, "stage-world-folder", "Keep the stage's level in this mod's content folder.");
    const std::string World = Leaf(In.World);
    if (World.size() < 3 || World.compare(World.size() - 2, 2, "_P") != 0)
        return Fail(E, "stage-world-name", "Name the stage's level with _P at the end, such as Riverbank_P.");
    const std::string Base = World.substr(0, World.size() - 2);
    std::set<std::string> Seen;
    for (const std::string& Sublevel : In.Sublevels) {
        if (!Export::PackageName(Sublevel))
            return Fail(E, "stage-sublevel", "A sublevel of the stage's level has no usable path.");
        if (!Contains(Leaf(Sublevel), Base))
            return Fail(E, "stage-sublevel-name",
                "Rename the sublevel " + Leaf(Sublevel) + " so its name contains " + Base +
                    ", such as " + Base + "_Player. The game hides a stage's sublevels whose names do not.");
        if (!Seen.insert(Fold(Sublevel)).second)
            return Fail(E, "stage-sublevel", "The stage's level streams the sublevel " + Leaf(Sublevel) + " twice.");
    }

    // The game's stage rows leave the difficulty at 0 and keep it in a row named after the stage's level, so a
    // hub stage's own row needs one.
    if (In.Kind != Menu::TitleBattle && (In.Difficulty < 1 || In.Difficulty > 5))
        return Fail(E, "stage-difficulty", "Give the stage a difficulty from 1 to 5.");
    const bool Medals = In.Bronze || In.Silver || In.Gold;
    if (Medals && In.Kind != Menu::Challenge)
        return Fail(E, "stage-medals-menu", "Only Jin's Dandori Challenges give medals. Set the medal scores to 0.");
    if (Medals && !(In.Bronze > 0 && In.Bronze <= In.Silver && In.Silver <= In.Gold && In.Gold <= kMostScore))
        return Fail(E, "stage-medals",
            "Give each medal a score from 1 to 100000, with bronze at most silver and silver at most gold.");

    Names N;
    N.Key = Key;
    auto Object = [](const std::string& Package) { return Package + "." + Leaf(Package); };
    N.ScenePackage = Here + "/SD_" + Key;
    N.Scene = Object(N.ScenePackage);
    N.FloorPackage = N.ScenePackage + "_F00";
    N.Floor = Object(N.FloorPackage);
    N.CountsPackage = Here + "/APN_" + Key;
    N.Counts = Object(N.CountsPackage);
    // Named after the level, as the game's are (APL_Cave003_F00_P). The game names every object it makes from these
    // lists by this name without APL_ and _P, and puts to sleep those not named as the level is.
    N.ListsPackage = Here + "/APL_" + World;
    N.Lists = Object(N.ListsPackage);
    N.PresetPackage = Here + "/DT_" + Key + "_Pikmin";
    N.Preset = Object(N.PresetPackage);
    N.PresetRow = "Start";
    if (In.Kind != Menu::TitleBattle) {
        N.MenuPackage = Here + "/DT_" + Key + "_Menu";
        N.MenuTable = Object(N.MenuPackage);
        N.MenuRow = Key;
    }
    if (Medals) {
        N.MedalsPackage = Here + "/DT_" + Key + "_Medals";
        N.Medals = Object(N.MedalsPackage);
        N.MedalsRow = World;
    }
    Out = std::move(N);
    return true;
}

// The stage's entry under "new_stages", a JSON object with exactly the members Tsuchi takes for its kind: six for
// a title battle, eight for a hub stage (with "ui" and "area"), then "unlocked", "description" and "pictures" when set.
inline std::string Entry(const Input& In, const Names& N) {
    using Export::Quote;
    std::string J = "{\"kind\":" + Quote(Manifest(In.Kind)) + ",\"name\":" + Quote(In.Name) +
        ",\"scene\":" + Quote(N.Scene) + ",\"floor\":" + Quote(N.Floor) + ",\"world\":" + Quote(In.World) +
        ",\"preset\":{\"table\":" + Quote(N.Preset) + ",\"row\":" + Quote(N.PresetRow) + "}";
    if (In.Kind != Menu::TitleBattle)
        J += ",\"ui\":{\"table\":" + Quote(N.MenuTable) + ",\"row\":" + Quote(N.MenuRow) + "},\"area\":" + Quote(kHubArea);
    if (In.Unlocked) J += ",\"unlocked\":true";
    if (!In.Description.empty()) J += ",\"description\":" + Quote(In.Description);
    if (!In.Pictures.empty()) {
        J += ",\"pictures\":[";
        for (std::size_t I = 0; I < In.Pictures.size(); ++I) J += (I ? "," : "") + Quote(In.Pictures[I]);
        J += "]";
    }
    return J + "}";
}

// The "new_stages" section of a mod's stages. Two stages may not share an ID or a level.
inline bool Section(const std::vector<Input>& Stages, std::string& Json, std::vector<Names>& Planned, Refusal& E) {
    E = {};
    std::string J = "{";
    std::vector<Names> All;
    std::set<std::string> Ids, Worlds;
    for (const Input& In : Stages) {
        Names N;
        if (!Plan(In, N, E)) return false;
        if (!Ids.insert(In.Id).second)
            return Fail(E, "stage-id-twice", "Two Dandori stages use the ID " + In.Id + ". Give each its own.");
        if (!Worlds.insert(Fold(In.World)).second)
            return Fail(E, "stage-world-twice", "Two Dandori stages use the level " + Leaf(In.World) +
                ". Give each stage a level of its own.");
        if (All.size()) J += ',';
        J += Export::Quote(In.Id) + ':' + Entry(In, N);
        All.push_back(std::move(N));
    }
    if (All.empty()) return Fail(E, "stage-none", "There is no Dandori stage to declare.");
    Json = J + '}';
    Planned = std::move(All);
    return true;
}

} } // namespace P4MapKit::DandoriStage
