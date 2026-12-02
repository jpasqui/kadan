#pragma once
// The row a cave screen or a Dandori stage's menu reads, in the game's DT_UICaveInfo (row type UICaveInfoTable),
// written whole from a creator's settings: every field is set here, and none is copied from one of the game's rows.
// What each field holds was read from the game's 96 rows on 1.1.1 (docs/internals/game-data.md).
#include "export_contract.h"
#include <string>
#include <vector>

namespace P4MapKit { namespace CaveInfo {

// The game's Pikmin types in the order of its EPikminColor, which is the order of the row's eight icon flags
// (FeatureIcon01 to 08, GetColorIcon01 to 08) and of the bits of a Pikmin mask.
inline constexpr const char* kPikmin[8] = {"Red", "Blue", "Yellow", "Rock", "Wing", "Purple", "White", "Ice"};

// The game's EUICaveRule members a row of Kadan's takes: a story cave's, a challenge's and a battle's.
enum class Rule { Normal, Challenge, Battle };
inline const char* RuleName(Rule R) { return R == Rule::Challenge ? "Poko" : R == Rule::Battle ? "WaiwaiSeijin" : "Normal"; }

struct Input {
    std::string Row;                 // the row's name: the cave's or the stage's key
    Rule Kind = Rule::Normal;
    unsigned Shown = 0;              // the Pikmin types the screen shows, one bit each in kPikmin's order
    unsigned Found = 0;              // the types the screen marks as found there
    std::vector<unsigned> Suggested; // a stage's suggested Pikmin, which the pick offers, by kPikmin's index
    std::vector<int> Treasures;      // a cave's treasures on each floor, from the top
    std::vector<int> Castaways;      // a cave's castaways on each floor
    bool Dark = false;               // the cave is dark
    int RecommendPikmin = 0;         // a challenge's recommended number of Pikmin, or 0
    int Difficulty = 0;              // a stage's difficulty, 1 to 5, or 0 for a cave
    int Timer = 0;                   // a stage's time in seconds, or 0 for a cave
    int FixedNum = -1;               // the game's own caves have -1; a stage has a number of its own
};

// The type's bit in a Pikmin mask, by its index in kPikmin.
inline unsigned Bit(unsigned Type) { return Type < 8 ? 1u << Type : 0u; }

// The row as UE's data table JSON takes it: an array of one object with every field of UICaveInfoTable.
// The fields Kadan has no setting for are as the game's rows have them where no picture, log book entry or
// spawn mask applies: CaveImageId None (pictures come from the manifest's "pictures"), no Olimar log entry, no
// SpawnPikminColor, no fixed map and no NPC scene key.
inline std::string Row(const Input& In) {
    using Export::Quote;
    auto Flags = [](const char* Name, unsigned Mask) {
        std::string J;
        for (unsigned I = 0; I < 8; ++I)
            J += std::string(",\"") + Name + "0" + char('1' + I) + "\":" + ((Mask >> I & 1) ? "true" : "false");
        return J;
    };
    auto Numbers = [](const std::vector<int>& Values) {
        std::string J = "[";
        for (std::size_t I = 0; I < Values.size(); ++I) J += (I ? "," : "") + std::to_string(Values[I]);
        return J + "]";
    };
    std::string J = "[{\"Name\":" + Quote(In.Row) + ",\"CaveImageId\":\"EUICaveImageId::None\",\"TextureIndex\":0";
    J += Flags("FeatureIcon", In.Shown);
    J += ",\"HeroFeaturePikminColor\":[],\"Otakara\":" + Numbers(In.Treasures) + ",\"SURVIVOR\":" + Numbers(In.Castaways);
    J += std::string(",\"Rule\":\"EUICaveRule::") + RuleName(In.Kind) + "\",\"bUnlock\":true";
    J += ",\"RecommendPikmin\":" + std::to_string(In.RecommendPikmin) + ",\"IsDarkness\":" + (In.Dark ? "true" : "false");
    J += ",\"SpawnPikminColor\":0,\"TargetPikminColor\":[";
    bool First = true;
    for (unsigned Type : In.Suggested)
        if (Type < 8) {
            J += std::string(First ? "" : ",") + "\"EPikminColor::" + kPikmin[Type] + "\"";
            First = false;
        }
    J += "],\"Difiiculity\":" + std::to_string(In.Difficulty) + ",\"Timer\":" + std::to_string(In.Timer);
    J += ",\"bFixedMap\":false,\"FixedNum\":" + std::to_string(In.FixedNum);
    J += Flags("GetColorIcon", In.Found);
    J += ",\"ActiveLogBook\":false,\"ContentsName\":\"\",\"LabelName\":\"\",\"SceneNpcInfoKey\":\"None\",\"VPPRAsset\":\"\"}]";
    return J;
}

}} // namespace P4MapKit::CaveInfo
