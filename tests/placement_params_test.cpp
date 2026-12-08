// Host test of core/placement_params.h. Without arguments: checks that need no game files. With the path
// of a stock listing (tools/navigation/test_placement_params.py writes it): every listed blob whose slot has a
// layout is decoded and written back byte for byte, and what it decodes to is written for comparing.
#include "core/placement_params.h"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
using namespace P4MapKit::Placement;

static int Failures = 0;
#define CHECK(X)                                                         \
    do                                                                   \
    {                                                                    \
        if (!(X))                                                        \
        {                                                                \
            std::cerr << "Failed at " << __LINE__ << ": " << #X << '\n'; \
            ++Failures;                                                  \
        }                                                                \
    }                                                                    \
    while (false)

static std::vector<std::string> Lines(const Blob& B)
{
    std::vector<std::string> Out;
    Flatten(B.Root, "", Out);
    return Out;
}
static Value* Path(Blob& B, const std::string& Name)
{
    return B.Root.Find(Name);
}
static std::vector<std::string> Split(const std::string& Text, char By)
{
    std::vector<std::string> Out;
    std::string One;
    std::istringstream In(Text);
    while (std::getline(In, One, By))
        Out.push_back(One);
    return Out;
}

static void Own()
{
    Context Kochappy;
    Kochappy.ComponentChain = {"KochappyAIComponent", "TekiAIComponent", "ObjectAIComponent", "CarrotAIComponent"};
    Kochappy.ActorChain = {"GActor"};
    // A fresh Teki blob, filled by name, written and read back to the same values.
    Blob Teki;
    CHECK(Fresh(Slot::AIStatic, Kochappy, RowVersion, Teki));
    CHECK(Path(Teki, "KochappyAIParameter.bCloseSetting") != nullptr);
    CHECK(Path(Teki, "TekiAIParameter.DropParameter.bEnableFreezeBothDrop") != nullptr);
    const Type* Items = FieldType(Slot::AIStatic, Kochappy, "TekiAIParameter.DropParameter.DropItemParameter");
    CHECK(Items && Items->Is == Kind::Array && Items->Item);
    if (Items && Items->Item)
    {
        Value Drop = EmptyOf(*Items->Item, RowVersion);
        Drop.Find("UniqueId")->Bits = UINT64_C(0x6B12345600000001);
        Drop.Find("MinNum")->Bits = 2;
        Drop.Find("MaxNum")->Bits = 3;
        Drop.Find("DropRatio")->SetFloat(0.5f);
        Value* Spawn = Drop.Find("SpawnMiniInfo");
        *Spawn->Find("DropActor") = NameFromUtf8("/Game/Carrot4/Placeables/Items/GHoney.GHoney_C");
        Spawn->Find("bSetTerritory")->Bits = 0;
        CHECK(Spawn->Find("Territory") != nullptr); // present but not written while bSetTerritory is clear
        Path(Teki, "TekiAIParameter.DropParameter.DropItemParameter")->Items.push_back(Drop);
        Path(Teki, "TekiAIParameter.DropParameter.DebugUniqueIdList")->Items.push_back(Value());
        Value& Listed = Path(Teki, "TekiAIParameter.DropParameter.DebugUniqueIdList")->Items.back();
        Listed.Is = Kind::U64;
        Listed.Bits = UINT64_C(0x6B12345600000001);
    }
    Path(Teki, "TekiAIParameter.Territory")->Find("Radius")->SetFloat(450.f);
    Path(Teki, "KochappyAIParameter.bCloseSetting")->Bits = 1;
    std::vector<std::uint8_t> Bytes;
    std::string Error;
    CHECK(Encode(Slot::AIStatic, Kochappy, Teki, RowVersion, Bytes, Error));
    Blob Back;
    CHECK(Decode(Slot::AIStatic, Kochappy, Bytes, RowVersion, Back, Error));
    CHECK(Back.Exact());
    // The territory of a drop is not in the stream when it is not set, so it does not come back.
    std::vector<std::string> Want = Lines(Teki), Got = Lines(Back);
    Want.erase(std::remove_if(Want.begin(), Want.end(),
                   [](const std::string& L) { return L.find("SpawnMiniInfo.Territory") != std::string::npos; }),
        Want.end());
    CHECK(Want == Got);
    std::vector<std::uint8_t> Again;
    CHECK(Encode(Slot::AIStatic, Kochappy, Back, RowVersion, Again, Error));
    CHECK(Again == Bytes);
    // An older version leaves gated fields out.
    std::vector<std::uint8_t> Old;
    Blob OldBlob;
    CHECK(Fresh(Slot::AIStatic, Kochappy, UINT64_C(0x20211001a), OldBlob));
    CHECK(Path(OldBlob, "KochappyAIParameter.bCloseSetting") == nullptr);
    CHECK(Encode(Slot::AIStatic, Kochappy, OldBlob, UINT64_C(0x20211001a), Old, Error));
    CHECK(Old.size() < Bytes.size());
    // Truncated bytes are refused, and so is a member left out.
    Blob Cut;
    std::vector<std::uint8_t> Short(Bytes.begin(), Bytes.begin() + 40);
    CHECK(!Decode(Slot::AIStatic, Kochappy, Short, RowVersion, Cut, Error));
    Blob Missing = Teki;
    Missing.Root.Members.pop_back();
    CHECK(!Encode(Slot::AIStatic, Kochappy, Missing, RowVersion, Old, Error));
    // A pot: the escape points follow their count, and a count that differs is refused.
    Context Pot;
    Pot.ComponentChain = {"CrackPotAIComponent", "ObjectAIComponent", "CarrotAIComponent"};
    Blob Crack;
    CHECK(Fresh(Slot::AIStatic, Pot, RowVersion, Crack));
    CHECK(Path(Crack, "CrackPotAIParameter.bHiddenBRMesh") != nullptr &&
        Path(Crack, "GateAIComponent.RareDropParameter") == nullptr);
    Path(Crack, "ObjectAIParameter.EscapePointSerializeNum")->Bits = 1;
    CHECK(!Encode(Slot::AIStatic, Pot, Crack, RowVersion, Bytes, Error));
    Value Point;
    Point.Is = Kind::Vec;
    Point.Words[0] = Value::FloatBits(10.f);
    Path(Crack, "EscapePoints")->Items.push_back(Point);
    CHECK(Encode(Slot::AIStatic, Pot, Crack, RowVersion, Bytes, Error));
    CHECK(Decode(Slot::AIStatic, Pot, Bytes, RowVersion, Back, Error) && Back.Exact() && Lines(Back) == Lines(Crack));
    // A treasure's dynamic blob: the survivor layout is tried when the plain one does not fit exactly.
    Context Treasure;
    Treasure.ComponentChain = {"OtakaraAIComponent", "ObjectAIComponent"};
    Blob Plain, Survivor;
    CHECK(Fresh(Slot::AIDynamic, Treasure, RowVersion, Plain));
    CHECK(Fresh(Slot::AIDynamic, Treasure, RowVersion, Survivor, 1));
    *Path(Survivor, "OtakaraAIComponent.NpcInfoKey") = NameFromUtf8("SV01");
    CHECK(Encode(Slot::AIDynamic, Treasure, Survivor, RowVersion, Bytes, Error));
    CHECK(Decode(Slot::AIDynamic, Treasure, Bytes, RowVersion, Back, Error) && Back.Variant == 1 && Back.Exact());
    CHECK(Encode(Slot::AIDynamic, Treasure, Plain, RowVersion, Bytes, Error));
    CHECK(Decode(Slot::AIDynamic, Treasure, Bytes, RowVersion, Back, Error) && Back.Variant == 0 && Back.Exact());
    // A slot with no layout for the actor.
    Context Npc;
    Npc.ComponentChain = {"NpcAIComponent", "CarrotAIComponent"};
    for (const std::uint64_t V : {UINT64_C(0x202110079), UINT64_C(0x20211007a), UINT64_C(0x202203319),
             UINT64_C(0x20220331a), UINT64_C(0x202207139), UINT64_C(0x20220713a), RowVersion})
    {
        Blob Options;
        CHECK(Fresh(Slot::AIStatic, Npc, V, Options));
        *Path(Options, "NpcInfoKey") = NameFromUtf8("SV03");
        CHECK(bool(Path(Options, "AIParameter.NpcRoleType")) == (V >= UINT64_C(0x20211007a)));
        CHECK(bool(Path(Options, "AIParameter.DirectLookLocation")) == (V >= UINT64_C(0x20220331a)));
        CHECK(bool(Path(Options, "AIParameter.PlayerWarpPointOffset")) == (V >= UINT64_C(0x20220713a)));
        if (V >= UINT64_C(0x20211007a))
        {
            const Type* Infos = FieldType(Slot::AIStatic, Npc, "AIParameter.NpcAIInfos");
            Value Info = EmptyOf(*Infos->Item, V);
            Info.Find("AIType")->Bits = 2;
            Info.Find("ProgressMin")->Bits = 3;
            Info.Find("ProgressMax")->Bits = 9;
            Path(Options, "AIParameter.NpcAIInfos")->Items.push_back(Info);
            const Type* Quests = FieldType(Slot::AIStatic, Npc, "AIParameter.NpcPlaceCheckQuestStatusList");
            Value Quest = EmptyOf(*Quests->Item, V);
            *Quest.Find("CheckQuestName") = NameFromUtf8("QuestOne");
            Quest.Find("CheckQuestStatusType")->Bits = 4;
            *Quest.Find("PlacementTagName") = NameFromUtf8("Base");
            Path(Options, "AIParameter.NpcPlaceCheckQuestStatusList")->Items.push_back(Quest);
            *Path(Options, "TalkParameter.ContentsName") = NameFromUtf8("\xE3\x81\x82Talk");
            Path(Options, "TalkParameter.CheckDist")->SetFloat(250.0f);
            CHECK(!Path(Options, "AIParameter.DefaultNpcAIInfo") &&
                !Path(Options, "AIParameter.WanderParameter.bRandomWander"));
        }
        CHECK(Encode(Slot::AIStatic, Npc, Options, V, Bytes, Error));
        CHECK(Decode(Slot::AIStatic, Npc, Bytes, V, Back, Error) && Back.Exact() && Lines(Options) == Lines(Back));
    }
    Blob NpcState;
    CHECK(Fresh(Slot::AIDynamic, Npc, RowVersion, NpcState));
    Path(NpcState, "AIParameter.bLeafState")->Bits = 1;
    Path(NpcState, "TalkParameter.TodayTalkNum")->Bits = 7;
    CHECK(Encode(Slot::AIDynamic, Npc, NpcState, RowVersion, Bytes, Error) && Bytes.size() == 16);
    CHECK(
        Decode(Slot::AIDynamic, Npc, Bytes, RowVersion, Back, Error) && Back.Exact() && Lines(NpcState) == Lines(Back));
    Context None;
    Blob Nothing;
    CHECK(!Decode(Slot::AIStatic, None, Bytes, RowVersion, Nothing, Error) && Error == "not covered");
    Slot S;
    CHECK(SlotOf("AI", false, S) && S == Slot::AIDynamic);
    CHECK(!SlotOf("Hash", true, S));
    // Names: narrow, wide and empty ones keep their form.
    Value Wide = NameFromUtf8("\xE3\x81\x82x");
    CHECK(Wide.Form == 2 && NameUtf8(Wide) == "\xE3\x81\x82x");
    Value Latin = NameFromUtf8("caf\xC3\xA9");
    CHECK(Latin.Form == 1 && Latin.Text.size() == 4 && NameUtf8(Latin) == "caf\xC3\xA9");
    CHECK(NameFromUtf8("").Form == 0);
    // Soft paths preserve the asset and subobject strings independently, including wide strings.
    Blob Audio;
    CHECK(Fresh(Slot::CakAudioStatic, None, RowVersion, Audio));
    const Type* AudioTables = FieldType(Slot::CakAudioStatic, None, "CakAudioTableComponent.OverrideAudioTables");
    Value Soft = EmptyOf(*AudioTables->Item, RowVersion);
    *Soft.Find("AssetPathName") = NameFromUtf8("/Game/Audio/Table.Table");
    *Soft.Find("SubPathString") = NameFromUtf8("\xE3\x81\x82:Child");
    Path(Audio, "CakAudioTableComponent.OverrideAudioTables")->Items.push_back(Soft);
    CHECK(Encode(Slot::CakAudioStatic, None, Audio, RowVersion, Bytes, Error));
    CHECK(Decode(Slot::CakAudioStatic, None, Bytes, RowVersion, Back, Error) && Back.Exact());
    CHECK(Lines(Audio) == Lines(Back));
    CHECK(Encode(Slot::CakAudioStatic, None, Back, RowVersion, Again, Error) && Again == Bytes);
    for (std::size_t CutAt = 0; CutAt < Bytes.size(); ++CutAt)
    {
        std::vector<std::uint8_t> Truncated(Bytes.begin(), Bytes.begin() + CutAt);
        CHECK(!Decode(Slot::CakAudioStatic, None, Truncated, RowVersion, Back, Error));
    }
    Blob Aff;
    CHECK(Fresh(Slot::AffordanceStatic, None, RowVersion, Aff));
    const Type* Events = FieldType(Slot::AffordanceStatic, None, "AffordanceEvents");
    Value Event = EmptyOf(*Events->Item, RowVersion);
    Event.Find("bOnceEvent")->Bits = 1;
    Event.Find("UpdateRate")->SetFloat(0.25f);
    *Event.Find("DemoPlayParam") = Soft;
    *Event.Find("LookTriggerActorTag") = NameFromUtf8("LookAt");
    Path(Aff, "AffordanceEvents")->Items.push_back(Event);
    Path(Aff, "CarrotAffordanceComponent.bGlobalOnce")->Bits = 1;
    CHECK(Encode(Slot::AffordanceStatic, None, Aff, RowVersion, Bytes, Error));
    CHECK(Decode(Slot::AffordanceStatic, None, Bytes, RowVersion, Back, Error) && Back.Exact() &&
        Lines(Aff) == Lines(Back));
    Value OldEvent = EmptyOf(*Events->Item, UINT64_C(0x202206029));
    CHECK(!OldEvent.Find("DoEventName") && !OldEvent.Find("NonFollowPikminFlags") &&
        !OldEvent.Find("LookTriggerActorTag"));
    // A DemoTrigger prefix round trips unknown component bytes, so decoding options never destroys
    // the collision component transforms the actor reader has not yet imported.
    Blob Demo;
    CHECK(Fresh(Slot::DemoTriggerStatic, None, RowVersion, Demo));
    Demo.Tail = {1, 2, 3, 4};
    *Path(Demo, "DemoPlayParam") = Soft;
    *Path(Demo, "FlagType") = NameFromUtf8("DemoFlag");
    CHECK(Encode(Slot::DemoTriggerStatic, None, Demo, RowVersion, Bytes, Error));
    CHECK(Decode(Slot::DemoTriggerStatic, None, Bytes, RowVersion, Back, Error) && Back.Tail == Demo.Tail);
    CHECK(Encode(Slot::DemoTriggerStatic, None, Back, RowVersion, Again, Error) && Again == Bytes);
    Context Colliders;
    Colliders.ComponentTags = {"DemoBoxColl", "DemoSphereColl", "Other"};
    Blob Shapes;
    CHECK(Fresh(Slot::DemoTriggerStatic, Colliders, RowVersion, Shapes));
    Path(Shapes, "DemoBoxColl")->Find("Rotation")->Words[3] = Value::FloatBits(1.f);
    Path(Shapes, "DemoBoxColl")->Find("BoxExtent")->Words[0] = Value::FloatBits(100.f);
    Path(Shapes, "DemoSphereColl")->Find("SphereRadius")->SetFloat(50.f);
    {
        std::vector<std::string> Got = Lines(Shapes);
        CHECK(std::find(Got.begin(), Got.end(), "DemoBoxColl.Rotation[3]=f:3f800000") != Got.end());
        CHECK(std::find(Got.begin(), Got.end(), "DemoSphereColl.SphereRadius=f:42480000") != Got.end());
    }
    Context OneCollider;
    OneCollider.ComponentTags = {"DemoSphereColl"};
    CHECK(Fresh(Slot::DemoTriggerStatic, OneCollider, RowVersion, Back) && !Path(Back, "DemoBoxColl") &&
        Path(Back, "DemoSphereColl"));
    // What a writer fills without a property: placeholders, run-time defaults, counts and component values.
    {
        Context Pellet;
        Pellet.ComponentChain = {"PelplantAIComponent", "CarrotAIComponent"};
        Context Pot;
        Pot.ComponentChain = {"CrackPotAIComponent", "ObjectAIComponent", "CarrotAIComponent"};
        Field Got;
        CHECK(FieldOf(Slot::AIDynamic, Pellet, "runtime_0x84", Got) && Got.Derived &&
            Got.RuntimeDefault == UINT64_C(0xBF800000));
        CHECK(FieldOf(Slot::AIDynamic, Pellet, "runtime_u8_0x7c", Got) && Got.Derived && Got.RuntimeDefault == 1);
        CHECK(FieldOf(Slot::AIStatic, Pot, "EscapePoints", Got) && Got.Derived && Got.ComponentTag == "EscapePoint");
        CHECK(FieldOf(Slot::AIStatic, Pot, "ObjectAIParameter.EscapePointSerializeNum", Got) && !Got.Derived);
        CHECK(FieldOf(Slot::AIDynamic, Pot, "ObjectAIComponent.bWorkDone", Got) && Got.Derived);
        CHECK(FieldOf(Slot::CakMultiplePositionStatic, None, "CakMultiplePositionComponent.ShapesCount", Got) &&
            !Got.Derived && Got.CountOf == "Shapes");
        CHECK(FieldOf(Slot::AffordanceDynamic, None, "AffordanceEvents.bEnded", Got) && Got.Derived &&
            Got.CountOf == "AffordanceEvents");
        CHECK(FieldOf(Slot::ActorStatic, None, "deprecated_word_1", Got) && Got.Derived);
        CHECK(FieldOf(Slot::DemoTriggerStatic, OneCollider, "DemoSphereColl", Got) && Got.Derived &&
            Got.ComponentTransform);
        CHECK(FieldOf(Slot::ActorStatic, None, "GActor.DemoBindName", Got) && !Got.Derived && Got.CountOf.empty());
        Slot Found = Slot::ActorStatic;
        CHECK(Slots().size() >= 14 && SlotOf("AI", false, Found) && Found == Slot::AIDynamic &&
            !SlotOf("Hash", true, Found));
        CHECK(SlotOf("ActorParameter", false, Found) && Found == Slot::ActorDynamic);
        // The object each blob is read from, and how drops are numbered.
        for (const auto& One : Slots())
        {
            if (One.S == Slot::ActorStatic)
                CHECK(One.OwnerClasses.empty() && One.Chain == 'a');
            if (One.S == Slot::AIStatic)
                CHECK(One.Chain == 'c' && One.OwnerProperty == "CarrotAIComponent" && One.OwnerClasses.size() == 5 &&
                    One.OwnerClasses.back() == "CarrotAIComponent");
            if (One.S == Slot::AffordanceDynamic)
                CHECK(One.OwnerClasses == std::vector<std::string>{"CarrotAffordanceComponent"} &&
                    One.OwnerExcept == "AttackAffordanceComponent");
            if (One.S == Slot::LifeDynamic)
                CHECK(One.Chain == 0 && One.OwnerProperty == "LifeComponent");
        }
        Context Beetle;
        Beetle.ComponentChain = {"KoganeAIComponent", "KoganeBaseAIComponent", "TekiAIComponent", "CarrotAIComponent"};
        CHECK(FieldOf(Slot::AIStatic, Beetle, "TekiAIParameter.DropParameter.DropItemParameter", Got) && Got.Drops &&
            Got.DropKey == "drop" && Got.DropList == "TekiAIParameter.DropParameter.DebugUniqueIdList");
        CHECK(FieldOf(Slot::AIStatic, Beetle, "KoganeBaseAIParameter.DropParameter.ParameterList", Got) && !Got.Drops &&
            Got.Of->Item->Members[0].Drops && Got.Of->Item->Members[0].DropKey == "kogane" &&
            Got.Of->Item->Members[0].DropList == "DebugUniqueIdList");
        CHECK(FieldOf(Slot::AIStatic, Pot, "ObjectAIParameter.DropParameter.DropItemParameter", Got) && Got.Drops &&
            Got.DropKey.empty());
    }
    CHECK(Encode(Slot::DemoTriggerStatic, Colliders, Shapes, RowVersion, Bytes, Error));
    CHECK(Decode(Slot::DemoTriggerStatic, Colliders, Bytes, RowVersion, Back, Error) && Back.Exact() &&
        Lines(Shapes) == Lines(Back));
    CHECK(Encode(Slot::DemoTriggerStatic, Colliders, Back, RowVersion, Again, Error) && Again == Bytes);
    CHECK(Decode(Slot::DemoTriggerStatic, None, Bytes, RowVersion, Back, Error) && Back.Tail.size() == 96);
    // Enemy option tails use their native inheritance and preserve version-specific stream lengths.
    Context Big;
    Big.ComponentChain = {"BigUjinkoAIComponent", "UjinkoBaseAIComponent", "TekiAIComponent"};
    Blob BigOld, BigNew;
    CHECK(Fresh(Slot::AIStatic, Big, UINT64_C(0x20211018b), BigOld));
    CHECK(Path(BigOld, "legacy_caution_bool") && !Path(BigOld, "TekiAIParameter.SearchAreaCaution"));
    CHECK(Fresh(Slot::AIStatic, Big, RowVersion, BigNew));
    CHECK(!Path(BigNew, "legacy_caution_bool") && Path(BigNew, "BigUjinkoAIParameter.SearchTagName"));
    *Path(BigNew, "BigUjinkoAIParameter.SearchTagName") = NameFromUtf8("CautionTarget");
    Path(BigNew, "TekiAIParameter.SearchAreaCaution")->Find("SphereRadius")->SetFloat(250.f);
    CHECK(Encode(Slot::AIStatic, Big, BigNew, RowVersion, Bytes, Error));
    CHECK(Decode(Slot::AIStatic, Big, Bytes, RowVersion, Back, Error) && Back.Exact() && Lines(BigNew) == Lines(Back));
    Context Fut;
    Fut.ComponentChain = {"FutakuchiAIComponent", "TekiAIComponent"};
    Blob FutOld, FutNew;
    CHECK(Fresh(Slot::AIStatic, Fut, UINT64_C(0x202206039), FutOld));
    CHECK(!Path(FutOld, "FutakuchiAIParameter.bDissapearVisibleOff"));
    CHECK(Fresh(Slot::AIStatic, Fut, RowVersion, FutNew));
    Path(FutNew, "FutakuchiAIParameter.SearchAreaAttack")->Find("Angle")->SetFloat(45.f);
    Path(FutNew, "FutakuchiAIParameter.bDissapearVisibleOff")->Bits = 1;
    CHECK(Encode(Slot::AIStatic, Fut, FutNew, RowVersion, Bytes, Error));
    CHECK(Decode(Slot::AIStatic, Fut, Bytes, RowVersion, Back, Error) && Back.Exact() && Lines(FutNew) == Lines(Back));
    Context Hari;
    Hari.ComponentChain = {"HariAIComponent", "TekiAIComponent"};
    for (const std::uint64_t V :
        {UINT64_C(0x20220331a), UINT64_C(0x20220401a), UINT64_C(0x202204199), UINT64_C(0x202208319), RowVersion})
    {
        Blob Options;
        CHECK(Fresh(Slot::AIStatic, Hari, V, Options));
        CHECK(bool(Path(Options, "HariAIParameter.bNoRegenerateNeedle")) == (V > UINT64_C(0x20220331a)));
        CHECK(bool(Path(Options, "HariAIParameter.FixedArtilleryWaitTime")) == (V > UINT64_C(0x20220401a)));
        CHECK(bool(Path(Options, "HariAIParameter.FixedArtilleryShotWaitTime")) == (V > UINT64_C(0x202204199)));
        CHECK(bool(Path(Options, "HariAIParameter.CautionParam.bEnableNotice")) == (V > UINT64_C(0x202208319)));
        Path(Options, "HariAIParameter.EscapeArea")->Find("Angle")->SetFloat(120.f);
        Path(Options, "HariAIParameter.BulletParameter.PredictionCoef")->SetFloat(0.75f);
        CHECK(Encode(Slot::AIStatic, Hari, Options, V, Bytes, Error));
        CHECK(Decode(Slot::AIStatic, Hari, Bytes, V, Back, Error) && Back.Exact() && Lines(Options) == Lines(Back));
        CHECK(Encode(Slot::AIStatic, Hari, Back, V, Again, Error) && Again == Bytes);
    }
    Blob AudioState;
    CHECK(Fresh(Slot::CakSimpleStateStatic, None, RowVersion, AudioState));
    Path(AudioState, "CakSimpleStateComponent.bStartOnBeginPlay")->Bits = 1;
    *Path(AudioState, "CakSimpleStateComponent.AudioKeyOnStart") = NameFromUtf8("AmbientStart");
    *Path(AudioState, "CakSimpleStateComponent.AudioKeyOnStop") = Wide;
    Path(AudioState, "CakSimpleStateComponent.Condition")->Bits = 2;
    CHECK(!Path(AudioState, "CakSimpleStateComponent.bStopEntryAudioKeyOnExit"));
    CHECK(Encode(Slot::CakSimpleStateStatic, None, AudioState, RowVersion, Bytes, Error));
    CHECK(Decode(Slot::CakSimpleStateStatic, None, Bytes, RowVersion, Back, Error) && Back.Exact() &&
        Lines(AudioState) == Lines(Back));
    CHECK(Encode(Slot::CakSimpleStateStatic, None, Back, RowVersion, Again, Error) && Again == Bytes);
    Blob Positions;
    CHECK(Fresh(Slot::CakMultiplePositionStatic, None, RowVersion, Positions));
    const Type* PositionArray = FieldType(
        Slot::CakMultiplePositionStatic, None, "CakMultiplePositionComponent.MultiplePositions");
    Value Position = EmptyOf(*PositionArray->Item, RowVersion);
    Position.Find("Rotation")->Words[3] = Value::FloatBits(1.f);
    Position.Find("Translation")->Words[0] = Value::FloatBits(123.f);
    Position.Find("Scale3D")->Words[0] = Position.Find("Scale3D")->Words[1] = Position.Find("Scale3D")->Words[2] =
        Value::FloatBits(1.f);
    Path(Positions, "CakMultiplePositionComponent.MultiplePositions")->Items.push_back(Position);
    CHECK(Encode(Slot::CakMultiplePositionStatic, None, Positions, RowVersion, Bytes, Error));
    CHECK(Decode(Slot::CakMultiplePositionStatic, None, Bytes, RowVersion, Back, Error) && Back.Exact() &&
        Lines(Positions) == Lines(Back));
    Path(Positions, "CakMultiplePositionComponent.ShapesCount")->Bits = 1;
    Positions.Tail = {4, 0, 0, 0, 's', 'h', 'p', 0};
    CHECK(Encode(Slot::CakMultiplePositionStatic, None, Positions, RowVersion, Bytes, Error));
    CHECK(Decode(Slot::CakMultiplePositionStatic, None, Bytes, RowVersion, Back, Error) && !Back.Exact() &&
        Back.Tail == Positions.Tail);
    CHECK(Encode(Slot::CakMultiplePositionStatic, None, Back, RowVersion, Again, Error) && Again == Bytes);
    Context PodContext;
    PodContext.ComponentChain = {"PodAIComponent", "ObjectAIComponent", "CarrotAIComponent"};
    Blob Pod;
    CHECK(Fresh(Slot::AIStatic, PodContext, RowVersion, Pod));
    CHECK(Pod.Root.Members.size() == 1 && !Path(Pod, "ObjectAIParameter.DropParameter.DropItemParameter"));
    Path(Pod, "PodAIParameter.bHeyWakka")->Bits = 1;
    CHECK(Encode(Slot::AIStatic, PodContext, Pod, RowVersion, Bytes, Error) && Bytes.size() == 4);
    CHECK(Decode(Slot::AIStatic, PodContext, Bytes, RowVersion, Back, Error) && Back.Exact() &&
        Lines(Pod) == Lines(Back));
    Context PhotoContext;
    PhotoContext.ComponentChain = {"OjamaBlockPhotoAIComponent", "CarrotAIComponent"};
    Blob Photo;
    CHECK(Fresh(Slot::AIStatic, PhotoContext, RowVersion, Photo));
    Path(Photo, "OjamaBlockPhotoAIParam.CheckDistance")->Bits = 500;
    CHECK(Encode(Slot::AIStatic, PhotoContext, Photo, RowVersion, Bytes, Error) && Bytes.size() == 20);
    CHECK(Decode(Slot::AIStatic, PhotoContext, Bytes, RowVersion, Back, Error) && Back.Exact() &&
        Lines(Photo) == Lines(Back));
    Context DecoContext;
    DecoContext.ComponentChain = {"DecoSpawnerAIComponent", "CarrotAIComponent"};
    Blob Deco;
    CHECK(Fresh(Slot::AIStatic, DecoContext, RowVersion, Deco));
    Path(Deco, "DecoSpawnerAIParam.SpawnNum")->Bits = 3;
    *Path(Deco, "DecoSpawnerAIParam.DecoIdlingPresetId") = NameFromUtf8("DecoratedPikmin");
    CHECK(
        !Path(Deco, "DecoSpawnerAIParam.PikminDecoLeaves") && !Path(Deco, "DecoSpawnerAIParam.PikminHorizontalWidth"));
    CHECK(Encode(Slot::AIStatic, DecoContext, Deco, RowVersion, Bytes, Error));
    CHECK(Decode(Slot::AIStatic, DecoContext, Bytes, RowVersion, Back, Error) && Back.Exact() &&
        Lines(Deco) == Lines(Back));
    // A Pikmin sprout spawner: its color, leaves and count, a spawn list of the game's drop shape and sniff points.
    Context NoraContext;
    NoraContext.ComponentChain = {"NoraSpawnerAIComponent", "CarrotAIComponent"};
    Blob Nora;
    CHECK(Fresh(Slot::AIStatic, NoraContext, RowVersion, Nora));
    Path(Nora, "NoraSpawnerAIParam.PikminColor")->Bits = 3;
    Path(Nora, "NoraSpawnerAIParam.SpawnHeadLeaves")->Bits = 2;
    Path(Nora, "NoraSpawnerAIParam.SpawnNum")->Bits = 5;
    Path(Nora, "NoraSpawnerAIParam.SpawnRadius")->SetFloat(120.f);
    *Path(Nora, "NoraSpawnerAIParam.NoraIdlingPresetId") = NameFromUtf8("Idle");
    CHECK(Path(Nora, "NoraSpawnerAIParam.AIWaitTime") && Path(Nora, "SniffPointParameter.OptionalPointOffsets"));
    const Type* SpawnList = FieldType(Slot::AIStatic, NoraContext, "NoraSpawnerAIParam.RandomActorSpawnList");
    CHECK(SpawnList && SpawnList->Is == Kind::Array && SpawnList->Item);
    if (SpawnList && SpawnList->Item)
    {
        Value Spawn = EmptyOf(*SpawnList->Item, RowVersion);
        *Spawn.Find("DropActor") = NameFromUtf8("/Game/Carrot4/Placeables/Pikmin/GPikminRed.GPikminRed_C");
        Spawn.Find("bSetTerritory")->Bits = 1;
        Spawn.Find("Territory")->Find("Radius")->SetFloat(50.f);
        Path(Nora, "NoraSpawnerAIParam.RandomActorSpawnList")->Items.push_back(Spawn);
    }
    CHECK(Encode(Slot::AIStatic, NoraContext, Nora, RowVersion, Bytes, Error));
    CHECK(Bytes.size() > 13 && Bytes[0] == 5 && Bytes[12] == 3); // count, two radii, then the color byte
    CHECK(Decode(Slot::AIStatic, NoraContext, Bytes, RowVersion, Back, Error) && Back.Exact() &&
        Lines(Nora) == Lines(Back));
    // Before 0x202111179 the pongashi fields are not in the stream.
    Blob OldNora;
    CHECK(Fresh(Slot::AIStatic, NoraContext, UINT64_C(0x202111179), OldNora) &&
        !Path(OldNora, "NoraSpawnerAIParam.bMabikiPongashi") && !Path(OldNora, "NoraSpawnerAIParam.AIWaitTime"));
    // A gold nugget station: the nuggets it holds are in its dynamic blob, after the build object's fields.
    Context Station;
    Station.ComponentChain = {"PieceStationAIComponent", "BuildObjectAIComponent", "ObjectAIComponent", "CarrotAIComponent"};
    Blob Nuggets;
    CHECK(Fresh(Slot::AIDynamic, Station, RowVersion, Nuggets));
    // The station's run-time word after the count is -1 as the game starts it (the layout's runtime default).
    bool MinusOne = false;
    const auto StationLayouts = Layouts(Slot::AIDynamic, Station);
    for (const Field& F : StationLayouts[0].Fields)
        MinusOne = MinusOne || (F.Name == "runtime_0x10b8" && F.Derived && F.RuntimeDefault == UINT64_C(0xffffffff));
    CHECK(MinusOne);
    Path(Nuggets, "runtime_0x10b8")->Bits = UINT64_C(0xffffffff);
    Path(Nuggets, "PieceStationAIComponent.PieceNum")->Bits = 40;
    CHECK(Encode(Slot::AIDynamic, Station, Nuggets, RowVersion, Bytes, Error));
    CHECK(Bytes.size() >= 12 && Bytes[Bytes.size() - 8] == 40 && Bytes.back() == 0xff);
    CHECK(Decode(Slot::AIDynamic, Station, Bytes, RowVersion, Back, Error) && Back.Exact() &&
        Lines(Nuggets) == Lines(Back));
    for (const std::string Class :
        {"BuildObjectAIComponent", "TateanaAIComponent", "ExcavationAIComponent", "ShijimiAIComponent"})
    {
        Context C;
        C.ComponentChain = {
            Class, Class == "ShijimiAIComponent" ? "TekiAIComponent" : "ObjectAIComponent", "CarrotAIComponent"};
        Blob Options;
        CHECK(Fresh(Slot::AIStatic, C, RowVersion, Options));
        CHECK(Encode(Slot::AIStatic, C, Options, RowVersion, Bytes, Error));
        CHECK(
            Decode(Slot::AIStatic, C, Bytes, RowVersion, Back, Error) && Back.Exact() && Lines(Options) == Lines(Back));
    }
    Context Dig;
    Dig.ComponentChain = {"ExcavationAIComponent", "ObjectAIComponent", "CarrotAIComponent"};
    for (const std::uint64_t V :
        {UINT64_C(0x202110049), UINT64_C(0x20211004a), UINT64_C(0x202210319), UINT64_C(0x20221031a)})
    {
        Blob Options;
        CHECK(Fresh(Slot::AIStatic, Dig, V, Options));
        CHECK(bool(Path(Options, "ExcavationParam.bWorkEndKill")) == (V < UINT64_C(0x20211004a)));
        CHECK(bool(Path(Options, "ExcavationParam.WorkedHeight")) == (V > UINT64_C(0x202210319)));
        Path(Options, "ExcavationParam.BuryEndItemRate")->SetFloat(0.5f);
        CHECK(Encode(Slot::AIStatic, Dig, Options, V, Bytes, Error));
        CHECK(Decode(Slot::AIStatic, Dig, Bytes, V, Back, Error) && Back.Exact() && Lines(Options) == Lines(Back));
    }
    Context Water;
    Water.ComponentChain = {"WaterBoxAIComponent", "ObjectAIComponent", "CarrotAIComponent"};
    for (const std::uint64_t V :
        {UINT64_C(0x202205069), UINT64_C(0x20220506a), UINT64_C(0x202206149), UINT64_C(0x20220614a), RowVersion})
    {
        Blob Options;
        CHECK(Fresh(Slot::AIStatic, Water, V, Options));
        CHECK(bool(Path(Options, "legacy_water_distance_word")) == (V < UINT64_C(0x20220614a)));
        CHECK(bool(Path(Options, "legacy_water_down_word")) == (V < UINT64_C(0x20220506a)));
        *Path(Options, "WaterBoxAIParameter.WaterLevel.WaterBoxSwitchID") = NameFromUtf8("WaterSwitch");
        Path(Options, "WaterBoxAIParameter.WaterLevel.WaterLevelChangeDist")->SetFloat(250.f);
        CHECK(Encode(Slot::AIStatic, Water, Options, V, Bytes, Error));
        CHECK(Decode(Slot::AIStatic, Water, Bytes, V, Back, Error) && Back.Exact() && Lines(Options) == Lines(Back));
    }
    Context Mar;
    Mar.ComponentChain = {"MarAIComponent", "TekiAIComponent", "CarrotAIComponent"};
    for (const std::uint64_t V : {UINT64_C(0x202110019), UINT64_C(0x20211001a), UINT64_C(0x202206289),
             UINT64_C(0x20220628a), UINT64_C(0x202208259), RowVersion})
    {
        Blob Options;
        CHECK(Fresh(Slot::AIStatic, Mar, V, Options));
        CHECK(bool(Path(Options, "MarAIParameter.bWayCheckToTarget")) == (V > UINT64_C(0x202110019)));
        CHECK(bool(Path(Options, "MarAIParameter.WayCheckStartHeightOffset")) == (V > UINT64_C(0x202206289)));
        CHECK(bool(Path(Options, "MarAIParameter.bClose")) == (V > UINT64_C(0x202208259)));
        CHECK(!Path(Options, "MarAIParameter.AppearFallSearchArea")->Find("Angle"));
        Path(Options, "PlacedActor.CarrotMoveComponent.CarrotMoveParameter.FlyHeight")->SetFloat(450.f);
        CHECK(Encode(Slot::AIStatic, Mar, Options, V, Bytes, Error));
        CHECK(Decode(Slot::AIStatic, Mar, Bytes, V, Back, Error) && Back.Exact() && Lines(Options) == Lines(Back));
    }
    Context Beetle;
    Beetle.ComponentChain = {"KoganeAIComponent", "KoganeBaseAIComponent", "TekiAIComponent", "CarrotAIComponent"};
    for (const std::uint64_t V : {UINT64_C(0x202110089), UINT64_C(0x20211012a), UINT64_C(0x202303179), RowVersion})
    {
        Blob Options;
        CHECK(Fresh(Slot::AIStatic, Beetle, V, Options));
        CHECK(bool(Path(Options, "KoganeBaseAIParameter.TurnAngleMin")) == (V > UINT64_C(0x202110089)));
        CHECK(bool(Path(Options, "TekiAIParameter.SearchAreaCaution")) == (V > UINT64_C(0x202110129)));
        const Type* Parameters = FieldType(Slot::AIStatic, Beetle, "KoganeBaseAIParameter.DropParameter.ParameterList");
        Value Parameter = EmptyOf(*Parameters->Item, V);
        CHECK(bool(Parameter.Find("bEnableFreezeBothDrop")) == (V > UINT64_C(0x202303179)));
        const Type* Items = nullptr;
        for (const Field& F : Parameters->Item->Members)
            if (F.Name == "DropItemParameter")
                Items = F.Of;
        CHECK(Items != nullptr);
        Parameter.Find("DropItemParameter")->Items.push_back(EmptyOf(*Items->Item, V));
        Parameter.Find("DropItemParameter")->Items.back().Find("SpawnMiniInfo")->Find("bSetTerritory")->Bits = 1;
        if (V > UINT64_C(0x20220803a))
        {
            SetDropGeneratorNumbers(*Parameter.Find("DropItemParameter"), Parameter.Find("DebugUniqueIdList"),
                {UINT64_C(0x6b123456abcdef01)});
            CHECK(Parameter.Find("DropItemParameter")->Items[0].Find("UniqueId")->Bits == UINT64_C(0x6b123456abcdef01));
            CHECK(Parameter.Find("DebugUniqueIdList")->Items.size() == 1 &&
                Parameter.Find("DebugUniqueIdList")->Items[0].Bits == UINT64_C(0x6b123456abcdef01));
        }
        Path(Options, "KoganeBaseAIParameter.DropParameter.ParameterList")->Items.push_back(Parameter);
        CHECK(Encode(Slot::AIStatic, Beetle, Options, V, Bytes, Error));
        const bool Read = Decode(Slot::AIStatic, Beetle, Bytes, V, Back, Error);
        if (!Read)
            std::cerr << "Kogane decode " << std::hex << V << std::dec << ": " << Error << '\n';
        else if (Lines(Options) != Lines(Back))
        {
            const auto A = Lines(Options), B = Lines(Back);
            for (std::size_t I = 0; I < std::max(A.size(), B.size()); ++I)
                if (I >= A.size() || I >= B.size() || A[I] != B[I])
                {
                    std::cerr << "Kogane field here " << (I < A.size() ? A[I] : "-") << " back "
                              << (I < B.size() ? B[I] : "-") << '\n';
                    break;
                }
        }
        CHECK(Read && Back.Exact() && Lines(Options) == Lines(Back));
    }
    // A fence: its switch, then the sound emitter's place and the nav links. The game writes an escape point only
    // for each component tagged EscapePoint the actor has, so the second layout has the counter and no points.
    Context Fence;
    Fence.ComponentChain = {"FenceFallAIComponent", "ObjectAIComponent", "CarrotAIComponent"};
    CHECK(Layouts(Slot::AIStatic, Fence).size() == 2);
    for (int Variant : {0, 1})
    {
        Blob Options;
        CHECK(Fresh(Slot::AIStatic, Fence, RowVersion, Options, Variant));
        CHECK(bool(Path(Options, "EscapePoints")) == (Variant == 0));
        *Path(Options, "FenceFallAIParameter.SwitchID") = NameFromUtf8("switch00");
        Path(Options, "FenceFallAIParameter.bEnableLockOtakara")->Bits = 1;
        Path(Options, "ObjectAIParameter.EscapePointSerializeNum")->Bits = 2;
        if (Variant == 0)
        {
            Value Point;
            Point.Is = Kind::Vec;
            Point.Words[0] = Value::FloatBits(400.f);
            Path(Options, "EscapePoints")->Items = {Point, Point};
        }
        const Type* Links = FieldType(Slot::AIStatic, Fence, "NavLinkComponent.Links");
        CHECK(Links && Links->Is == Kind::Array && Links->Item);
        if (Links && Links->Item)
        {
            Value Link = EmptyOf(*Links->Item, RowVersion);
            Link.Find("Left")->Words[1] = Value::FloatBits(-60.f);
            Link.Find("Right")->Words[1] = Value::FloatBits(60.f);
            Link.Find("MaxFallDownLength")->SetFloat(1000.f);
            Link.Find("SnapRadius")->SetFloat(15.f);
            Link.Find("SupportsAgentBits")->Bits = 0xffffffff;
            Link.Find("bUseSnapHeight")->Bits = 1;
            Path(Options, "NavLinkComponent.Links")->Items.push_back(Link);
        }
        CHECK(Encode(Slot::AIStatic, Fence, Options, RowVersion, Bytes, Error));
        CHECK(Bytes.size() > 2 && Bytes[Bytes.size() - 2] == 1 && Bytes.back() == 0);
        CHECK(Decode(Slot::AIStatic, Fence, Bytes, RowVersion, Back, Error) && Back.Exact() &&
            Back.Variant == Variant && Lines(Options) == Lines(Back));
    }
    // Before 0x20221124a the sniff points have no priorities: four bytes fewer.
    {
        Blob New, Old;
        std::vector<std::uint8_t> NewBytes, OldBytes;
        CHECK(Fresh(Slot::AIStatic, Fence, UINT64_C(0x20221124a), New) &&
            Fresh(Slot::AIStatic, Fence, UINT64_C(0x202211249), Old));
        CHECK(Encode(Slot::AIStatic, Fence, New, UINT64_C(0x20221124a), NewBytes, Error) &&
            Encode(Slot::AIStatic, Fence, Old, UINT64_C(0x202211249), OldBytes, Error));
        CHECK(NewBytes.size() == OldBytes.size() + 4);
    }
    {
        Blob Fallen;
        CHECK(Fresh(Slot::AIDynamic, Fence, RowVersion, Fallen) && Path(Fallen, "runtime_0x9f9"));
        Path(Fallen, "runtime_0x9f9")->Bits = 1;
        CHECK(Encode(Slot::AIDynamic, Fence, Fallen, RowVersion, Bytes, Error) && Bytes.size() == 16 && Bytes[12] == 1);
        CHECK(Decode(Slot::AIDynamic, Fence, Bytes, RowVersion, Back, Error) && Back.Exact() &&
            Lines(Fallen) == Lines(Back));
    }
    // Gimmicks and camps of the object AI: a blob filled by name reads back to the same values, and each
    // version gate takes its field in or out.
    const auto Same = [&](Slot S, const Context& C, const Blob& In, std::uint64_t V)
    {
        std::vector<std::uint8_t> Out;
        Blob Read;
        std::string Why;
        return Encode(S, C, In, V, Out, Why) && Decode(S, C, Out, V, Read, Why) && Read.Exact() &&
            Read.Variant == In.Variant && Lines(In) == Lines(Read);
    };
    const auto Gated = [&](Slot S, const Context& C, const std::string& Name, std::uint64_t Without,
                           std::uint64_t With)
    {
        Blob Old, New;
        return Fresh(S, C, Without, Old) && Fresh(S, C, With, New) && !Path(Old, Name) && Path(New, Name);
    };
    Context Vent;
    Vent.ComponentChain = {"HibaBaseAIComponent", "ObjectAIComponent", "CarrotAIComponent"};
    {
        Blob Options;
        CHECK(Fresh(Slot::AIStatic, Vent, RowVersion, Options));
        Path(Options, "HibaAIParameter.WaitAddTime")->SetFloat(2.f);
        CHECK(Encode(Slot::AIStatic, Vent, Options, RowVersion, Bytes, Error) && Bytes.size() > 4 &&
            Bytes[Bytes.size() - 1] == 0x40 && Same(Slot::AIStatic, Vent, Options, RowVersion));
    }
    Context Geyser;
    Geyser.ComponentChain = {"GeyserAIComponent", "ObjectAIComponent", "CarrotAIComponent"};
    {
        Blob Options;
        CHECK(Fresh(Slot::AIStatic, Geyser, RowVersion, Options));
        Path(Options, "GeyserAIParameter.bSetCrystal")->Bits = 1;
        Path(Options, "GeyserAIParameter.StopQueenDistXY")->SetFloat(-1.f);
        const Type* Links = FieldType(Slot::AIStatic, Geyser, "NavLinkComponent.Links");
        CHECK(Links && Links->Item);
        if (Links && Links->Item)
            Path(Options, "NavLinkComponent.Links")->Items.push_back(EmptyOf(*Links->Item, RowVersion));
        CHECK(Same(Slot::AIStatic, Geyser, Options, RowVersion));
    }
    Context Belt;
    Belt.ComponentChain = {"ConveyorAAIComponent", "ConveyorBaseAIComponent", "ObjectAIComponent", "CarrotAIComponent"};
    {
        Blob Options;
        CHECK(Fresh(Slot::AIStatic, Belt, RowVersion, Options));
        *Path(Options, "ConveyorBaseAIParameter.SwitchID") = NameFromUtf8("switch00");
        Path(Options, "ConveyorBaseAIParameter.DriveSpeed")->SetFloat(100.f);
        CHECK(Same(Slot::AIStatic, Belt, Options, RowVersion));
    }
    Context NavBelt;
    NavBelt.ComponentChain = {"ConveyorNavAIComponent", "ObjectAIComponent", "CarrotAIComponent"};
    {
        Blob Options;
        CHECK(Fresh(Slot::AIStatic, NavBelt, RowVersion, Options));
        *Path(Options, "ConveyorNavAIParameter.SwitchID") = NameFromUtf8("switch00");
        Path(Options, "NavModifierALocation")->Words[1] = Value::FloatBits(120.f);
        const Type* Place = FieldType(Slot::AIStatic, NavBelt, "NavLinkA");
        CHECK(Place && Place->Is == Kind::Struct);
        if (Place)
            for (const Field& F : Place->Members)
                if (F.Name == "Links" && F.Of->Item)
                {
                    Value End = EmptyOf(*F.Of->Item, RowVersion);
                    End.Find("Direction")->Bits = 1;
                    Path(Options, "NavLinkA")->Find("Links")->Items.push_back(End);
                }
        CHECK(Path(Options, "NavLinkA")->Find("Links")->Items.size() == 1);
        Path(Options, "TriggerBox")->Find("BoxExtent")->Words[0] = Value::FloatBits(25.f);
        CHECK(Same(Slot::AIStatic, NavBelt, Options, RowVersion));
        CHECK(Gated(Slot::AIStatic, NavBelt, "NavModifierALocation", UINT64_C(0x202207299), UINT64_C(0x20220729a)));
        CHECK(Gated(Slot::AIStatic, NavBelt, "TriggerBox", UINT64_C(0x202210189), UINT64_C(0x20221018a)));
    }
    Context Jelly;
    Jelly.ComponentChain = {"CrushJellyAIComponent", "ObjectAIComponent", "CarrotAIComponent"};
    {
        Blob Options;
        CHECK(Fresh(Slot::AIStatic, Jelly, RowVersion, Options) && !Path(Options, "legacy_word"));
        Path(Options, "CrushJellyAIParameter.bFreezeStart")->Bits = 1;
        Value Cid = NameFromUtf8("BRANCH");
        Cid.Is = Kind::Name;
        Path(Options, "CrushJellyAIParameter.SearchCIDList")->Items.push_back(Cid);
        CHECK(Same(Slot::AIStatic, Jelly, Options, RowVersion));
        CHECK(Gated(Slot::AIStatic, Jelly, "CrushJellyAIParameter.SearchCIDList", UINT64_C(0x202208039),
            UINT64_C(0x20220803a)));
        Blob Old;
        CHECK(Fresh(Slot::AIStatic, Jelly, UINT64_C(0x202201319), Old) && Path(Old, "legacy_word"));
    }
    Context Camp;
    Camp.ComponentChain = {"AreaBaseCampComponent", "ObjectAIComponent", "CarrotAIComponent"};
    {
        Blob Options;
        CHECK(Fresh(Slot::AIStatic, Camp, RowVersion, Options));
        Path(Options, "AreaBaseCampComponent.BaseCampId")->Bits = 3;
        Path(Options, "AreaBaseCampParameter.SafeAreaBound.Radius")->SetFloat(150.f);
        Path(Options, "AreaBaseCampParameter.ForceFloweringRadius")->SetFloat(1000.f);
        Value Cid = NameFromUtf8("ElecMushi");
        Cid.Is = Kind::Name;
        Path(Options, "AreaBaseCampParameter.CIDList")->Items.push_back(Cid);
        CHECK(Same(Slot::AIStatic, Camp, Options, RowVersion));
        CHECK(Gated(Slot::AIStatic, Camp, "AreaBaseCampParameter.GuruguruDist", UINT64_C(0x202207069),
            UINT64_C(0x20220706a)));
        Blob State;
        CHECK(Fresh(Slot::AIDynamic, Camp, RowVersion, State) && !Path(State, "legacy_base_camp_id") &&
            !Path(State, "legacy_guruguru"));
        Path(State, "AreaBaseCampComponent.CampState")->Bits = 4;
        CHECK(Encode(Slot::AIDynamic, Camp, State, RowVersion, Bytes, Error) && Bytes.size() == 17 && Bytes[12] == 4);
        CHECK(Same(Slot::AIDynamic, Camp, State, RowVersion));
        // Between 0x20220628b and 0x202207369 the dynamic blob also has the circling distance.
        for (const std::uint64_t V : {UINT64_C(0x20220628a), UINT64_C(0x20220628b), UINT64_C(0x202207369),
                 UINT64_C(0x20220736a)})
        {
            Blob Window;
            CHECK(Fresh(Slot::AIDynamic, Camp, V, Window));
            CHECK(Encode(Slot::AIDynamic, Camp, Window, V, Bytes, Error));
            const bool Has = V > UINT64_C(0x20220628a) && V < UINT64_C(0x20220736a);
            CHECK(Bytes.size() == (V < UINT64_C(0x20220629b) ? 20u : 17u) + (Has ? 4u : 0u));
        }
    }
    Context Switch;
    Switch.ComponentChain = {
        "TwinSwitchAIComponent", "SwitchBaseAIComponent", "ObjectAIComponent", "CarrotAIComponent"};
    {
        Blob Options;
        CHECK(Fresh(Slot::AIStatic, Switch, RowVersion, Options));
        *Path(Options, "SwitchBaseAIParameter.SwitchID") = NameFromUtf8("switch01");
        CHECK(Same(Slot::AIStatic, Switch, Options, RowVersion));
    }
    Context Door;
    Door.ComponentChain = {"TriggerDoorAIComponent", "ObjectAIComponent", "CarrotAIComponent"};
    {
        Blob Options;
        CHECK(Fresh(Slot::AIStatic, Door, RowVersion, Options));
        *Path(Options, "TriggerDoorAIParameter.SwitchID") = NameFromUtf8("switch00");
        Path(Options, "TriggerDoorAIParameter.OpenWaitTime")->SetFloat(1.5f);
        Path(Options, "TriggerDoorAIParameter.bEnableAirWall")->Bits = 1;
        Path(Options, "SearchBox")->Find("Scale3D")->Words[2] = Value::FloatBits(1.f);
        CHECK(Same(Slot::AIStatic, Door, Options, RowVersion));
        CHECK(Gated(Slot::AIStatic, Door, "TriggerDoorAIParameter.CompleteUIType", UINT64_C(0x20230116a),
            UINT64_C(0x20230116b)));
        CHECK(Gated(Slot::AIStatic, Door, "TriggerDoorAIParameter.bNoCollisionAirWall", UINT64_C(0x202301239),
            UINT64_C(0x20230123a)));
        Blob Open;
        CHECK(Fresh(Slot::AIDynamic, Door, RowVersion, Open));
        Path(Open, "TriggerDoorAIParameter.bIsAlreadyOpen")->Bits = 1;
        CHECK(Same(Slot::AIDynamic, Door, Open, RowVersion));
    }
    Context Valve;
    Valve.ComponentChain = {"ValveAIComponent", "BuildObjectAIComponent", "ObjectAIComponent", "CarrotAIComponent"};
    {
        Blob Options;
        CHECK(Fresh(Slot::AIStatic, Valve, RowVersion, Options));
        *Path(Options, "ValveAIParam.ValveID") = NameFromUtf8("valve00");
        Path(Options, "ValveAIParam.DemoID")->Bits = 2;
        CHECK(Same(Slot::AIStatic, Valve, Options, RowVersion));
        CHECK(Gated(Slot::AIStatic, Valve, "ValveAIParam.DemoID", UINT64_C(0x20211223a), UINT64_C(0x20211223b)));
        Blob Turned;
        CHECK(Fresh(Slot::AIDynamic, Valve, RowVersion, Turned));
        Path(Turned, "ValveAIParam.WorkType")->Bits = 1;
        CHECK(Same(Slot::AIDynamic, Valve, Turned, RowVersion));
    }
    Context Happy;
    Happy.ComponentChain = {"HappyDoorAIComponent", "ObjectAIComponent", "CarrotAIComponent"};
    {
        Blob Options;
        CHECK(Fresh(Slot::AIStatic, Happy, RowVersion, Options));
        *Path(Options, "HappyDoorAIParameter.HappyDoorID") = NameFromUtf8("door00");
        CHECK(Same(Slot::AIStatic, Happy, Options, RowVersion));
    }
    // A dirt mound: its component's dynamic blob takes the save-slot values after the object's, and its actor
    // writes its height offset, color and shadow (static) and its warpers and height map (dynamic).
    Context Mound;
    Mound.ActorChain = {"ExcavationActor", "GActor"};
    Mound.ComponentChain = {"ExcavationAIComponent", "ObjectAIComponent", "CarrotAIComponent"};
    for (const std::uint64_t V : {UINT64_C(0x202110049), UINT64_C(0x20211004a), UINT64_C(0x202208029),
             UINT64_C(0x20220802a), UINT64_C(0x202208169), RowVersion})
    {
        Blob Saved;
        CHECK(Fresh(Slot::AIDynamic, Mound, V, Saved));
        CHECK(bool(Path(Saved, "ExcavationParam.bWorkEndKill")) == (V > UINT64_C(0x202110049)));
        CHECK(bool(Path(Saved, "runtime_name_0x80")) == (V > UINT64_C(0x202208029)));
        CHECK(bool(Path(Saved, "runtime_bool_0x88")) == (V > UINT64_C(0x202208169)));
        Path(Saved, "ExcavationParam.SaveSlotInterval")->SetFloat(2.5f);
        Path(Saved, "ExcavationParam.SaveLaunchVelZ")->SetFloat(3.f);
        CHECK(Encode(Slot::AIDynamic, Mound, Saved, V, Bytes, Error));
        CHECK(Decode(Slot::AIDynamic, Mound, Bytes, V, Back, Error) && Back.Exact() && Lines(Saved) == Lines(Back));
    }
    for (const std::uint64_t V : {UINT64_C(0x202111259), UINT64_C(0x20211125a), UINT64_C(0x202207059), RowVersion})
    {
        Blob Look;
        CHECK(Fresh(Slot::ActorStatic, Mound, V, Look));
        CHECK(bool(Path(Look, "ExcavationActor.HeightOffset")) == (V > UINT64_C(0x202111259)));
        CHECK(bool(Path(Look, "drawer_terrain_material")) == (V > UINT64_C(0x202207059)));
        Path(Look, "ExcavationActor.EffectColor")->Find("A")->SetFloat(1.f);
        Path(Look, "ExcavationActor.bCastDynamicShadow")->Bits = 1;
        CHECK(Encode(Slot::ActorStatic, Mound, Look, V, Bytes, Error));
        CHECK(Decode(Slot::ActorStatic, Mound, Bytes, V, Back, Error) && Back.Exact() && Lines(Look) == Lines(Back));
    }
    bool TerrainTag = false;
    const auto MoundLayouts = Layouts(Slot::ActorStatic, Mound);
    for (const Field& F : MoundLayouts[0].Fields)
        TerrainTag = TerrainTag || (F.Name == "drawer_terrain_tag" && F.Derived && F.RuntimeDefault == 0x80400002);
    CHECK(TerrainTag);
    Blob Dug;
    CHECK(Fresh(Slot::ActorDynamic, Mound, RowVersion, Dug));
    Path(Dug, "ExcavationActor.WarperCount")->Bits = 16;
    const Type* Warpers = FieldType(Slot::ActorDynamic, Mound, "ExcavationActor.InitialWarpers");
    CHECK(Warpers && Warpers->Is == Kind::Array && Warpers->Item);
    if (Warpers && Warpers->Item)
    {
        Value Warper = EmptyOf(*Warpers->Item, RowVersion);
        Warper.Find("Radius")->SetFloat(100.f);
        Warper.Find("Offset")->Find("Y")->SetFloat(-20.f);
        *Warper.Find("LinerShape") = NameFromUtf8("None");
        Path(Dug, "ExcavationActor.InitialWarpers")->Items.push_back(Warper);
    }
    *Path(Dug, "PlacedActor.HMC.Material") = NameFromUtf8("/Game/Soil.Soil");
    Path(Dug, "PlacedActor.HMC.GridStep")->Find("X")->Bits = 18;
    CHECK(Encode(Slot::ActorDynamic, Mound, Dug, RowVersion, Bytes, Error));
    CHECK(Bytes.size() > 8 && Bytes[0] == 16 && Bytes[4] == 1); // the warper count, then one warper
    CHECK(Decode(Slot::ActorDynamic, Mound, Bytes, RowVersion, Back, Error) && Back.Exact() && Lines(Dug) == Lines(Back));
    // An actor without a dynamic part has no layout for that blob.
    Context Bare;
    Bare.ActorChain = {"GActor"};
    CHECK(Layouts(Slot::ActorDynamic, Bare).empty());
    // Creatures whose AI components add their own fields after the enemy's: each one written and read back, and
    // each part's version gate.
    struct Creature
    {
        std::vector<std::string> Chain;
        Slot S;
        std::string Gated; // a field only above Above
        std::uint64_t Above;
        std::string Set; // a float field to set
    };
    const std::vector<Creature> Creatures = {
        {{"TamagoMushiAIComponent", "TekiAIComponent", "CarrotAIComponent"}, Slot::AIStatic,
            "TamagoMushiAIParameter.bMultiTarget", UINT64_C(0x202203189), "TamagoMushiAIParameter.SearchObjectRadius"},
        {{"KingChappyAIComponent", "KingChappyBaseAIComponent", "TekiAIComponent", "CarrotAIComponent"}, Slot::AIStatic,
            "KingChappyBaseAIParameter.AttackParameter.bTangueCollisionOnlyWall", UINT64_C(0x202211049),
            "KingChappyBaseAIParameter.AttackParameter.TangueColiisionScopeRatio"},
        {{"KingChappyAIComponent", "KingChappyBaseAIComponent", "TekiAIComponent", "CarrotAIComponent"}, Slot::AIDynamic,
            "KingChappyBaseAIComponent.bAppear", UINT64_C(0x202207049), ""},
        {{"KumaChappyAIComponent", "ChappyBaseAIComponent", "TekiAIComponent", "CarrotAIComponent"}, Slot::AIStatic,
            "KumaChappyAIParameter.GiveupDistance", UINT64_C(0x202203049), "KumaChappyAIParameter.GiveupDistance"},
        {{"KumaKochappyAIComponent", "FollowKochappyBaseAIComponent", "TekiAIComponent", "CarrotAIComponent"},
            Slot::AIStatic, "", 0, ""},
        {{"NightKochappyAIComponent", "FollowKochappyBaseAIComponent", "TekiAIComponent", "CarrotAIComponent"},
            Slot::AIStatic, "TekiAIParameter.SearchAreaCaution", UINT64_C(0x20221215c), ""},
        {{"KurageAIComponent", "TekiAIComponent", "CarrotAIComponent"}, Slot::AIStatic, "owner_component_bool_0x238",
            UINT64_C(0x202203049), "KurageAIParameter.EatOnBirthRange"},
        {{"KurageAIComponent", "TekiAIComponent", "CarrotAIComponent"}, Slot::AIDynamic, "runtime_bool_0x1098",
            UINT64_C(0x202210279), ""},
        {{"TobinkoAIComponent", "TekiAIComponent", "CarrotAIComponent"}, Slot::AIStatic, "", 0, ""},
        {{"FrogAIComponent", "TekiAIComponent", "CarrotAIComponent"}, Slot::AIStatic,
            "FrogAIParameter.bNoSearchOuterTerritory", UINT64_C(0x202201149), ""},
        {{"KanitamaAIComponent", "TekiAIComponent", "CarrotAIComponent"}, Slot::AIStatic, "", 0, ""},
        {{"KanitamaAIComponent", "TekiAIComponent", "CarrotAIComponent"}, Slot::AIDynamic,
            "CrystalComponent.CrystalParameters", UINT64_C(0x202207079), ""},
        {{"QueenAIComponent", "TekiAIComponent", "CarrotAIComponent"}, Slot::AIStatic, "", 0,
            "QueenAIParameter.FlickDistXY"},
        {{"RusherAIComponent", "TekiAIComponent", "CarrotAIComponent"}, Slot::AIStatic, "", 0,
            "RusherAIParameter.Rush.DistMax"},
        {{"KurioneAIComponent", "TekiAIComponent", "CarrotAIComponent"}, Slot::AIStatic,
            "KurioneAIParameter.bFixedHeight", UINT64_C(0x20211227a), ""},
        {{"KurioneAIComponent", "TekiAIComponent", "CarrotAIComponent"}, Slot::AIStatic,
            "KurioneAIParameter.bDropHotExtractOnly", UINT64_C(0x202204289), ""},
        {{"MitsuMochiAIComponent", "TekiAIComponent", "CarrotAIComponent"}, Slot::AIDynamic, "runtime_bool_0x13a8",
            UINT64_C(0x20220623a), ""},
        {{"KoganeAIComponent", "KoganeBaseAIComponent", "TekiAIComponent", "CarrotAIComponent"}, Slot::AIDynamic,
            "runtime_0x70", UINT64_C(0x202203249), ""},
        {{"HikariKinokoAIComponent", "ObjectAIComponent", "CarrotAIComponent"}, Slot::AIDynamic,
            "HikariKinokoAIParameter.bLightUp", UINT64_C(0x202206299), ""},
    };
    for (const Creature& One : Creatures)
    {
        Context C;
        C.ComponentChain = One.Chain;
        for (const std::uint64_t V : {One.Above, One.Above + 1, RowVersion})
        {
            if (!V)
                continue;
            Blob Options;
            CHECK(Fresh(One.S, C, V, Options));
            if (!One.Gated.empty())
                CHECK(bool(Path(Options, One.Gated)) == (V > One.Above));
            if (!One.Set.empty() && Path(Options, One.Set))
                Path(Options, One.Set)->SetFloat(250.f);
            CHECK(Encode(One.S, C, Options, V, Bytes, Error));
            CHECK(Decode(One.S, C, Bytes, V, Back, Error) && Back.Exact() && Lines(Options) == Lines(Back));
        }
    }
    {
        Context C;
        C.ComponentChain = {"KumaKochappyAIComponent", "FollowKochappyBaseAIComponent", "TekiAIComponent", "CarrotAIComponent"};
        Blob Leader;
        CHECK(Fresh(Slot::AIStatic, C, RowVersion, Leader));
        *Path(Leader, "FollowKochappyBaseAIParameter.LeaderParam.SearchTagName") = NameFromUtf8("RootPoint");
        Path(Leader, "FollowKochappyBaseAIParameter.LeaderParam.MaxChildNum")->Bits = 4;
        Path(Leader, "FollowKochappyBaseAIComponent.bLeader")->Bits = 1;
        CHECK(Encode(Slot::AIStatic, C, Leader, RowVersion, Bytes, Error));
        // The leader's tag name, its child count and the leader flag end the blob.
        CHECK(Bytes.size() > 22 && Bytes[Bytes.size() - 8] == 4 && Bytes[Bytes.size() - 4] == 1);
        CHECK(Decode(Slot::AIStatic, C, Bytes, RowVersion, Back, Error) && Back.Exact() && Lines(Leader) == Lines(Back));
    }
    // A Mamuta's young (MiniMochi) writes only its territory, and before 0x20210927c also whether it came from an egg.
    {
        Context C;
        C.ComponentChain = {"MiniMochiAIComponent", "TekiAIComponent", "CarrotAIComponent"};
        for (const std::uint64_t V : {UINT64_C(0x20210927b), UINT64_C(0x20210927c), RowVersion})
        {
            Blob Young;
            CHECK(Fresh(Slot::AIStatic, C, V, Young));
            CHECK(bool(Path(Young, "MiniMochiAIParameter.bSpawnFromEgg")) == (V < UINT64_C(0x20210927c)));
            CHECK(!Path(Young, "TekiAIParameter.DropParameter.DropItemParameter"));
            Path(Young, "TekiAIParameter.Territory")->Find("Radius")->SetFloat(180.f);
            CHECK(Encode(Slot::AIStatic, C, Young, V, Bytes, Error));
            CHECK(Bytes.size() == (V < UINT64_C(0x20210927c) ? 24u : 20u));
            CHECK(Decode(Slot::AIStatic, C, Bytes, V, Back, Error) && Back.Exact() && Lines(Young) == Lines(Back));
        }
    }
    // A route spline: its spline's points, its areas and jump keys, then the actor's tags, after the actor's fields.
    {
        Context C;
        C.ActorChain = {"RouteSplineActor", "GActor"};
        Blob Route;
        CHECK(Fresh(Slot::ActorStatic, C, RowVersion, Route));
        const Type* Points = FieldType(Slot::ActorStatic, C, "spline_points");
        CHECK(Points && Points->Is == Kind::Array && Points->Item);
        if (Points && Points->Item)
            for (int I = 0; I < 2; ++I)
            {
                Value Point = EmptyOf(*Points->Item, RowVersion);
                Point.Find("InputKey")->SetFloat(float(I));
                Point.Find("Type")->Bits = 4;
                Path(Route, "spline_points")->Items.push_back(Point);
            }
        Value Tag;
        Tag.Is = Kind::Name;
        Tag = NameFromUtf8("RootPoint");
        Path(Route, "Actor.Tags")->Items.push_back(Tag);
        CHECK(Encode(Slot::ActorStatic, C, Route, RowVersion, Bytes, Error));
        CHECK(Decode(Slot::ActorStatic, C, Bytes, RowVersion, Back, Error) && Back.Exact() && Lines(Route) == Lines(Back));
        CHECK(Back.Root.Find("spline_points") && Back.Root.Find("spline_points")->Items.size() == 2);
    }
    // Placement numbers: Kadan's range, the same on every run, and different for every name.
    const std::uint32_t List = ListWord("example.cave", "/Game/Maps/Cave000_F00_P");
    CHECK(List == ListWord("example.cave", "/game/maps/cave000_f00_p") &&
        List != ListWord("example.other", "/Game/Maps/Cave000_F00_P"));
    CHECK((List >> 24) == 0x6B);
    std::vector<std::string> Names;
    for (int I = 0; I < 2000; ++I)
        Names.push_back("Actor_" + std::to_string(I));
    auto Ids = Numbers(List, Names);
    CHECK(Ids.size() == Names.size());
    auto Sorted = Ids;
    std::sort(Sorted.begin(), Sorted.end());
    CHECK(std::adjacent_find(Sorted.begin(), Sorted.end()) == Sorted.end());
    CHECK(Numbers(List, Names) == Ids);
    for (auto Id : Ids)
        CHECK(!GameRange(Id) && Id != 0 && Id != ~UINT64_C(0));
    auto Taken = Numbers(List, {"Actor_7"}, {Ids[7]});
    CHECK(Taken.size() == 1 && Taken[0] != Ids[7]);
}

// Gimmicks of the object AI component family: each layout written from authored values and read back, with a gate.
static Context ObjectChain(std::vector<std::string> Own, const char* Base = "ObjectAIComponent")
{
    Context C;
    C.ComponentChain = std::move(Own);
    C.ComponentChain.push_back(Base);
    C.ComponentChain.push_back("CarrotAIComponent");
    return C;
}
static bool RoundTrip(Slot S, const Context& C, const Blob& In, std::uint64_t V, std::vector<std::uint8_t>& Bytes)
{
    std::string Error;
    Blob Back;
    return Encode(S, C, In, V, Bytes, Error) && Decode(S, C, Bytes, V, Back, Error) && Back.Exact() &&
        Back.Variant == In.Variant && Lines(In) == Lines(Back);
}
static Value Vector(float X, float Y, float Z)
{
    Value V;
    V.Is = Kind::Vec;
    V.Words[0] = Value::FloatBits(X);
    V.Words[1] = Value::FloatBits(Y);
    V.Words[2] = Value::FloatBits(Z);
    return V;
}
static void Gimmicks()
{
    std::vector<std::uint8_t> Bytes, Base;
    // An air wall that opens for actors it searches by CID and tags; the tags and their rule from 0x20221020a.
    const Context Wall = ObjectChain({"AirWallAIComponent"});
    for (const std::uint64_t V : {UINT64_C(0x202210209), RowVersion})
    {
        Blob B;
        CHECK(Fresh(Slot::AIStatic, Wall, V, B));
        *Path(B, "AirWallAIComponent.SearchCID") = NameFromUtf8("Or");
        Path(B, "AirWallAIComponent.SearchRadius")->SetFloat(100.f);
        CHECK(bool(Path(B, "AirWallAIComponent.SearchTagList")) == (V > UINT64_C(0x202210209)));
        if (Value* Tags = Path(B, "AirWallAIComponent.SearchTagList"))
            Tags->Items = {NameFromUtf8("Or00"), NameFromUtf8("Or01")};
        CHECK(RoundTrip(Slot::AIStatic, Wall, B, V, Bytes));
    }
    // A branch: jump height and link offset; its dynamic blob takes the life component's blob before 0x20220627a.
    const Context Branch = ObjectChain({"BranchAIComponent"});
    {
        Blob B;
        CHECK(Fresh(Slot::AIStatic, Branch, RowVersion, B));
        Path(B, "BranchAIParameter.JumpHeight")->SetFloat(35.f);
        *Path(B, "BranchAIParameter.NavLinkRightOffset") = Vector(0.f, -240.f, 100.f);
        CHECK(RoundTrip(Slot::AIStatic, Branch, B, RowVersion, Bytes));
        CHECK(Bytes.size() >= 16 && Bytes[Bytes.size() - 1] == 0x42 && Bytes[Bytes.size() - 13] == 0x42);
        for (const std::uint64_t V : {UINT64_C(0x202206279), RowVersion})
        {
            Blob D;
            CHECK(Fresh(Slot::AIDynamic, Branch, V, D));
            CHECK(bool(Path(D, "legacy_life")) == (V < UINT64_C(0x20220627a)));
            Path(D, "runtime_branch_0x14")->Bits = 1;
            CHECK(RoundTrip(Slot::AIDynamic, Branch, D, V, Bytes));
        }
    }
    // Charcoal writes two words no property holds after the object's dynamic blob: 0 and 1.
    const Context Charcoal = ObjectChain({"CharcoalAIComponent"});
    {
        Blob D;
        CHECK(Fresh(Slot::AIDynamic, Charcoal, RowVersion, D));
        bool One = false;
        const auto CharcoalLayouts = Layouts(Slot::AIDynamic, Charcoal);
        for (const Field& F : CharcoalLayouts[0].Fields)
            One = One || (F.Name == "deprecated_charcoal_count" && F.Derived && F.RuntimeDefault == 1);
        CHECK(One);
        Path(D, "deprecated_charcoal_count")->Bits = 1;
        CHECK(RoundTrip(Slot::AIDynamic, Charcoal, D, RowVersion, Bytes));
        CHECK(Bytes.size() >= 8 && Bytes[Bytes.size() - 4] == 1 && Bytes[Bytes.size() - 8] == 0);
    }
    // A fire floor's run-time flags; the third from 0x20230325a.
    const Context Fire = ObjectChain({"FireFloorAIComponent"});
    for (const std::uint64_t V : {UINT64_C(0x20230315a), RowVersion})
    {
        Blob D;
        CHECK(Fresh(Slot::AIDynamic, Fire, V, D));
        CHECK(bool(Path(D, "runtime_firefloor_0x1d")) == (V > UINT64_C(0x202303249)));
        Path(D, "runtime_firefloor_0x1e")->Bits = 1;
        CHECK(RoundTrip(Slot::AIDynamic, Fire, D, V, Bytes));
    }
    // A dweevil's treasure options after the creature's; its search area from 0x20220422a, its new territory from
    // 0x20230221a.
    Context Dweevil;
    Dweevil.ComponentChain = {"DweevilBaseAIComponent", "TekiAIComponent", "CarrotAIComponent"};
    for (const std::uint64_t V : {UINT64_C(0x202204219), UINT64_C(0x202302209), RowVersion})
    {
        Blob B;
        CHECK(Fresh(Slot::AIStatic, Dweevil, V, B));
        CHECK(bool(Path(B, "DweevilAIParameter.OtakaraParam.OtakaraSearchArea")) == (V > UINT64_C(0x202204219)));
        CHECK(bool(Path(B, "DweevilAIParameter.OtakaraParam.NewTerritoryPos")) == (V > UINT64_C(0x202302209)));
        Path(B, "DweevilAIParameter.OtakaraParam.bInitShoulder")->Bits = 1;
        if (Value* Area = Path(B, "DweevilAIParameter.OtakaraParam.OtakaraSearchArea"))
            Area->Find("Radius")->SetFloat(300.f);
        Path(B, "DweevilAIParameter.EscapeParam.bEnableWallCheck")->Bits = 1;
        CHECK(RoundTrip(Slot::AIStatic, Dweevil, B, V, Bytes));
    }
    // A handle board and a pull nekko: their nav link's points from 0x20230114a.
    for (const char* Class : {"HandleBoardAIComponent", "PullNekkoAIComponent"})
    {
        const Context C = ObjectChain({Class});
        for (const std::uint64_t V : {UINT64_C(0x202301139), RowVersion})
        {
            Blob B;
            CHECK(Fresh(Slot::AIStatic, C, V, B));
            Value* Links = Path(B, "PlacedActor.NavLinkForAdjust.Links");
            CHECK(bool(Links) == (V > UINT64_C(0x202301139)));
            const Type* Of = FieldType(Slot::AIStatic, C, "PlacedActor.NavLinkForAdjust.Links");
            if (Links && Of && Of->Item)
            {
                Value Link = EmptyOf(*Of->Item, V);
                *Link.Find("Left") = Vector(0.f, 340.f, -20.f);
                *Link.Find("Right") = Vector(-27.f, -110.f, -20.f);
                Links->Items.push_back(Link);
            }
            if (Value* Work = Path(B, "HandleBoardAIParameter.WorkNum"))
                Work->Bits = 20;
            CHECK(RoundTrip(Slot::AIStatic, C, B, V, Bytes));
            Blob D;
            CHECK(Fresh(Slot::AIDynamic, C, V, D));
            CHECK(RoundTrip(Slot::AIDynamic, C, D, V, Bytes));
        }
    }
    // A moving floor: its spline's points and rotation, then a nav link's points when the actor has one (the first
    // layout, which a writer tries first). A blob is read in the layout it fits.
    const Context Floor = ObjectChain({"MoveFloorAIComponent"});
    // Two of its own for each of the object AI base's two (the escape points or none): its own come first.
    CHECK(Layouts(Slot::AIStatic, Floor).size() == 4);
    for (int Variant : {1, 0})
    {
        Blob B;
        CHECK(Fresh(Slot::AIStatic, Floor, RowVersion, B, Variant));
        Path(B, "MoveFloorAIParameter.WaitTime")->SetFloat(2.f);
        const Type* Points = FieldType(Slot::AIStatic, Floor, "SplinePoints");
        CHECK(Points && Points->Item);
        if (Points && Points->Item)
            for (int I = 0; I < 2; ++I)
            {
                Value Point = EmptyOf(*Points->Item, RowVersion);
                Point.Find("InputKey")->SetFloat(float(I));
                *Point.Find("Scale") = Vector(1.f, 1.f, 1.f);
                Point.Find("Type")->Bits = 1;
                Path(B, "SplinePoints")->Items.push_back(Point);
            }
        CHECK(bool(Path(B, "PlacedActor.NavLink.Links")) == (Variant == 0));
        if (Value* Links = Path(B, "PlacedActor.NavLink.Links"))
        {
            const Type* Of = FieldType(Slot::AIStatic, Floor, "PlacedActor.NavLink.Links", 0);
            Links->Items.push_back(EmptyOf(*Of->Item, RowVersion));
        }
        CHECK(RoundTrip(Slot::AIStatic, Floor, B, RowVersion, Bytes));
        CHECK(Bytes.size() == (Variant == 0 ? Base.size() + 28 : Bytes.size()));
        if (Variant == 1)
            Base = Bytes;
    }
    Blob Old;
    CHECK(Fresh(Slot::AIStatic, Floor, UINT64_C(0x202208229), Old) && !Path(Old, "MoveFloorAIParameter.WarpOffset"));
    // A fishing rope's jump and its work count.
    const Context Rope = ObjectChain({"RopeFishingAIComponent"});
    {
        Blob B;
        CHECK(Fresh(Slot::AIStatic, Rope, RowVersion, B));
        Path(B, "RopeFishingAIParameter.JumpForceXY")->SetFloat(500.f);
        Path(B, "RopeFishingAIParameter.ManualWorkNum")->Bits = 5;
        CHECK(RoundTrip(Slot::AIStatic, Rope, B, RowVersion, Bytes));
        CHECK(Bytes.size() >= 4 && Bytes[Bytes.size() - 4] == 5);
    }
    // A sprinkler: its valve, its decal's place, then its water; the flat effect from 0x20220124b and
    // bSprinklerOnly from 0x20220825a.
    const Context Sprinkler = ObjectChain({"SprinklerAIComponent", "ValveGimmickBaseAIComponent"});
    for (const std::uint64_t V : {UINT64_C(0x20220124a), UINT64_C(0x202208249), RowVersion})
    {
        Blob B;
        CHECK(Fresh(Slot::AIStatic, Sprinkler, V, B));
        *Path(B, "ValveGimmickBaseAIComponent.ValveID") = NameFromUtf8("valve0");
        *Path(B, "decal_world_location") = Vector(-518.f, 144.4f, -15.f);
        Path(B, "SprinklerAIParameter.WaterRange")->SetFloat(225.f);
        CHECK(bool(Path(B, "SprinklerAIParameter.bUseFlatEffect")) == (V > UINT64_C(0x20220124a)));
        CHECK(bool(Path(B, "SprinklerAIParameter.bSprinklerOnly")) == (V > UINT64_C(0x202208249)));
        CHECK(RoundTrip(Slot::AIStatic, Sprinkler, B, V, Bytes));
    }
    // A string: its fall height, and whether it has fallen.
    const Context String = ObjectChain({"StringAIComponent"});
    {
        Blob B, D;
        CHECK(Fresh(Slot::AIStatic, String, RowVersion, B) && Fresh(Slot::AIDynamic, String, RowVersion, D));
        Path(B, "StringAIParameter.FallHeight")->SetFloat(150.f);
        Path(D, "StringAIParameter.bFalled")->Bits = 1;
        CHECK(RoundTrip(Slot::AIStatic, String, B, RowVersion, Bytes));
        CHECK(RoundTrip(Slot::AIDynamic, String, D, RowVersion, Bytes) && Bytes.size() >= 4 && Bytes.back() == 0);
    }
    // A pushed box: its warp place, then its nav link's points (from 0x20230114a) or, for a box with a spline, the
    // spline's points; its dynamic blob has a legacy vector before 0x20220414a.
    const Context Box = ObjectChain({"PushGimmickAIComponent"});
    // Two of its own for each of the object AI base's two (the escape points or none): its own come first.
    CHECK(Layouts(Slot::AIStatic, Box).size() == 4);
    {
        Blob Y, X;
        CHECK(Fresh(Slot::AIStatic, Box, RowVersion, Y, 0) && Fresh(Slot::AIStatic, Box, RowVersion, X, 1));
        *Path(Y, "PushGimmickAIParameter.WarpPos") = Vector(0.f, 150.f, 30.f);
        const Type* Of = FieldType(Slot::AIStatic, Box, "PlacedActor.NavLinkForAdjust.Links");
        Path(Y, "PlacedActor.NavLinkForAdjust.Links")->Items.push_back(EmptyOf(*Of->Item, RowVersion));
        CHECK(RoundTrip(Slot::AIStatic, Box, Y, RowVersion, Bytes));
        const Type* Points = FieldType(Slot::AIStatic, Box, "SplinePoints", 1);
        Path(X, "SplinePoints")->Items.push_back(EmptyOf(*Points->Item, RowVersion));
        CHECK(RoundTrip(Slot::AIStatic, Box, X, RowVersion, Bytes));
        for (const std::uint64_t V : {UINT64_C(0x202204149), RowVersion})
        {
            Blob D;
            CHECK(Fresh(Slot::AIDynamic, Box, V, D));
            CHECK(bool(Path(D, "legacy_push_vector")) == (V < UINT64_C(0x20220414a)));
            CHECK(RoundTrip(Slot::AIDynamic, Box, D, V, Bytes));
        }
    }
}

// Spawners, portals and trigger boxes: blobs built from authored values, written and read back, and their gates.
static bool SlotRoundTrip(
    Slot S, const Context& C, const Blob& In, std::uint64_t V, std::vector<std::uint8_t>& Bytes, Blob& Back)
{
    std::string Error;
    return Encode(S, C, In, V, Bytes, Error) && Decode(S, C, Bytes, V, Back, Error) && Back.Exact() &&
        Back.Variant == In.Variant && Lines(In) == Lines(Back);
}
static bool SlotField(Slot S, const Context& C, const std::string& Name, Field& Out, int Variant = 0)
{
    return FieldOf(S, C, Name, Out, Variant);
}
static void SpawnersAndTriggers()
{
    std::vector<std::uint8_t> Bytes;
    std::string Error;
    Blob Back;
    // An actor spawner: what it spawns, where and how often.
    Context Spawner;
    Spawner.ComponentChain = {"ActorSpawnerComponent", "CarrotAIComponent"};
    Blob Spawn;
    CHECK(Fresh(Slot::AIStatic, Spawner, RowVersion, Spawn));
    Path(Spawn, "ActorSpawnAIParameter.OverlapCond.AVATAR")->Bits = 1;
    Path(Spawn, "ActorSpawnAIParameter.OverlapArea")->Find("SphereRadius")->SetFloat(150.f);
    *Path(Spawn, "ActorSpawnAIParameter.MotionName") = NameFromUtf8("None");
    Path(Spawn, "deprecated_word_1")->Bits = 1;
    Path(Spawn, "ActorSpawnAIParameter.SpawnVel.Y")->SetFloat(600.f);
    Path(Spawn, "ActorSpawnAIParameter.SpawnInterval")->SetFloat(10.f);
    Path(Spawn, "ActorSpawnAIParameter.MaxSpawnNum")->Bits = 3;
    *Path(Spawn, "ActorSpawnAIParameter.DropSpawnMiniInfo")->Find("DropActor") =
        NameFromUtf8("/Game/Carrot4/Placeables/Teki/GHambo.GHambo_C");
    Path(Spawn, "ActorSpawnAIParameter.DropSpawnMiniInfo")->Find("bSetTerritory")->Bits = 1;
    CHECK(SlotRoundTrip(Slot::AIStatic, Spawner, Spawn, RowVersion, Bytes, Back));
    CHECK(Bytes.size() > 20 && Bytes[0] == 1 && Bytes[4] == 0); // AVATAR, then Pikmin
    Field Word;
    CHECK(SlotField(Slot::AIStatic, Spawner, "deprecated_word_1", Word) && Word.Derived && Word.RuntimeDefault == 1);
    // The spawn angle and speed came in 0x20220525a, the flag for a random angle one version later.
    Blob Old;
    CHECK(Fresh(Slot::AIStatic, Spawner, UINT64_C(0x20220525a), Old) && Path(Old, "ActorSpawnAIParameter.SpawnAng") &&
        !Path(Old, "ActorSpawnAIParameter.bSpawnAngRand") && !Path(Old, "legacy_vector"));
    CHECK(Fresh(Slot::AIStatic, Spawner, UINT64_C(0x202205259), Old) && !Path(Old, "ActorSpawnAIParameter.SpawnAng") &&
        Path(Old, "legacy_vector") && Path(Old, "legacy_area"));
    Path(Old, "ActorSpawnAIParameter.DropSpawnMiniInfo")->Find("bSetTerritory")->Bits = 1;
    CHECK(SlotRoundTrip(Slot::AIStatic, Spawner, Old, UINT64_C(0x202205259), Bytes, Back));

    // A portal: its own options, then the extent and place of its box tagged Trigger when the actor has one.
    Context Portal;
    Portal.ActorChain = {"GActor"};
    std::size_t Sizes[2] = {0, 0};
    for (int Variant = 0; Variant < 2; ++Variant)
    {
        Blob Door;
        CHECK(Fresh(Slot::PortalTriggerStatic, Portal, RowVersion, Door, Variant));
        Path(Door, "PortalType")->Bits = 4;
        Path(Door, "PortalNumber")->Bits = 1;
        *Path(Door, "ToLevelName") = NameFromUtf8("Cave000_F01");
        Path(Door, "ToBaseCampId")->Bits = UINT64_C(0xffffffff);
        Path(Door, "ShowIconDist")->SetFloat(500.f);
        CHECK(bool(Path(Door, "Trigger.BoxExtent")) == (Variant == 0));
        if (Variant == 0)
            Path(Door, "Trigger.BoxExtent")->Words[0] = Value::FloatBits(100.f);
        CHECK(SlotRoundTrip(Slot::PortalTriggerStatic, Portal, Door, RowVersion, Bytes, Back));
        CHECK(Bytes.size() > 5 && Bytes[0] == 4 && Bytes[1] == 1);
        Sizes[Variant] = Bytes.size();
    }
    CHECK(Sizes[0] == Sizes[1] + 24);
    Blob OldDoor;
    CHECK(Fresh(Slot::PortalTriggerStatic, Portal, UINT64_C(0x20220112a), OldDoor, 1) && Path(OldDoor, "legacy_vector"));
    CHECK(Fresh(Slot::PortalTriggerStatic, Portal, UINT64_C(0x20220112b), OldDoor, 1) && !Path(OldDoor, "legacy_vector"));
    Blob Found;
    CHECK(Fresh(Slot::PortalTriggerDynamic, Portal, RowVersion, Found));
    Path(Found, "bDiscovered")->Bits = 1;
    CHECK(SlotRoundTrip(Slot::PortalTriggerDynamic, Portal, Found, RowVersion, Bytes, Back) && Bytes.size() == 16);
    CHECK(Fresh(Slot::PortalTriggerDynamic, Portal, UINT64_C(0x202209309), Found) &&
        Encode(Slot::PortalTriggerDynamic, Portal, Found, UINT64_C(0x202209309), Bytes, Error) && Bytes.size() == 8);

    // A navigation mesh trigger: the extents of its two boxes, the classes it lets through and its name.
    Context Nav;
    Blob Gate;
    CHECK(Fresh(Slot::NavMeshTriggerStatic, Nav, RowVersion, Gate));
    Path(Gate, "NavBox.BoxExtent")->Words[2] = Value::FloatBits(100.f);
    Value Cid = NameFromUtf8("CrackPot");
    Cid.Is = Kind::Name;
    Path(Gate, "CIDList")->Items.push_back(Cid);
    *Path(Gate, "NavMeshTriggerID") = NameFromUtf8("NavMeshTrigger00");
    CHECK(SlotRoundTrip(Slot::NavMeshTriggerStatic, Nav, Gate, RowVersion, Bytes, Back));
    CHECK(Bytes.size() == 24 + 4 + 4 + 9 + 4 + 17);
    CHECK(Fresh(Slot::NavMeshTriggerStatic, Nav, UINT64_C(0x202206209), Gate) && !Path(Gate, "NavMeshTriggerID"));
    CHECK(Fresh(Slot::NavMeshTriggerDynamic, Nav, RowVersion, Gate) &&
        SlotRoundTrip(Slot::NavMeshTriggerDynamic, Nav, Gate, RowVersion, Bytes, Back) && Bytes.size() == 4);

    // A narrow space box: camera options, then the points of the actor's spline when it has one (the first layout).
    Context Narrow;
    Narrow.ActorChain = {"GActor"};
    for (int Variant = 0; Variant < 2; ++Variant)
    {
        Blob Box;
        CHECK(Fresh(Slot::NarrowSpaceBoxTriggerStatic, Narrow, RowVersion, Box, Variant));
        Path(Box, "Flags")->Bits = UINT64_C(0xfffffe71);
        *Path(Box, "LinkObjID") = NameFromUtf8("None");
        Path(Box, "ForceCameraYaw")->SetFloat(15.f);
        Path(Box, "InputKeyOffset")->SetFloat(0.1f);
        if (Variant == 0)
        {
            const Type* Points =
                FieldType(Slot::NarrowSpaceBoxTriggerStatic, Narrow, "SplineComponent.SplinePoints", Variant);
            CHECK(Points && Points->Is == Kind::Array && Points->Item);
            for (int I = 0; Points && Points->Item && I < 2; ++I)
            {
                Value Point = EmptyOf(*Points->Item, RowVersion);
                Point.Find("InputKey")->SetFloat(float(I));
                Point.Find("Scale")->Words[0] = Value::FloatBits(1.f);
                Point.Find("Type")->Bits = 1;
                Path(Box, "SplineComponent.SplinePoints")->Items.push_back(Point);
            }
        }
        CHECK(SlotRoundTrip(Slot::NarrowSpaceBoxTriggerStatic, Narrow, Box, RowVersion, Bytes, Back));
        CHECK(Bytes.size() == (Variant == 1 ? 57u : 57u + 4u + 2u * 65u));
    }
    Blob OldBox;
    CHECK(Fresh(Slot::NarrowSpaceBoxTriggerStatic, Narrow, UINT64_C(0x202206099), OldBox) &&
        Path(OldBox, "LinkObjID") && !Path(OldBox, "ForceCameraYaw"));

    // A hidden box: the group it opens with.
    Context Hidden;
    Blob Group;
    CHECK(Fresh(Slot::HiddenBoxTriggerStatic, Hidden, RowVersion, Group));
    Path(Group, "GroupId")->Bits = UINT64_C(0xffffffff);
    CHECK(SlotRoundTrip(Slot::HiddenBoxTriggerStatic, Hidden, Group, RowVersion, Bytes, Back) && Bytes.size() == 4 &&
        Bytes[3] == 0xff);

    // A water box: how Pikmin freeze in it and its ambient sound. Before 0x20220506a a name and eleven words
    // of an older form were in the stream.
    Context Water;
    Blob Pool;
    CHECK(Fresh(Slot::WaterTriggerStatic, Water, RowVersion, Pool));
    Path(Pool, "MaxIcePikmins")->Bits = 5;
    Path(Pool, "FreezeTime")->SetFloat(8.f);
    Path(Pool, "IceNumCullingDist")->SetFloat(4000.f);
    *Path(Pool, "WaterAmbientSoundId") = NameFromUtf8("None");
    CHECK(SlotRoundTrip(Slot::WaterTriggerStatic, Water, Pool, RowVersion, Bytes, Back) && Bytes.size() == 37 &&
        Bytes[0] == 5);
    CHECK(Fresh(Slot::WaterTriggerStatic, Water, UINT64_C(0x202301319), Pool) && !Path(Pool, "WaterExitGoalOffset") &&
        !Path(Pool, "legacy_name"));
    CHECK(Fresh(Slot::WaterTriggerStatic, Water, UINT64_C(0x202205069), Pool) && Path(Pool, "legacy_name") &&
        Path(Pool, "legacy_word_10") && SlotRoundTrip(Slot::WaterTriggerStatic, Water, Pool, UINT64_C(0x202205069), Bytes,
                                             Back) &&
        Bytes.size() == 4 + 4 + 4 + 12 + 4 + 11 * 4 + 4);
    // The navigation of a water box: after the object's fields, whether only happy Pikmin use it and its offset.
    Context WaterNav;
    WaterNav.ComponentChain = {"WaterBoxNavAIComponent", "ObjectAIComponent", "CarrotAIComponent"};
    Blob Lane;
    CHECK(Fresh(Slot::AIStatic, WaterNav, RowVersion, Lane) && Path(Lane, "WaterBoxNavAIComponent.RightOffset") &&
        !Path(Lane, "legacy_word"));
    Path(Lane, "WaterBoxNavAIComponent.bUseHappyOnly")->Bits = 1;
    Path(Lane, "WaterBoxNavAIComponent.RightOffset")->Words[1] = Value::FloatBits(-50.f);
    CHECK(SlotRoundTrip(Slot::AIStatic, WaterNav, Lane, RowVersion, Bytes, Back));
    CHECK(Bytes.size() > 16 && Bytes[Bytes.size() - 16] == 1);
    Field Legacy;
    CHECK(Fresh(Slot::AIStatic, WaterNav, UINT64_C(0x20220630a), Lane) && Path(Lane, "legacy_vector") &&
        !Path(Lane, "WaterBoxNavAIComponent.bUseHappyOnly") &&
        SlotField(Slot::AIStatic, WaterNav, "legacy_word", Legacy) && Legacy.RuntimeDefault == 1);

    // A group drop manager: the radius it groups in, the classes it ignores and what the group drops.
    Context Manager;
    Manager.ComponentChain = {"GroupDropManagerComponent", "CarrotAIComponent"};
    Blob Drops;
    CHECK(Fresh(Slot::AIStatic, Manager, RowVersion, Drops));
    Path(Drops, "GroupDropManagerAIParameter.GroupingRadius")->SetFloat(125.f);
    Value Ignored = NameFromUtf8("Kochappy");
    Ignored.Is = Kind::Name;
    Path(Drops, "GroupDropManagerAIParameter.IgnoreCIDList")->Items.push_back(Ignored);
    const Type* DropItems =
        FieldType(Slot::AIStatic, Manager, "GroupDropManagerAIParameter.DropParameter.DropItemParameter");
    CHECK(DropItems && DropItems->Is == Kind::Array && DropItems->Item);
    if (DropItems && DropItems->Item)
    {
        Value Drop = EmptyOf(*DropItems->Item, RowVersion);
        Drop.Find("UniqueId")->Bits = ~UINT64_C(0);
        Drop.Find("MinNum")->Bits = 3;
        Drop.Find("MaxNum")->Bits = 3;
        Drop.Find("DropRatio")->SetFloat(1.f);
        Drop.Find("SpawnMiniInfo")->Find("bSetTerritory")->Bits = 1;
        Path(Drops, "GroupDropManagerAIParameter.DropParameter.DropItemParameter")->Items.push_back(Drop);
    }
    Path(Drops, "GroupDropManagerAIParameter.DropTiming")->Bits = 1;
    CHECK(SlotRoundTrip(Slot::AIStatic, Manager, Drops, RowVersion, Bytes, Back));
    CHECK(Bytes.size() > 8 && Bytes[3] == 0x42 && Bytes[4] == 1);
    CHECK(Fresh(Slot::AIStatic, Manager, UINT64_C(0x202303179), Drops) &&
        !Path(Drops, "GroupDropManagerAIParameter.DropParameter.bEnableFreezeBothDrop"));
    CHECK(Fresh(Slot::AIDynamic, Manager, RowVersion, Drops) &&
        SlotRoundTrip(Slot::AIDynamic, Manager, Drops, RowVersion, Bytes, Back) && Bytes.size() == 8);

    // A sprout spawner's dynamic blob: three run-time words, the wrestling offset and the sniff points.
    Context Lock;
    Lock.ComponentChain = {"NoraSpawnerAIComponent", "CarrotAIComponent"};
    Blob Held;
    CHECK(Fresh(Slot::AIDynamic, Lock, RowVersion, Held));
    *Path(Held, "runtime_0xb0") = NameFromUtf8("None");
    Path(Held, "NoraSpawnerAIParam.ProWrestlingOffset")->Words[2] = Value::FloatBits(100.f);
    CHECK(SlotRoundTrip(Slot::AIDynamic, Lock, Held, RowVersion, Bytes, Back) && Bytes.size() == 37);

    // Honey placed in a level: one run-time word, 10 as the game's rows carry it.
    Context Honey;
    Honey.ComponentChain = {"HoneyAIComponent", "CarrotAIComponent"};
    Blob Drop;
    Field Amount;
    CHECK(Fresh(Slot::AIDynamic, Honey, RowVersion, Drop) &&
        SlotField(Slot::AIDynamic, Honey, "runtime_0x720", Amount) && Amount.Derived && Amount.RuntimeDefault == 10);
    Path(Drop, "runtime_0x720")->Bits = Amount.RuntimeDefault;
    CHECK(SlotRoundTrip(Slot::AIDynamic, Honey, Drop, RowVersion, Bytes, Back) && Bytes.size() == 4 && Bytes[0] == 10);
    CHECK(Layouts(Slot::AIStatic, Honey).empty());

    // A pit's sub AI: the actor spawner's stream.
    Context Pit;
    Pit.ComponentChain = {"TateanaAIComponent", "TateanaBaseAIComponent", "ObjectAIComponent", "CarrotAIComponent"};
    Blob Sub;
    CHECK(Fresh(Slot::SubAIStatic, Pit, RowVersion, Sub));
    Path(Sub, "ActorSpawnAIParameter.OverlapCond.Carry")->Bits = 1;
    Path(Sub, "ActorSpawnAIParameter.DropSpawnMiniInfo")->Find("bSetTerritory")->Bits = 1;
    CHECK(SlotRoundTrip(Slot::SubAIStatic, Pit, Sub, RowVersion, Bytes, Back) && Bytes.size() > 12 && Bytes[12] == 1);
    Blob Same;
    CHECK(Fresh(Slot::AIStatic, Spawner, RowVersion, Same) && Lines(Same).size() == Lines(Sub).size());

    // The pit's dynamic blob: the object's fields, then how many digs it takes and the run-time count left.
    Blob Dig;
    CHECK(Fresh(Slot::AIDynamic, Pit, RowVersion, Dig, 0) && !Path(Dig, "legacy_life"));
    Path(Dig, "TateanaAIParameter.NumDig")->Bits = 5;
    Path(Dig, "runtime_0xa40")->Bits = UINT64_C(0xffffffff);
    CHECK(SlotRoundTrip(Slot::AIDynamic, Pit, Dig, RowVersion, Bytes, Back) && Bytes.size() == 20 && Bytes[12] == 5);
    CHECK(Fresh(Slot::AIDynamic, Pit, UINT64_C(0x202206279), Dig, 1) && Path(Dig, "legacy_life"));

    // A water box actor: its color, radar map textures and height map resolution after GActor's options; its
    // dynamic blob ends with the day its water level changes and the ice Pikmin after the change.
    Context Pond;
    Pond.ActorChain = {"WATERBOX", "GActor"};
    Pond.ComponentChain = {"WaterBoxAIComponent", "ObjectAIComponent", "CarrotAIComponent"};
    Blob Look;
    CHECK(Fresh(Slot::ActorStatic, Pond, RowVersion, Look) && Path(Look, "WATERBOX.RadarMapWBChangeDistTexture"));
    *Path(Look, "WATERBOX.RadarMapWBTexture") = NameFromUtf8("/Game/Carrot4/UI/Map/T_ui_Map_Example.T_ui_Map_Example");
    Path(Look, "WATERBOX.HeightMapResolution")->SetFloat(12.8f);
    CHECK(SlotRoundTrip(Slot::ActorStatic, Pond, Look, RowVersion, Bytes, Back));
    CHECK(Fresh(Slot::ActorStatic, Pond, UINT64_C(0x202109069), Look) &&
        Path(Look, "WATERBOX.RadarMapWBTexture") && !Path(Look, "WATERBOX.RadarMapWBChangeDistTexture"));
    Blob Level;
    CHECK(Fresh(Slot::AIDynamic, Pond, RowVersion, Level));
    Path(Level, "WaterBoxAIParameter.WaterLevel.WaterLevelChangeDay")->Bits = UINT64_C(0xffffffff);
    CHECK(SlotRoundTrip(Slot::AIDynamic, Pond, Level, RowVersion, Bytes, Back) && Bytes.size() == 20);
    CHECK(Fresh(Slot::AIDynamic, Pond, UINT64_C(0x202205069), Level) &&
        !Path(Level, "WaterBoxAIParameter.WaterLevel.AfterMaxIcePikmins"));
}

static std::vector<std::uint8_t> FromHex(const std::string& Text)
{
    std::vector<std::uint8_t> Out;
    for (std::size_t I = 0; I + 1 < Text.size(); I += 2)
        Out.push_back(std::uint8_t(std::stoul(Text.substr(I, 2), nullptr, 16)));
    return Out;
}

static int Stock(const char* File, const char* DecodedFile)
{
    std::ifstream In(File);
    if (!In)
    {
        std::cerr << "Cannot read " << File << '\n';
        return 1;
    }
    // What this reader makes of every blob, for comparing two versions of the layouts.
    std::ofstream Decoded;
    if (DecodedFile)
        Decoded.open(DecodedFile, std::ios::binary);
    std::string Line, Head;
    std::vector<std::uint8_t> Bytes;
    std::map<std::string, int> Tally;
    int Blobs = 0;
    while (std::getline(In, Line))
    {
        if (!Line.empty() && Line.back() == '\r')
            Line.pop_back();
        if (Line.compare(0, 5, "blob ") == 0)
        {
            Head = Line;
            Bytes.clear();
            continue;
        }
        if (Line.compare(0, 4, "hex ") == 0)
        {
            Bytes = FromHex(Line.substr(4));
            continue;
        }
        if (Line != "end")
            continue;
        ++Blobs;
        const auto Parts = Split(Head, ' ');
        if (Parts.size() != 7)
        {
            std::cerr << "Bad head " << Head << '\n';
            return 1;
        }
        const std::string &Name = Parts[1], Where = Parts[6];
        const bool Static = Parts[2] == "1";
        const std::uint64_t Version = std::stoull(Parts[3], nullptr, 16);
        Context C;
        if (Parts[4] != "-")
            C.ActorChain = Split(Parts[4], ',');
        if (Parts[5] != "-")
            C.ComponentChain = Split(Parts[5], ',');
        Slot S;
        Blob B;
        std::string Error;
        const std::string Key = Name + (Static ? ".Static " : ".Dynamic ");
        // A blob of a slot with no layout for the actor is kept whole by a writer.
        if (!SlotOf(Name, Static, S) || Layouts(S, C).empty())
        {
            ++Tally[Key + "raw"];
            if (DecodedFile)
                Decoded << "blob " << Where << ' ' << Key << "raw\n";
            continue;
        }
        if (!Decode(S, C, Bytes, Version, B, Error))
        {
            std::cerr << Where << ' ' << Key << "not decoded: " << Error << '\n';
            ++Failures;
            continue;
        }
        const std::string Mine = B.Exact() ? "exact" : "partial";
        ++Tally[Key + Mine];
        if (DecodedFile)
        {
            Decoded << "blob " << Where << ' ' << Key << Mine << " variant=" << B.Variant << " tail=" << B.Tail.size()
                    << '\n';
            for (const auto& Got : Lines(B))
                Decoded << "f " << Got << '\n';
        }
        std::vector<std::uint8_t> Written;
        if (!Encode(S, C, B, Version, Written, Error) || Written != Bytes)
        {
            ++Failures;
            std::cerr << Where << ' ' << Key << "is not written back byte for byte " << Error << '\n';
        }
        ++Tally["round trips"];
    }
    for (const auto& T : Tally)
        std::cout << T.first << ' ' << T.second << '\n';
    std::cout << Blobs << " stock blobs, " << Failures << " failures\n";
    return Failures ? 1 : 0;
}

// Every field of a layout with all it says, its type spelled out, for comparing two versions of the layouts.
static void DescribeType(const Type& T, const std::string& Indent, std::ostream& Out);
static void DescribeField(const Field& F, const std::string& Indent, std::ostream& Out)
{
    Out << Indent << F.Name << " gate=" << (F.Gate ? F.Gate : '-') << std::hex << F.Version
        << " default=" << F.RuntimeDefault << std::dec;
    Out << " when=" << F.When << " stop=" << F.StopIfSet << " derived=" << F.Derived << " count_of=" << F.CountOf;
    Out << " tag=" << F.ComponentTag << " component=" << F.ComponentTransform << '\n';
    DescribeType(*F.Of, Indent + "  ", Out);
}
static void DescribeType(const Type& T, const std::string& Indent, std::ostream& Out)
{
    Out << Indent << "kind " << int(T.Is) << " count_from=" << T.CountFrom << '\n';
    for (const auto& Member : T.Members)
        DescribeField(Member, Indent + "  ", Out);
    if (T.Item)
        DescribeType(*T.Item, Indent + "  ", Out);
}

// Every slot's layouts for each listed chain ("actor" or "component", then the classes, most derived first).
static int DescribeLayouts(const char* ChainsFile, const char* OutFile)
{
    std::ifstream In(ChainsFile);
    std::ofstream Out(OutFile, std::ios::binary);
    if (!In || !Out)
    {
        std::cerr << "Cannot read " << ChainsFile << " or write " << OutFile << '\n';
        return 1;
    }
    std::string Line;
    int Chains = 0;
    while (std::getline(In, Line))
    {
        if (!Line.empty() && Line.back() == '\r')
            Line.pop_back();
        const auto Parts = Split(Line, ' ');
        if (Parts.size() != 2)
            continue;
        Context C;
        (Parts[0] == "actor" ? C.ActorChain : C.ComponentChain) = Split(Parts[1], ',');
        C.ComponentTags = {"DemoBoxColl", "DemoSphereColl"};
        ++Chains;
        for (const auto& One : Slots())
        {
            const auto Found = Layouts(One.S, C);
            Out << "chain " << Line << " slot " << One.Row << (One.Static ? ".Static" : ".Dynamic") << " layouts "
                << Found.size() << '\n';
            for (std::size_t V = 0; V < Found.size(); ++V)
            {
                Out << " variant " << V << '\n';
                for (const auto& F : Found[V].Fields)
                    DescribeField(F, "  ", Out);
            }
        }
    }
    std::cout << Chains << " chains described\n";
    return 0;
}

// A slot is complete only for the owner classes the layout data lists for it, by the most derived native class:
// a class below a listed one, or one listed for another slot, is not.
static void CompleteOwners()
{
    CHECK(Complete(Slot::AIStatic, {"NoraSpawnerAIComponent", "ObjectAIComponent", "CarrotAIComponent"}));
    CHECK(Complete(Slot::AIDynamic, {"PieceStationAIComponent", "BuildObjectAIComponent", "ObjectAIComponent"}));
    CHECK(Complete(Slot::LifeDynamic, {"LifeComponent", "ActorComponent"}));
    CHECK(!Complete(Slot::AIStatic, {"NotAGameAIComponent", "NoraSpawnerAIComponent", "CarrotAIComponent"}));
    CHECK(!Complete(Slot::LifeDynamic, {"NoraSpawnerAIComponent", "CarrotAIComponent"}));
    CHECK(!Complete(Slot::AIStatic, {}));
    // A complete blob is written for a new placement only when no field of it is one the game takes from the actor's
    // components that Kadan does not fill: a sprout spawner has none, a geyser's nav links are filled (NavFills).
    Context Nora, Geyser;
    Nora.ComponentChain = {"NoraSpawnerAIComponent", "ObjectAIComponent", "CarrotAIComponent"};
    Geyser.ComponentChain = {"GeyserAIComponent", "ObjectAIComponent", "CarrotAIComponent"};
    CHECK(Writable(Slot::AIStatic, Nora, Nora.ComponentChain));
    CHECK(Complete(Slot::AIStatic, Geyser.ComponentChain) && Writable(Slot::AIStatic, Geyser, Geyser.ComponentChain));
    Field Links;
    CHECK(FieldOf(Slot::AIStatic, Geyser, "NavLinkComponent.Links", Links) && !Links.FromActor && Links.Derived);
    // Every listed slot of an owner that is not of a chain has its own layout.
    const auto Rows = Generated::CompleteRows();
    CHECK(Rows.Count > 0);
    for (std::size_t I = 0; I < Rows.Count; ++I)
        for (const SlotName& Name : Slots())
            if (Name.S == Rows.Rows[I].Id && !Name.Chain)
                CHECK(!Layouts(Name.S, Context()).empty());
}

// Fields that are in a blob by what the actor's components are: a demo trigger's collision by its tag (as
// DemoTriggerComponent's serializer finds it with GetComponentsByTag), a flexible bridge's nav link ends when the
// actor has a NavLinkComponent (FindComponentByClass), and a ride affordance's own field after the affordance's,
// by the native classes of the slot's owner.
static void ComponentsOfTheActor()
{
    // A component of the name without the tag is not the game's collision.
    Context Named;
    Named.Components = {"DemoBoxColl", "DemoSphereColl"};
    Blob Demo;
    CHECK(Fresh(Slot::DemoTriggerStatic, Named, RowVersion, Demo) && !Path(Demo, "DemoBoxColl") &&
        !Path(Demo, "DemoSphereColl"));
    Context Tagged;
    Tagged.Components = {"DemoTrigger", "OverlapArea"};
    Tagged.ComponentTags = {"DemoBoxColl"};
    CHECK(Fresh(Slot::DemoTriggerStatic, Tagged, RowVersion, Demo) && Path(Demo, "DemoBoxColl") &&
        !Path(Demo, "DemoSphereColl"));
    CHECK(Complete(Slot::DemoTriggerStatic, {"DemoTriggerComponent", "CarrotTriggerComponent"}) &&
        Writable(Slot::DemoTriggerStatic, Tagged, {"DemoTriggerComponent", "CarrotTriggerComponent"}));

    Context Bridge;
    Bridge.ComponentChain = {"BridgeFlexibleAIComponent", "BridgeAIComponent", "BuildObjectAIComponent",
        "ObjectAIComponent", "CarrotAIComponent"};
    Field Links;
    CHECK(!FieldOf(Slot::AIStatic, Bridge, "NavLinkComponent.Links", Links));
    Bridge.ComponentClasses = {"NavLinkComponent", "PrimitiveComponent", "SceneComponent", "ActorComponent"};
    CHECK(FieldOf(Slot::AIStatic, Bridge, "NavLinkComponent.Links", Links) && Links.Derived && !Links.FromActor &&
        Links.Fill == "nav_link_ends" && Links.FillClass == "NavLinkComponent" &&
        Links.WhenClass == "NavLinkComponent" &&
        Links.Gate == '>' && Links.Version == UINT64_C(0x202301069) && Links.Of->Is == Kind::Array &&
        Links.Of->Item->Members.size() == 2 && Links.Of->Item->Members[0].Name == "Left" &&
        Links.Of->Item->Members[1].Name == "Right");
    // Each link is its Left and Right: 24 bytes after the count.
    Blob Ends, Back;
    std::vector<std::uint8_t> None, One;
    std::string Error;
    CHECK(Fresh(Slot::AIStatic, Bridge, RowVersion, Ends) && Encode(Slot::AIStatic, Bridge, Ends, RowVersion, None, Error));
    Value Link = EmptyOf(*Links.Of->Item, RowVersion);
    Link.Find("Left")->Words[1] = Value::FloatBits(-175.f);
    Link.Find("Right")->Words[1] = Value::FloatBits(440.f);
    Path(Ends, "NavLinkComponent.Links")->Items.push_back(Link);
    CHECK(Encode(Slot::AIStatic, Bridge, Ends, RowVersion, One, Error) && One.size() == None.size() + 24);
    CHECK(Decode(Slot::AIStatic, Bridge, One, RowVersion, Back, Error) && Back.Exact() && Lines(Back) == Lines(Ends));
    CHECK(Fresh(Slot::AIStatic, Bridge, UINT64_C(0x202301069), Ends) && !Path(Ends, "NavLinkComponent.Links"));
    // Its vector at +0x1188 is the constructor's constant, and its links are filled: the whole blob is written.
    CHECK(Complete(Slot::AIStatic, Bridge.ComponentChain) && Writable(Slot::AIStatic, Bridge, Bridge.ComponentChain));

    for (const SlotName& Name : Slots())
        if (Name.S == Slot::AffordanceStatic)
            CHECK(Name.Chain == 'o');
    Context Ride;
    const std::vector<std::string> RideChain = {"RideAffordanceComponent", "CarrotAffordanceComponent",
        "CarrotActorComponent", "ActorComponent", "Object"};
    Ride.OwnerChains[Slot::AffordanceStatic] = RideChain;
    Field Weight;
    CHECK(!FieldOf(Slot::AffordanceStatic, Context(), "RideAffordanceComponent.NeedWeight", Weight));
    CHECK(FieldOf(Slot::AffordanceStatic, Ride, "RideAffordanceComponent.NeedWeight", Weight) && !Weight.Derived &&
        Weight.Of->Is == Kind::I32);
    const std::size_t Common = Layouts(Slot::AffordanceStatic, Context())[0].Fields.size();
    CHECK(Layouts(Slot::AffordanceStatic, Ride).size() == 1 &&
        Layouts(Slot::AffordanceStatic, Ride)[0].Fields.size() == Common + 1 &&
        Layouts(Slot::AffordanceStatic, Ride)[0].Fields.back().Name == "RideAffordanceComponent.NeedWeight");
    // An owner with no part of its own reads the affordance's fields alone; the dynamic half does not follow the owner.
    Context Station;
    Station.OwnerChains[Slot::AffordanceStatic] = {"StationAffordanceComponent", "CarrotAffordanceComponent"};
    CHECK(Layouts(Slot::AffordanceStatic, Station)[0].Fields.size() == Common);
    Ride.OwnerChains[Slot::AffordanceDynamic] = RideChain;
    CHECK(!FieldOf(Slot::AffordanceDynamic, Ride, "RideAffordanceComponent.NeedWeight", Weight));
    CHECK(Writable(Slot::AffordanceStatic, Ride, RideChain));
}

// Characters, Pikmin, ambient sounds and the actors with options of their own after GActor's.
static void People()
{
    const Context None;
    std::vector<std::uint8_t> Bytes, Again;
    std::string Error;
    Blob Back;
    // A character's looks: nine ids, the same at every version.
    Slot S = Slot::ActorStatic;
    CHECK(SlotOf("CharacterEdit", true, S) && S == Slot::CharacterEditStatic);
    Blob Look;
    CHECK(Fresh(Slot::CharacterEditStatic, None, RowVersion, Look) && Look.Root.Members.size() == 9);
    Path(Look, "CharacterEditComponent.BodyId")->Bits = 3;
    Path(Look, "CharacterEditComponent.FaceEyeColorId")->Bits = 7;
    CHECK(Encode(Slot::CharacterEditStatic, None, Look, RowVersion, Bytes, Error));
    CHECK(Bytes.size() == 36 && Bytes[0] == 3 && Bytes[32] == 7);
    CHECK(Decode(Slot::CharacterEditStatic, None, Bytes, RowVersion, Back, Error) && Back.Exact() &&
        Lines(Look) == Lines(Back));
    Blob OldLook;
    CHECK(Fresh(Slot::CharacterEditStatic, None, UINT64_C(0x202101019), OldLook) && OldLook.Root.Members.size() == 9);
    // A Pikmin: whether it has joined the player, one bool word.
    Blob Sprout;
    CHECK(Fresh(Slot::PikminStatic, None, RowVersion, Sprout));
    Path(Sprout, "PikminComponent.bPlayerJoined")->Bits = 1;
    CHECK(Encode(Slot::PikminStatic, None, Sprout, RowVersion, Bytes, Error));
    CHECK((Bytes == std::vector<std::uint8_t>{1, 0, 0, 0}));
    CHECK(Decode(Slot::PikminStatic, None, Bytes, RowVersion, Back, Error) && Back.Exact() &&
        Lines(Sprout) == Lines(Back));
    // A sound trigger's shape: no property holds it; the game starts it as no shape with the default extents.
    Field Got;
    CHECK(FieldOf(Slot::CakTriggerStatic, None, "runtime_0x260_capsule_half_height", Got) && Got.Derived &&
        Got.RuntimeDefault == UINT64_C(0x42300000));
    Blob Shape;
    CHECK(Fresh(Slot::CakTriggerStatic, None, RowVersion, Shape) && Shape.Root.Members.size() == 7);
    for (const char* Name : {"runtime_0x254_box_extent_x", "runtime_0x268_sphere_radius"})
        Path(Shape, Name)->SetFloat(40.f);
    CHECK(Encode(Slot::CakTriggerStatic, None, Shape, RowVersion, Bytes, Error));
    CHECK(Bytes.size() == 25 && Bytes[0] == 0);
    CHECK(Decode(Slot::CakTriggerStatic, None, Bytes, RowVersion, Back, Error) && Back.Exact() &&
        Lines(Shape) == Lines(Back));
    // An ambient sound actor: its sound, how it attaches, its messages and pausing, after GActor's options.
    Context Ambient;
    Ambient.ActorChain = {"CakAmbientSoundActor", "GActor", "Actor", "Object"};
    Context Plain;
    Plain.ActorChain = {"GActor", "Actor", "Object"};
    Blob Sound, Actor;
    CHECK(Fresh(Slot::ActorStatic, Ambient, RowVersion, Sound) && Fresh(Slot::ActorStatic, Plain, RowVersion, Actor));
    CHECK(Sound.Root.Members.size() == Actor.Root.Members.size() + 4);
    *Path(Sound, "CakAmbientSoundActor.AmbientSoundId") = NameFromUtf8("Amb_Cave");
    Path(Sound, "CakAmbientSoundActor.AmbientAttachmentRule")->Bits = 1;
    Path(Sound, "CakAmbientSoundActor.bIsNotPauseOnSubLevel")->Bits = 1;
    const Type* Map = FieldType(Slot::ActorStatic, Ambient, "CakAmbientSoundActor.MessageMap");
    CHECK(Map && Map->Is == Kind::Array && Map->Item);
    if (Map && Map->Item)
    {
        Value Pair = EmptyOf(*Map->Item, RowVersion);
        *Pair.Find("Key") = NameFromUtf8("Start");
        *Pair.Find("Value") = NameFromUtf8("Play");
        Path(Sound, "CakAmbientSoundActor.MessageMap")->Items.push_back(Pair);
    }
    CHECK(Encode(Slot::ActorStatic, Ambient, Sound, RowVersion, Bytes, Error));
    CHECK(Bytes.size() > 4 && Bytes[Bytes.size() - 4] == 1);
    CHECK(Decode(Slot::ActorStatic, Ambient, Bytes, RowVersion, Back, Error) && Back.Exact() &&
        Lines(Sound) == Lines(Back));
    Blob OldSound;
    CHECK(Fresh(Slot::ActorStatic, Ambient, UINT64_C(0x20211116a), OldSound) &&
        Path(OldSound, "CakAmbientSoundActor.AmbientAttachmentRule") &&
        !Path(OldSound, "CakAmbientSoundActor.MessageMap") &&
        !Path(OldSound, "CakAmbientSoundActor.bIsNotPauseOnSubLevel"));
    CHECK(Fresh(Slot::ActorStatic, Ambient, UINT64_C(0x20220915a), OldSound) &&
        Path(OldSound, "CakAmbientSoundActor.MessageMap") &&
        !Path(OldSound, "CakAmbientSoundActor.bIsNotPauseOnSubLevel"));
    // An NPC's place: its tag after GActor's options.
    Context Place;
    Place.ActorChain = {"NPCPLACEACTOR", "GActor", "Actor", "Object"};
    Blob Spot;
    CHECK(Fresh(Slot::ActorStatic, Place, RowVersion, Spot));
    *Path(Spot, "NPCPLACEACTOR.PlaceTag") = NameFromUtf8("LeafPlace");
    CHECK(Encode(Slot::ActorStatic, Place, Spot, RowVersion, Bytes, Error));
    CHECK(Bytes.size() > 14 && std::string(Bytes.end() - 10, Bytes.end() - 1) == "LeafPlace" && Bytes[Bytes.size() - 14] == 10);
    CHECK(Decode(Slot::ActorStatic, Place, Bytes, RowVersion, Back, Error) && Back.Exact() &&
        Lines(Spot) == Lines(Back));
    // A look trigger writes its own tag and radius in place of GActor's options.
    Context Look2;
    Look2.ActorChain = {"LookTriggerActor", "GActor", "Actor", "Object"};
    Blob Watch;
    CHECK(Fresh(Slot::ActorStatic, Look2, RowVersion, Watch) && Watch.Root.Members.size() == 2 &&
        !Path(Watch, "GActor.DemoBindName"));
    *Path(Watch, "LookTriggerActor.LookTriggerActorTag") = NameFromUtf8("Conveyor");
    Path(Watch, "LookTriggerActor.Radius")->SetFloat(15.f);
    CHECK(Encode(Slot::ActorStatic, Look2, Watch, RowVersion, Bytes, Error));
    CHECK(Bytes.size() == 4 + 9 + 4 && Bytes[0] == 9 && Bytes.back() == 0x41);
    CHECK(Decode(Slot::ActorStatic, Look2, Bytes, RowVersion, Back, Error) && Back.Exact() &&
        Lines(Watch) == Lines(Back));
    // A flexible bridge: its columns, a run-time vector, then its wall collision and nav link options by version.
    Context Bridge;
    Bridge.ComponentChain = {"BridgeFlexibleAIComponent", "BridgeAIComponent", "BuildObjectAIComponent",
        "ObjectAIComponent", "CarrotAIComponent"};
    Field Runtime;
    CHECK(FieldOf(Slot::AIStatic, Bridge, "runtime_0x1188_y", Runtime) && Runtime.Derived &&
        Runtime.RuntimeDefault == UINT64_C(0x42200000));
    Blob Span;
    CHECK(Fresh(Slot::AIStatic, Bridge, RowVersion, Span));
    Path(Span, "BridgeFlexibleAIComponent.NeedColumnNum")->Bits = 7;
    Path(Span, "BridgeFlexibleAIComponent.BaseWallColType")->Bits = 1;
    Path(Span, "BridgeFlexibleAIComponent.bEnableAdjustNavLinkPos")->Bits = 1;
    CHECK(Encode(Slot::AIStatic, Bridge, Span, RowVersion, Bytes, Error));
    CHECK(Bytes.size() > 21 && Bytes[Bytes.size() - 21] == 7 && Bytes[Bytes.size() - 5] == 1 && Bytes.back() == 0);
    CHECK(Decode(Slot::AIStatic, Bridge, Bytes, RowVersion, Back, Error) && Back.Exact() &&
        Lines(Span) == Lines(Back));
    for (const std::uint64_t V : {UINT64_C(0x202203039), UINT64_C(0x20220303a), UINT64_C(0x202301059),
             UINT64_C(0x20230105a)})
    {
        Blob Old;
        CHECK(Fresh(Slot::AIStatic, Bridge, V, Old) && Path(Old, "BridgeFlexibleAIComponent.NeedColumnNum"));
        CHECK(bool(Path(Old, "BridgeFlexibleAIComponent.BaseWallColType")) == (V > UINT64_C(0x202203039)));
        CHECK(bool(Path(Old, "BridgeFlexibleAIComponent.bEnableAdjustNavLinkPos")) == (V > UINT64_C(0x202301059)));
    }
}

// Places and nav links the game's serializers take from the actor's components, filled by the plugin's
// P4PlacementFillNav.cpp kinds: each field names its kind and the component it reads, and an object whose only
// blockers were these fields has its AI blob written for a new placement.
static void NavFills()
{
    struct Case
    {
        Context C;
        const char* Field;
        const char* Fill;
        const char* Class;
        const char* Tag;
    };
    Context Fence, Geyser, NavBelt, Sprinkler;
    Fence.ComponentChain = {"FenceFallAIComponent", "ObjectAIComponent", "CarrotAIComponent"};
    Geyser.ComponentChain = {"GeyserAIComponent", "ObjectAIComponent", "CarrotAIComponent"};
    NavBelt.ComponentChain = {"ConveyorNavAIComponent", "ObjectAIComponent", "CarrotAIComponent"};
    Sprinkler.ComponentChain = {"SprinklerAIComponent", "ValveGimmickBaseAIComponent", "ObjectAIComponent",
        "CarrotAIComponent"};
    const Case Cases[] = {
        // The sound emitter's world place, zero without one (FenceFallAIComponent 0x014644a0).
        {Fence, "AkComponentLocation", "world_location_or_zero", "AkComponent", ""},
        // The first nav link component's links, its own points (0x01464890, GeyserAIComponent 0x01466d10).
        {Fence, "NavLinkComponent.Links", "nav_links", "NavLinkComponent", ""},
        {Geyser, "NavLinkComponent.Links", "nav_links", "NavLinkComponent", ""},
        // The child actor components tagged NavModifierA / B: their relative places (ConveyorNavAIComponent
        // 0x01453840); the nav link components tagged NavLinkA / B: world place and link ends (0x014543d0); the box
        // tagged Trigger: relative transform and scaled extent.
        {NavBelt, "NavModifierALocation", "relative_location", "ChildActorComponent", "NavModifierA"},
        {NavBelt, "NavModifierBLocation", "relative_location", "ChildActorComponent", "NavModifierB"},
        {NavBelt, "NavLinkA", "nav_link_place", "", "NavLinkA"},
        {NavBelt, "NavLinkB", "nav_link_place", "", "NavLinkB"},
        {NavBelt, "TriggerBox", "box_relative", "BoxComponent", "Trigger"},
        // The decal's world place (SprinklerAIComponent 0x0184e870).
        {Sprinkler, "decal_world_location", "world_location", "DecalComponent", ""},
    };
    for (const Case& One : Cases)
    {
        Field F;
        const bool Found = FieldOf(Slot::AIStatic, One.C, One.Field, F);
        CHECK(Found && F.Derived && !F.FromActor && F.Fill == One.Fill && F.FillClass == One.Class &&
            F.FillTag == One.Tag && F.FillName.empty());
        if (!Found || F.Fill != One.Fill)
            std::cerr << "nav fill " << One.Field << ": " << F.Fill << '\n';
    }
    for (const Context* C : {&Fence, &Geyser, &NavBelt, &Sprinkler})
        CHECK(Writable(Slot::AIStatic, *C, C->ComponentChain));
    // A flexible bridge's vector at its AI component's +0x1188 is the constructor's (0, 40, 0), which nothing changes
    // before the game writes it (0x018085c0): a constant, not a component's value.
    Context Bridge;
    Bridge.ComponentChain = {"BridgeFlexibleAIComponent", "BridgeAIComponent", "BuildObjectAIComponent",
        "ObjectAIComponent", "CarrotAIComponent"};
    Field X, Y, Z;
    CHECK(FieldOf(Slot::AIStatic, Bridge, "runtime_0x1188_x", X) && X.Derived && !X.FromActor && X.Fill.empty() &&
        X.RuntimeDefault == 0);
    CHECK(FieldOf(Slot::AIStatic, Bridge, "runtime_0x1188_y", Y) && Y.RuntimeDefault == UINT64_C(0x42200000));
    CHECK(FieldOf(Slot::AIStatic, Bridge, "runtime_0x1188_z", Z) && Z.RuntimeDefault == 0);
}

// The fields the game takes from an object's splines, boxes, trigger shape, crystals and height map name the filler
// that takes them the same way (the plugin's P4PlacementFillShapes.cpp), so the blobs that held them are written for
// a new placement. A slot whose part the game writes only when the actor has its component lists that layout first
// (a writer takes the first layout the actor fills).
static void ShapeFillers()
{
    const std::vector<std::string> Object = {"ObjectAIComponent", "CarrotAIComponent", "CarrotActorComponent",
        "ActorComponent", "Object"};
    const auto Ai = [&](const std::string& Class)
    {
        Context C;
        C.ComponentChain = {Class};
        C.ComponentChain.insert(C.ComponentChain.end(), Object.begin(), Object.end());
        return C;
    };
    const auto Actor = [](const std::vector<std::string>& Chain)
    {
        Context C;
        C.ActorChain = Chain;
        C.ActorChain.insert(C.ActorChain.end(), {"GActor", "Actor", "Object"});
        return C;
    };
    const auto Filled = [](Slot S, const Context& C, const std::string& Name, const std::string& Kind,
                            const std::string& Class, const std::string& Tag, int Variant = 0)
    {
        Field F;
        const bool Found = FieldOf(S, C, Name, F, Variant);
        CHECK(Found);
        if (!Found)
            return;
        CHECK(F.Derived && !F.FromActor);
        CHECK(F.Fill == Kind);
        CHECK(F.FillClass == Class && F.FillTag == Tag && F.FillName.empty());
    };
    // Splines: the points of the actor's first spline component.
    const Context Floor = Ai("MoveFloorAIComponent"), Push = Ai("PushGimmickAIComponent");
    Filled(Slot::AIStatic, Floor, "SplinePoints", "spline_points", "SplineComponent", "", 0);
    Filled(Slot::AIStatic, Floor, "SplinePoints", "spline_points", "SplineComponent", "", 1);
    Filled(Slot::AIStatic, Push, "SplinePoints", "spline_points", "SplineComponent", "", 1);
    const Context Route = Actor({"RouteSplineActor"});
    Filled(Slot::ActorStatic, Route, "spline_points", "spline_points", "SplineComponent", "");
    Filled(Slot::ActorStatic, Route, "RouteSplineComponent.AreaList", "component_property", "RouteSplineComponent", "");
    Filled(Slot::ActorStatic, Route, "RouteSplineComponent.JumpKeyList", "component_property", "RouteSplineComponent", "");
    const Context Placed = Actor({});
    Filled(Slot::NarrowSpaceBoxTriggerStatic, Placed, "SplineComponent.SplinePoints", "spline_points", "SplineComponent", "");
    // Boxes: the portal's box tagged Trigger, the nav mesh trigger's two boxes, the trigger door's search box.
    Filled(Slot::PortalTriggerStatic, Placed, "Trigger.BoxExtent", "tagged_box_extent", "BoxComponent", "Trigger");
    Filled(Slot::PortalTriggerStatic, Placed, "Trigger.WorldLocation", "tagged_box_location", "BoxComponent", "Trigger");
    const Context None;
    Filled(Slot::NavMeshTriggerStatic, None, "TriggerBox.BoxExtent", "nav_trigger_box_extent", "", "TriggerBox");
    Filled(Slot::NavMeshTriggerStatic, None, "NavBox.BoxExtent", "nav_trigger_box_extent", "", "NavBox");
    const Context Door = Ai("TriggerDoorAIComponent");
    Filled(Slot::AIStatic, Door, "SearchBox", "relative_box", "BoxComponent", "SearchBox");
    // An ambient sound's trigger shape and its extents; the extents the shape does not set keep their start values.
    for (const char* Name : {"runtime_0x250_shape", "runtime_0x254_box_extent_x", "runtime_0x258_box_extent_y",
             "runtime_0x25c_box_extent_z", "runtime_0x260_capsule_half_height", "runtime_0x264_capsule_radius",
             "runtime_0x268_sphere_radius"})
        Filled(Slot::CakTriggerStatic, None, Name, "trigger_shape", "", "Trigger");
    Field Radius;
    CHECK(FieldOf(Slot::CakTriggerStatic, None, "runtime_0x264_capsule_radius", Radius) &&
        Radius.RuntimeDefault == UINT64_C(0x41b00000));
    // A pit's terrain material and a crab's crystals.
    const Context Pit = Actor({"ExcavationActor"});
    Filled(Slot::ActorStatic, Pit, "drawer_terrain_material", "terrain_material", "HeightMapDrawerComponent", "");
    Context Crab;
    Crab.ComponentChain = {"KanitamaAIComponent", "TekiAIComponent", "CarrotAIComponent", "CarrotActorComponent",
        "ActorComponent", "Object"};
    Filled(Slot::AIDynamic, Crab, "CrystalComponent.CrystalParameters", "crystal_lives", "CrystalComponent", "");
    // A trampoline (Pikmin 4 1.1.1: UTrampolineAIComponent::SerializeStatic at 0x014a16d0, parameter at 0x014a1cc0;
    // verified against 1.1.1 code + 1.1.1/2.0.0 placement rows, 2.0.0 code not read): bHiddenTsubo (>0x202208179)
    // followed by an uncounted run of world locations for every component whose name starts with TargetLocation.
    Context Trampoline;
    Trampoline.ActorChain = {"GActor", "Actor", "Object"};
    Trampoline.ComponentChain = {"TrampolineAIComponent", "ObjectAIComponent", "CarrotAIComponent", "ActorComponent", "Object"};
    CHECK(Writable(Slot::AIStatic, Trampoline, Trampoline.ComponentChain));
    CHECK(Writable(Slot::AIDynamic, Trampoline, Trampoline.ComponentChain));
    Field Targets;
    CHECK(FieldOf(Slot::AIStatic, Trampoline, "target_locations", Targets) &&
        Targets.Fill == "world_locations_by_name_prefix" && Targets.FillName == "TargetLocation");
    {
        Context BaseObj;
        BaseObj.ActorChain = Trampoline.ActorChain;
        BaseObj.ComponentChain = {"ObjectAIComponent", "CarrotAIComponent", "ActorComponent", "Object"};
        Blob BaseBlob, OldB, B, Back;
        std::vector<std::uint8_t> BaseBytes, Bytes, Again;
        std::string Error;
        CHECK(Fresh(Slot::AIStatic, BaseObj, RowVersion, BaseBlob) &&
            Encode(Slot::AIStatic, BaseObj, BaseBlob, RowVersion, BaseBytes, Error));
        // Version gate: bHiddenTsubo is absent at or below 0x202208179.
        CHECK(Fresh(Slot::AIStatic, Trampoline, UINT64_C(0x202208179), OldB));
        CHECK(Path(OldB, "TrampolineAIParameter.bHiddenTsubo") == nullptr);
        // Round-trip 0, 1, 2, and 3 target locations in order.
        for (int Count = 0; Count <= 3; ++Count)
        {
            CHECK(Fresh(Slot::AIStatic, Trampoline, RowVersion, B));
            CHECK(Path(B, "TrampolineAIParameter.bHiddenTsubo") != nullptr);
            Path(B, "TrampolineAIParameter.bHiddenTsubo")->Bits = Count & 1;
            Value* Run = Path(B, "target_locations");
            CHECK(Run != nullptr);
            Run->Items.clear();
            for (int I = 0; I < Count; ++I)
            {
                Value Vec;
                Vec.Is = Kind::Vec;
                Vec.Words[0] = Value::FloatBits(-275.f + float(I) * 10.f);
                Vec.Words[1] = Value::FloatBits(-188.5f + float(I) * 100.f);
                Vec.Words[2] = Value::FloatBits(100.f - float(I) * 2.f);
                Run->Items.push_back(Vec);
            }
            CHECK(Encode(Slot::AIStatic, Trampoline, B, RowVersion, Bytes, Error) &&
                Bytes.size() == BaseBytes.size() + 4 + size_t(Count) * 12);
            CHECK(Decode(Slot::AIStatic, Trampoline, Bytes, RowVersion, Back, Error) && Back.Exact() &&
                Lines(Back) == Lines(B));
            CHECK(Encode(Slot::AIStatic, Trampoline, Back, RowVersion, Again, Error) && Again == Bytes);
        }
    }
    // Nothing else holds these blobs back: each is written for a new placement.
    CHECK(Writable(Slot::AIStatic, Floor, Floor.ComponentChain));
    CHECK(Writable(Slot::AIStatic, Push, Push.ComponentChain));
    CHECK(Writable(Slot::AIStatic, Door, Door.ComponentChain));
    CHECK(Writable(Slot::AIDynamic, Crab, Crab.ComponentChain));
    CHECK(Writable(Slot::ActorStatic, Route, Route.ActorChain));
    CHECK(Writable(Slot::ActorStatic, Pit, Pit.ActorChain));
    CHECK(Writable(Slot::PortalTriggerStatic, Placed, {"PortalTriggerComponent", "CarrotTriggerComponent"}));
    CHECK(Writable(Slot::NarrowSpaceBoxTriggerStatic, Placed, {"NarrowSpaceTriggerComponent", "CarrotTriggerComponent"}));
    CHECK(Writable(Slot::NavMeshTriggerStatic, None, {"NavMeshTriggerComponent", "CarrotTriggerComponent"}));
    CHECK(Writable(Slot::CakTriggerStatic, None, {"CakTriggerComponent", "CarrotTriggerComponent"}));
    // The layout with the part that needs a component comes first: a moving floor's nav links, a narrow space's
    // spline, a portal's trigger box.
    Field Got;
    CHECK(FieldOf(Slot::AIStatic, Floor, "PlacedActor.NavLink.Links", Got, 0));
    CHECK(!FieldOf(Slot::AIStatic, Floor, "PlacedActor.NavLink.Links", Got, 1));
    CHECK(FieldOf(Slot::PortalTriggerStatic, Placed, "Trigger.BoxExtent", Got, 0));
    CHECK(!FieldOf(Slot::PortalTriggerStatic, Placed, "Trigger.BoxExtent", Got, 1));
    CHECK(FieldOf(Slot::NarrowSpaceBoxTriggerStatic, Placed, "SplineComponent.SplinePoints", Got, 0));
    CHECK(!FieldOf(Slot::NarrowSpaceBoxTriggerStatic, Placed, "SplineComponent.SplinePoints", Got, 1));
}

static void FullCoverageLayouts()
{
    std::vector<std::uint8_t> Bytes, Again;
    std::string Error;
    Blob B, Back;
    auto RoundTrip = [&](Slot S, const Context& C, std::uint64_t V, int Variant = 0)
    {
        CHECK(Fresh(S, C, V, B, Variant));
        CHECK(Encode(S, C, B, V, Bytes, Error));
        CHECK(Decode(S, C, Bytes, V, Back, Error) && Back.Exact());
        CHECK(Encode(S, C, Back, V, Again, Error) && Again == Bytes);
        Blob Back2;
        CHECK(Decode(S, C, Again, V, Back2, Error) && Back2.Exact() && Lines(Back2) == Lines(Back));
    };

    // New component-filled gimmicks: Circulator, Wasurenagusa, MoveAssist, OoAshibaKinoko are all Writable.
    {
        Context Circ;
        Circ.ComponentChain = {"CirculatorAIComponent", "ObjectAIComponent", "CarrotAIComponent"};
        Circ.ComponentClasses = {"NavLinkComponent"};
        CHECK(Writable(Slot::AIStatic, Circ, Circ.ComponentChain));
        CHECK(Writable(Slot::AIDynamic, Circ, Circ.ComponentChain));
        Field F;
        CHECK(FieldOf(Slot::AIStatic, Circ, "NavLinkComponent.Links[0].Right", F, 0) &&
            F.Fill == "nav_link_first_right" && F.FillClass == "NavLinkComponent");
        CHECK(!FieldOf(Slot::AIStatic, Circ, "NavLinkComponent.Links[0].Right", F, 1));
        RoundTrip(Slot::AIStatic, Circ, RowVersion);
        RoundTrip(Slot::AIDynamic, Circ, RowVersion);
    }
    // Verified runtime defaults for newly added AI.Dynamic derived fields (1.1.1 NSO + 1.1.1/2.0.0 shipped rows).
    {
        Field F;
        Context Sticky;
        Sticky.ComponentChain = {"StickyFloorAIComponent", "ObjectAIComponent", "CarrotAIComponent"};
        CHECK(FieldOf(Slot::AIDynamic, Sticky, "runtime_0x3c", F) && F.RuntimeDefault == UINT64_C(0xffffffff));
        CHECK(FieldOf(Slot::AIDynamic, Sticky, "runtime_0x40", F) && F.RuntimeDefault == UINT64_C(0xffffffff));

        Context Tanebi;
        Tanebi.ComponentChain = {"TanebiStationAIComponent", "ObjectAIComponent", "CarrotAIComponent"};
        CHECK(FieldOf(Slot::AIDynamic, Tanebi, "runtime_0x28", F, 0) && F.RuntimeDefault == UINT64_C(0xffffffff));
        CHECK(FieldOf(Slot::AIDynamic, Tanebi, "runtime_0x28", F, 1) && F.RuntimeDefault == UINT64_C(0xffffffff));
        CHECK(FieldOf(Slot::AIDynamic, Tanebi, "Trigger_Hot", F, 0) && F.FillClass == "BoxComponent" &&
            F.FillTag == "Trigger" && F.FillName.empty());

        Context Ame;
        Ame.ComponentChain = {"AmeBozuAIComponent", "TekiAIComponent", "CarrotAIComponent"};
        CHECK(FieldOf(Slot::AIDynamic, Ame, "state_life", F) && F.RuntimeDefault == UINT64_C(0x44e10000));

        Context Chaser;
        Chaser.ComponentChain = {"ChaserAIComponent", "TekiAIComponent", "CarrotAIComponent"};
        CHECK(FieldOf(Slot::AIDynamic, Chaser, "state_life", F) && F.RuntimeDefault == UINT64_C(0x45dac000));

        Context Inu;
        Inu.ComponentChain = {"BossInu2AIComponent", "TekiAIComponent", "CarrotAIComponent"};
        for (const char* Name : {"state_flag_0", "state_flag_1", "state_flag_2", "state_flag_3", "phase", "prev_phase"})
            CHECK(FieldOf(Slot::AIDynamic, Inu, Name, F) && F.RuntimeDefault == 1);
    }
    {
        Context Was;
        Was.ComponentChain = {"WasurenagusaAIComponent", "ObjectAIComponent", "CarrotAIComponent"};
        Was.ComponentClasses = {"ArrowComponent"};
        CHECK(Writable(Slot::AIStatic, Was, Was.ComponentChain));
        CHECK(Writable(Slot::AIDynamic, Was, Was.ComponentChain));
        Field F;
        CHECK(FieldOf(Slot::AIStatic, Was, "Arrow.WorldTransform", F) && F.Fill == "world_transform" &&
            F.FillClass == "ArrowComponent");
        RoundTrip(Slot::AIStatic, Was, RowVersion);
        RoundTrip(Slot::AIDynamic, Was, RowVersion);
    }
    {
        Context Assist;
        Assist.ComponentChain = {"MoveAssistAIComponent", "CarrotAIComponent"};
        Assist.ComponentClasses = {"ArrowComponent"};
        CHECK(Writable(Slot::AIStatic, Assist, Assist.ComponentChain));
        Field F;
        CHECK(FieldOf(Slot::AIStatic, Assist, "Arrow.RelativeRotation", F) && F.Fill == "relative_rotation" &&
            F.FillClass == "ArrowComponent");
        RoundTrip(Slot::AIStatic, Assist, RowVersion);
    }
    {
        Context Kinoko;
        Kinoko.ComponentChain = {"OoAshibaKinokoAIComponent", "ObjectAIComponent", "CarrotAIComponent"};
        CHECK(Writable(Slot::AIStatic, Kinoko, Kinoko.ComponentChain));
        CHECK(Writable(Slot::AIDynamic, Kinoko, Kinoko.ComponentChain));
        Field P0, P1, Break;
        CHECK(FieldOf(Slot::AIStatic, Kinoko, "primitive_loc_0", P0) && P0.Fill == "oo_ashiba_kinoko_head_location" &&
            P0.FillTag == "NavBox");
        CHECK(FieldOf(Slot::AIStatic, Kinoko, "primitive_loc_1", P1) && P1.Fill == "oo_ashiba_kinoko_head_location" &&
            P1.FillTag == "Col_AF_Head");
        CHECK(FieldOf(Slot::AIStatic, Kinoko, "SM_Tsubo_Break.WorldTransform", Break) &&
            Break.Fill == "world_transform" && Break.FillTag == "SMTsuboBreak");
        RoundTrip(Slot::AIStatic, Kinoko, RowVersion);
        RoundTrip(Slot::AIDynamic, Kinoko, RowVersion);
    }
    // PressFloor: AI.Static is Writable; AI.Dynamic carries baked HMC heights/normals (FromActor -> refused for new).
    {
        Context Press;
        Press.ComponentChain = {"PressFloorAIComponent", "ObjectAIComponent", "CarrotAIComponent"};
        CHECK(Writable(Slot::AIStatic, Press, Press.ComponentChain));
        CHECK(!Writable(Slot::AIDynamic, Press, Press.ComponentChain));
        RoundTrip(Slot::AIStatic, Press, RowVersion);
        RoundTrip(Slot::AIDynamic, Press, RowVersion);
    }
    // GenericPoolActor, DokuNamekoSplineComponent, PanModokiHideAreaComponent, PopPlace.Static.
    {
        Context Pool;
        Pool.ActorChain = {"GenericPoolActor", "GActor"};
        CHECK(Writable(Slot::ActorStatic, Pool, Pool.ActorChain));
        CHECK(Fresh(Slot::ActorStatic, Pool, RowVersion, B));
        const Type* Arr = FieldType(Slot::ActorStatic, Pool, "GenericPoolActor.PoolParams");
        CHECK(Arr && Arr->Item);
        if (Arr && Arr->Item)
        {
            Value Item = EmptyOf(*Arr->Item, RowVersion);
            *Item.Find("SpawnActor") = NameFromUtf8("/Game/Test/GBubble.GBubble_C");
            Item.Find("PoolType")->Bits = 29;
            Item.Find("PoolNum")->Bits = 12;
            Path(B, "GenericPoolActor.PoolParams")->Items.push_back(Item);
        }
        CHECK(Encode(Slot::ActorStatic, Pool, B, RowVersion, Bytes, Error));
        CHECK(Decode(Slot::ActorStatic, Pool, Bytes, RowVersion, Back, Error) && Back.Exact() && Lines(Back) == Lines(B));
    }
    {
        Context DokuSpline;
        DokuSpline.ActorChain = {"RouteSplineActor", "GActor"};
        DokuSpline.ComponentClasses = {"DokuNamekoSplineComponent", "RouteSplineComponent", "SplineComponent"};
        CHECK(Writable(Slot::ActorStatic, DokuSpline, DokuSpline.ActorChain));
        RoundTrip(Slot::ActorStatic, DokuSpline, RowVersion);

        Context PanHide;
        PanHide.ActorChain = {"RouteSplineActor", "GActor"};
        PanHide.ComponentClasses = {"PanModokiHideAreaComponent", "RouteSplineComponent", "SplineComponent"};
        CHECK(!Writable(Slot::ActorStatic, PanHide, PanHide.ActorChain));
        CHECK(Fresh(Slot::ActorStatic, PanHide, RowVersion, B));
        const Type* HArr = FieldType(Slot::ActorStatic, PanHide, "PanModokiHideAreaComponent.HideAreaList");
        CHECK(HArr && HArr->Item);
        if (HArr && HArr->Item)
        {
            Value Item = EmptyOf(*HArr->Item, RowVersion);
            Item.Find("Key")->Bits = 1;
            Item.Find("bExcavation")->Bits = 1;
            *Item.Find("ExcavationMaterialParam.MI") = NameFromUtf8("/Game/Soil.Soil");
            *Item.Find("ExcavationMaterialParam.COL_MI") = NameFromUtf8("/Game/Col.Col");
            Value Tag;
            Tag.Is = Kind::I32;
            Tag.Bits = 0x80400002u;
            Item.Find("ExcavationMaterialParam.TerrainTagContainer")->Items.push_back(Tag);
            Path(B, "PanModokiHideAreaComponent.HideAreaList")->Items.push_back(Item);
        }
        CHECK(Encode(Slot::ActorStatic, PanHide, B, RowVersion, Bytes, Error));
        CHECK(Decode(Slot::ActorStatic, PanHide, Bytes, RowVersion, Back, Error) && Back.Exact() && Lines(Back) == Lines(B));
    }
    {
        Context Pop;
        Pop.OwnerChains[Slot::PopPlaceStatic] = {"PopPlaceComponent", "CarrotActorComponent"};
        CHECK(Writable(Slot::PopPlaceStatic, Pop, Pop.OwnerChains[Slot::PopPlaceStatic]));
        for (const std::uint64_t V : {UINT64_C(0x202303179), UINT64_C(0x20230317a), RowVersion})
        {
            CHECK(Fresh(Slot::PopPlaceStatic, Pop, V, B));
            CHECK(bool(Path(B, "DropParameter.bEnableFreezeBothDrop")) == (V > UINT64_C(0x202303179)));
            Path(B, "OtakaraAIParameter.bUseCrushDDB")->Bits = 1;
            Path(B, "OtakaraAIParameter.CrushDDBPoint")->Words[2] = Value::FloatBits(42.f);
            CHECK(Encode(Slot::PopPlaceStatic, Pop, B, V, Bytes, Error));
            CHECK(Decode(Slot::PopPlaceStatic, Pop, Bytes, V, Back, Error) && Back.Exact() && Lines(Back) == Lines(B));
        }
    }
    // FutakuchiAdultAIComponent: Variant 0 carries VacuumHalfHeight (FutakuchiAdult), Variant 1 omits it (Yuki).
    {
        Context Futa;
        Futa.ComponentChain = {"FutakuchiAdultAIComponent", "TekiAIComponent", "CarrotAIComponent"};
        CHECK(Writable(Slot::AIStatic, Futa, Futa.ComponentChain));
        Field Vac;
        CHECK(FieldOf(Slot::AIStatic, Futa, "FutakuchiAdultAIParameter.VacuumHalfHeight", Vac, 0) &&
            Vac.Fill == "futakuchi_vacuum_half_height");
        CHECK(!FieldOf(Slot::AIStatic, Futa, "FutakuchiAdultAIParameter.VacuumHalfHeight", Vac, 1));
        RoundTrip(Slot::AIStatic, Futa, RowVersion, 0);
        RoundTrip(Slot::AIStatic, Futa, RowVersion, 1);
    }
    // Representative Batch 3 enemy/boss chains & dynamic states.
    const std::vector<std::pair<Slot, std::vector<std::string>>> Enemies = {
        {Slot::AIStatic, {"HageDamagumoAIComponent", "DamagumoBaseAIComponent", "TekiAIComponent", "CarrotAIComponent"}},
        {Slot::AIStatic, {"DamagumoCannonAIComponent", "DamagumoBaseAIComponent", "TekiAIComponent", "CarrotAIComponent"}},
        {Slot::AIDynamic, {"DiscoDamagumoAIComponent", "DamagumoBaseAIComponent", "TekiAIComponent", "CarrotAIComponent"}},
        {Slot::AIStatic, {"AmeBozuAIComponent", "TekiAIComponent", "CarrotAIComponent"}},
        {Slot::AIDynamic, {"AmeBozuAIComponent", "TekiAIComponent", "CarrotAIComponent"}},
        {Slot::AIStatic, {"DodoroEggAIComponent", "TekiAIComponent", "CarrotAIComponent"}},
        {Slot::AIDynamic, {"DodoroEggAIComponent", "TekiAIComponent", "CarrotAIComponent"}},
        {Slot::AIStatic, {"BigChappyAIComponent", "ChappyBaseAIComponent", "TekiAIComponent", "CarrotAIComponent"}},
        {Slot::AIDynamic, {"BigChappyAIComponent", "ChappyBaseAIComponent", "TekiAIComponent", "CarrotAIComponent"}},
        {Slot::AIStatic, {"BigKingChappyAIComponent", "KingChappyBaseAIComponent", "TekiAIComponent", "CarrotAIComponent"}},
        {Slot::AIStatic, {"PanModokiAIComponent", "PanModokiBaseAIComponent", "TekiAIComponent", "CarrotAIComponent"}},
        {Slot::AIStatic, {"YamashinjuAIComponent", "TekiAIComponent", "CarrotAIComponent"}},
        {Slot::AIStatic, {"YukimushiAIComponent", "TekiAIComponent", "CarrotAIComponent"}},
        {Slot::AIDynamic, {"YukimushiAIComponent", "TekiAIComponent", "CarrotAIComponent"}},
        {Slot::AIDynamic, {"BossInu2AIComponent", "TekiAIComponent", "CarrotAIComponent"}},
        {Slot::AIDynamic, {"ChaserAIComponent", "TekiAIComponent", "CarrotAIComponent"}},
        {Slot::AIDynamic, {"DokuNamekoAIComponent", "BokeNamekoAIComponent", "TekiAIComponent", "CarrotAIComponent"}},
        {Slot::AIStatic, {"SaraiAIComponent", "TekiAIComponent", "CarrotAIComponent"}},
        {Slot::AIStatic, {"FireChappyAIComponent", "AttributeChappyAIComponent", "ChappyBaseAIComponent", "TekiAIComponent", "CarrotAIComponent"}},
        {Slot::AIStatic, {"NumaSuitoriAIComponent", "TekiAIComponent", "CarrotAIComponent"}},
    };
    for (const auto& Entry : Enemies)
    {
        Context C;
        C.ComponentChain = Entry.second;
        CHECK(Writable(Entry.first, C, C.ComponentChain));
        RoundTrip(Entry.first, C, RowVersion);
    }
}

int main(int Count, char** Args)
{
    if (Count == 4 && std::string(Args[1]) == "--layouts")
        return DescribeLayouts(Args[2], Args[3]);
    Own();
    CompleteOwners();
    NavFills();
    Gimmicks();
    People();
    SpawnersAndTriggers();
    ShapeFillers();
    ComponentsOfTheActor();
    FullCoverageLayouts();
    if (Failures)
    {
        std::cout << Failures << " failures\n";
        return 1;
    }
    std::cout << "own checks passed\n";
    return Count > 1 ? Stock(Args[1], Count > 2 ? Args[2] : nullptr) : 0;
}
