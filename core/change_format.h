#pragma once
// Portable unified change format, serializer, transaction diff engine, and live asset path versioning.
// Shared by Kadan's generic live bridge and its mod manifest exporter.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <locale>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace P4MapKit { namespace Changes {

inline std::string QuoteJson(const std::string& Text)
{
    static const char Hex[] = "0123456789abcdef";
    std::string Out;
    Out.reserve(Text.size() + 2);
    Out += '"';
    for (unsigned char C : Text)
    {
        if (C == '"' || C == '\\')
        {
            Out += '\\';
            Out += char(C);
        }
        else if (C == '\b') Out += "\\b";
        else if (C == '\f') Out += "\\f";
        else if (C == '\n') Out += "\\n";
        else if (C == '\r') Out += "\\r";
        else if (C == '\t') Out += "\\t";
        else if (C < 32)
        {
            Out += "\\u00";
            Out += Hex[C >> 4];
            Out += Hex[C & 15];
        }
        else
        {
            Out += char(C);
        }
    }
    Out += '"';
    return Out;
}

inline std::string FormatNumber(double Value)
{
    if (!std::isfinite(Value)) return "0";
    if (Value == 0.0) return "0"; // normalize -0.0
    std::ostringstream Out;
    Out.imbue(std::locale::classic());
    Out << std::setprecision(15) << Value;
    return Out.str();
}

struct ChangeValue
{
    enum class Kind : std::uint8_t { Null, Bool, Int, Number, String, Array, Object };
    Kind Type = Kind::Null;
    bool BoolVal = false;
    std::int64_t IntVal = 0;
    double NumVal = 0.0;
    std::string StrVal;
    std::vector<ChangeValue> ArrayVal;
    std::map<std::string, ChangeValue> ObjectVal;

    static ChangeValue Null() { return ChangeValue{}; }
    static ChangeValue Bool(bool V) { ChangeValue R; R.Type = Kind::Bool; R.BoolVal = V; return R; }
    static ChangeValue Int(std::int64_t V) { ChangeValue R; R.Type = Kind::Int; R.IntVal = V; return R; }
    static ChangeValue Number(double V) { ChangeValue R; R.Type = Kind::Number; R.NumVal = V; return R; }
    static ChangeValue String(std::string V) { ChangeValue R; R.Type = Kind::String; R.StrVal = std::move(V); return R; }
    static ChangeValue Array(std::vector<ChangeValue> V = {})
    {
        ChangeValue R;
        R.Type = Kind::Array;
        R.ArrayVal = std::move(V);
        return R;
    }
    static ChangeValue Object(std::map<std::string, ChangeValue> V = {})
    {
        ChangeValue R;
        R.Type = Kind::Object;
        R.ObjectVal = std::move(V);
        return R;
    }
    static ChangeValue Vec3(double X, double Y, double Z)
    {
        return Object({{"X", Number(X)}, {"Y", Number(Y)}, {"Z", Number(Z)}});
    }
    static ChangeValue Rotator(double Pitch, double Yaw, double Roll)
    {
        return Object({{"Pitch", Number(Pitch)}, {"Yaw", Number(Yaw)}, {"Roll", Number(Roll)}});
    }
    static ChangeValue LinearColor(double R, double G, double B, double A = 1.0)
    {
        return Object({{"R", Number(R)}, {"G", Number(G)}, {"B", Number(B)}, {"A", Number(A)}});
    }

    bool operator==(const ChangeValue& Other) const
    {
        if (Type != Other.Type) return false;
        switch (Type)
        {
        case Kind::Null: return true;
        case Kind::Bool: return BoolVal == Other.BoolVal;
        case Kind::Int: return IntVal == Other.IntVal;
        case Kind::Number: return std::fabs(NumVal - Other.NumVal) <= 1e-6;
        case Kind::String: return StrVal == Other.StrVal;
        case Kind::Array: return ArrayVal == Other.ArrayVal;
        case Kind::Object: return ObjectVal == Other.ObjectVal;
        }
        return false;
    }
    bool operator!=(const ChangeValue& Other) const { return !(*this == Other); }

    std::string ToJson() const
    {
        switch (Type)
        {
        case Kind::Null: return "null";
        case Kind::Bool: return BoolVal ? "true" : "false";
        case Kind::Int: return std::to_string(IntVal);
        case Kind::Number: return FormatNumber(NumVal);
        case Kind::String: return QuoteJson(StrVal);
        case Kind::Array:
        {
            std::string Out = "[";
            for (std::size_t I = 0; I < ArrayVal.size(); ++I)
            {
                if (I) Out += ',';
                Out += ArrayVal[I].ToJson();
            }
            Out += ']';
            return Out;
        }
        case Kind::Object:
        {
            std::string Out = "{";
            bool First = true;
            for (const auto& Pair : ObjectVal)
            {
                if (!First) Out += ',';
                First = false;
                Out += QuoteJson(Pair.first) + ':' + Pair.second.ToJson();
            }
            Out += '}';
            return Out;
        }
        }
        return "null";
    }
};

struct ChangeTarget
{
    enum class Kind : std::uint8_t
    {
        None,
        LevelActor,
        Component,
        Class,
        Added,
        PlacementRow,
        TableRow,
        TextEntry,
        Schedule,
    };
    Kind Type = Kind::None;
    std::string Map;
    std::string Level;      // empty for persistent level
    std::string Actor;
    std::string Component;  // object name (e.g. StaticMeshComponent0)
    std::string Mode;       // optional: "story", "night", "olimar"
    std::string ClassPath;
    std::string AddedName;
    std::string Placements; // placement list package path
    std::string Row;        // placement ID (decimal string) or DataTable row name
    std::string Table;      // DataTable asset path
    std::string TextTable;
    std::string TextKey;

    static ChangeTarget LevelActor(std::string InMap, std::string InLevel, std::string InActor, std::string InMode = {})
    {
        ChangeTarget T;
        T.Type = Kind::LevelActor;
        T.Map = std::move(InMap);
        T.Level = std::move(InLevel);
        T.Actor = std::move(InActor);
        T.Mode = std::move(InMode);
        return T;
    }
    static ChangeTarget ActorComponent(
        std::string InMap, std::string InLevel, std::string InActor, std::string InComponent, std::string InMode = {})
    {
        ChangeTarget T;
        T.Type = Kind::Component;
        T.Map = std::move(InMap);
        T.Level = std::move(InLevel);
        T.Actor = std::move(InActor);
        T.Component = std::move(InComponent);
        T.Mode = std::move(InMode);
        return T;
    }
    static ChangeTarget ByClass(std::string InClassPath)
    {
        ChangeTarget T;
        T.Type = Kind::Class;
        T.ClassPath = std::move(InClassPath);
        return T;
    }
    static ChangeTarget ByAdded(std::string InName, std::string InComponent = {})
    {
        ChangeTarget T;
        T.Type = Kind::Added;
        T.AddedName = std::move(InName);
        T.Component = std::move(InComponent);
        return T;
    }
    static ChangeTarget Placement(std::string InList, std::string InRowId, std::string InMap = {}, std::string InMode = {})
    {
        ChangeTarget T;
        T.Type = Kind::PlacementRow;
        T.Placements = std::move(InList);
        T.Row = std::move(InRowId);
        T.Map = std::move(InMap);
        T.Mode = std::move(InMode);
        return T;
    }
    static ChangeTarget DataTableRow(std::string InTable, std::string InRow)
    {
        ChangeTarget T;
        T.Type = Kind::TableRow;
        T.Table = std::move(InTable);
        T.Row = std::move(InRow);
        return T;
    }
    static ChangeTarget Text(std::string InTable, std::string InKey)
    {
        ChangeTarget T;
        T.Type = Kind::TextEntry;
        T.TextTable = std::move(InTable);
        T.TextKey = std::move(InKey);
        return T;
    }
    static ChangeTarget AcademySchedule()
    {
        ChangeTarget T;
        T.Type = Kind::Schedule;
        return T;
    }

    bool Empty() const { return Type == Kind::None; }

    std::string ToJson() const
    {
        std::map<std::string, ChangeValue> Obj;
        switch (Type)
        {
        case Kind::None:
            return "{}";
        case Kind::LevelActor:
            Obj["map"] = ChangeValue::String(Map);
            if (!Level.empty()) Obj["level"] = ChangeValue::String(Level);
            if (!Actor.empty()) Obj["actor"] = ChangeValue::String(Actor);
            if (!Mode.empty()) Obj["mode"] = ChangeValue::String(Mode);
            break;
        case Kind::Component:
            Obj["map"] = ChangeValue::String(Map);
            if (!Level.empty()) Obj["level"] = ChangeValue::String(Level);
            Obj["actor"] = ChangeValue::String(Actor);
            Obj["component"] = ChangeValue::String(Component);
            if (!Mode.empty()) Obj["mode"] = ChangeValue::String(Mode);
            break;
        case Kind::Class:
            Obj["class"] = ChangeValue::String(ClassPath);
            break;
        case Kind::Added:
            Obj["added"] = ChangeValue::String(AddedName);
            if (!Component.empty()) Obj["component"] = ChangeValue::String(Component);
            break;
        case Kind::PlacementRow:
            Obj["placements"] = ChangeValue::String(Placements);
            Obj["row"] = ChangeValue::String(Row);
            if (!Map.empty()) Obj["map"] = ChangeValue::String(Map);
            if (!Mode.empty()) Obj["mode"] = ChangeValue::String(Mode);
            break;
        case Kind::TableRow:
            Obj["table"] = ChangeValue::String(Table);
            Obj["row"] = ChangeValue::String(Row);
            break;
        case Kind::TextEntry:
            Obj["text"] = ChangeValue::String(TextTable);
            Obj["key"] = ChangeValue::String(TextKey);
            break;
        case Kind::Schedule:
            Obj["schedule"] = ChangeValue::String("academy");
            break;
        }
        return ChangeValue::Object(std::move(Obj)).ToJson();
    }
};

struct AttachSpec
{
    std::string Parent;
    std::string Socket;
    bool Empty() const { return Parent.empty(); }
    ChangeValue ToValue() const
    {
        std::map<std::string, ChangeValue> Obj;
        Obj["parent"] = ChangeValue::String(Parent);
        if (!Socket.empty()) Obj["socket"] = ChangeValue::String(Socket);
        return ChangeValue::Object(std::move(Obj));
    }
};

struct AddEntry
{
    std::string Name;
    std::string Kind; // "actor", "component", "level", "map", "stage", "cave", "content", "navigation", "placements", "ai", "table_row", "shaders", "sound_bank"
    std::string ClassPath;
    ChangeTarget To;
    AttachSpec Attach;
    std::map<std::string, ChangeValue> Set;
    std::map<std::string, ChangeValue> Extra; // target-specific fields (world, scene, file, from, etc.)

    std::string ToJson() const
    {
        std::string Out = "{";
        bool First = true;
        auto Field = [&](const std::string& K, const std::string& RawJson)
        {
            if (!First) Out += ',';
            First = false;
            Out += QuoteJson(K) + ':' + RawJson;
        };
        Field("kind", QuoteJson(Kind));
        if (!ClassPath.empty()) Field("class", QuoteJson(ClassPath));
        if (!To.Empty()) Field("to", To.ToJson());
        if (!Attach.Empty()) Field("attach", Attach.ToValue().ToJson());
        for (const auto& KV : Extra) Field(KV.first, KV.second.ToJson());
        if (!Set.empty()) Field("set", ChangeValue::Object(Set).ToJson());
        Out += '}';
        return Out;
    }
};

struct ChangeEntry
{
    ChangeTarget Target;
    bool Remove = false;
    AttachSpec Attach;
    bool HasTextValue = false;
    std::string TextValue;
    std::map<std::string, ChangeValue> Set;
    std::map<std::string, ChangeValue> Extra;

    std::string ToJson() const
    {
        std::string Out = "{\"target\":" + Target.ToJson();
        if (Remove) Out += ",\"remove\":true";
        if (!Attach.Empty()) Out += ",\"attach\":" + Attach.ToValue().ToJson();
        if (HasTextValue) Out += ",\"value\":" + QuoteJson(TextValue);
        for (const auto& KV : Extra) Out += ',' + QuoteJson(KV.first) + ':' + KV.second.ToJson();
        if (!Set.empty()) Out += ",\"set\":" + ChangeValue::Object(Set).ToJson();
        Out += '}';
        return Out;
    }
};

struct ChangeDocument
{
    std::vector<AddEntry> Adds;
    std::vector<ChangeEntry> Changes;

    bool Empty() const { return Adds.empty() && Changes.empty(); }

    std::string ToJson() const
    {
        std::string Out = "{";
        bool First = true;
        if (!Adds.empty())
        {
            First = false;
            Out += "\"add\":{";
            for (std::size_t I = 0; I < Adds.size(); ++I)
            {
                if (I) Out += ',';
                Out += QuoteJson(Adds[I].Name) + ':' + Adds[I].ToJson();
            }
            Out += '}';
        }
        if (!Changes.empty())
        {
            if (!First) Out += ',';
            Out += "\"change\":[";
            for (std::size_t I = 0; I < Changes.size(); ++I)
            {
                if (I) Out += ',';
                Out += Changes[I].ToJson();
            }
            Out += ']';
        }
        Out += '}';
        return Out;
    }
};

// Rewrites any source asset paths inside a ChangeValue using the live alias map.
inline void RewritePathsInValue(ChangeValue& Value, const std::map<std::string, std::string>& Aliases)
{
    if (Aliases.empty()) return;
    if (Value.Type == ChangeValue::Kind::String)
    {
        const auto It = Aliases.find(Value.StrVal);
        if (It != Aliases.end()) Value.StrVal = It->second;
    }
    else if (Value.Type == ChangeValue::Kind::Array)
    {
        for (auto& Item : Value.ArrayVal) RewritePathsInValue(Item, Aliases);
    }
    else if (Value.Type == ChangeValue::Kind::Object)
    {
        for (auto& Pair : Value.ObjectVal) RewritePathsInValue(Pair.second, Aliases);
    }
}

inline void RewritePathsInDocument(ChangeDocument& Doc, const std::map<std::string, std::string>& Aliases)
{
    if (Aliases.empty()) return;
    for (auto& Add : Doc.Adds)
    {
        const auto It = Aliases.find(Add.ClassPath);
        if (It != Aliases.end()) Add.ClassPath = It->second;
        for (auto& KV : Add.Set) RewritePathsInValue(KV.second, Aliases);
        for (auto& KV : Add.Extra) RewritePathsInValue(KV.second, Aliases);
    }
    for (auto& Ch : Doc.Changes)
    {
        for (auto& KV : Ch.Set) RewritePathsInValue(KV.second, Aliases);
        for (auto& KV : Ch.Extra) RewritePathsInValue(KV.second, Aliases);
    }
}

// Tracks versioned live package paths (/Game/Mods/_live/<mod>/<asset>_vN) so live cooks
// never collide with already-mounted packages while exports always use canonical paths.
class LiveAssetRegistry
{
public:
    explicit LiveAssetRegistry(std::string InModSlug = "preview") : ModSlug(std::move(InModSlug)) {}

    std::string NextVersionedPackage(const std::string& SourcePackage)
    {
        const std::uint32_t Version = ++Versions[SourcePackage];
        std::string Leaf = SourcePackage;
        const auto Slash = Leaf.rfind('/');
        if (Slash != std::string::npos) Leaf = Leaf.substr(Slash + 1);
        std::string Dest = "/Game/Mods/_live/" + ModSlug + "/" + Leaf + "_v" + std::to_string(Version);
        CurrentPackage[SourcePackage] = Dest;
        return Dest;
    }

    void RegisterObjectAlias(const std::string& SourceObjectPath, const std::string& LiveObjectPath)
    {
        Aliases[SourceObjectPath] = LiveObjectPath;
    }

    const std::map<std::string, std::string>& ObjectAliases() const { return Aliases; }

    std::uint32_t VersionOf(const std::string& SourcePackage) const
    {
        const auto It = Versions.find(SourcePackage);
        return It == Versions.end() ? 0 : It->second;
    }

    void Clear()
    {
        Versions.clear();
        CurrentPackage.clear();
        Aliases.clear();
    }

private:
    std::string ModSlug;
    std::map<std::string, std::uint32_t> Versions;
    std::map<std::string, std::string> CurrentPackage;
    std::map<std::string, std::string> Aliases;
};

// ---- Generic State Snapshot & Transaction Diff Engine ----------------------------------------------

struct ComponentSnapshot
{
    std::string ObjectName;
    std::string ClassPath;
    std::string AttachParent;
    std::string AttachSocket;
    std::map<std::string, ChangeValue> Properties;
};

struct ActorSnapshot
{
    std::string Key;          // unique editor identity key
    bool IsAdded = false;     // true if created in editor session (targeted via {"added": AddedName})
    std::string AddedName;    // name assigned in "add" when IsAdded == true
    std::string Map;
    std::string Level;        // empty for persistent level
    std::string ActorName;
    std::string PlacementList;
    std::string PlacementRow; // non-empty for placement-driven gameplay objects
    std::string ClassPath;
    std::map<std::string, ChangeValue> Properties;
    std::map<std::string, ComponentSnapshot> Components;

    ChangeTarget Target() const
    {
        if (!PlacementList.empty() && !PlacementRow.empty())
            return ChangeTarget::Placement(PlacementList, PlacementRow, Map);
        if (IsAdded) return ChangeTarget::ByAdded(AddedName);
        return ChangeTarget::LevelActor(Map, Level, ActorName);
    }

    ChangeTarget ComponentTarget(const std::string& CompName) const
    {
        if (IsAdded) return ChangeTarget::ByAdded(AddedName, CompName);
        return ChangeTarget::ActorComponent(Map, Level, ActorName, CompName);
    }
};

// Compares two world snapshots (Before -> After) and produces the minimal unified ChangeDocument.
class LiveStateTracker
{
public:
    void SetBaseline(std::map<std::string, ActorSnapshot> Initial)
    {
        LastSent = std::move(Initial);
    }

    const std::map<std::string, ActorSnapshot>& Current() const { return LastSent; }

    std::string AllocateAddName(const std::string& Prefix)
    {
        return Prefix + "_" + std::to_string(++NextAddSeq);
    }

    // Computes differences from LastSent -> Next and commits Next as LastSent.
    ChangeDocument DiffAndCommit(const std::map<std::string, ActorSnapshot>& Next)
    {
        ChangeDocument Doc = ComputeDiff(LastSent, Next);
        LastSent = Next;
        return Doc;
    }

    // Computes differences for a single actor without replacing unrelated actors in LastSent.
    ChangeDocument DiffSingleActor(const ActorSnapshot& NextActor, bool Commit = true)
    {
        ChangeDocument Doc;
        const auto It = LastSent.find(NextActor.Key);
        if (It == LastSent.end())
        {
            EmitAddedActor(NextActor, Doc);
        }
        else
        {
            EmitActorChanges(It->second, NextActor, Doc);
        }
        if (Commit) LastSent[NextActor.Key] = NextActor;
        return Doc;
    }

    static ChangeDocument ComputeDiff(
        const std::map<std::string, ActorSnapshot>& Before,
        const std::map<std::string, ActorSnapshot>& After)
    {
        ChangeDocument Doc;
        // 1. Deleted actors
        for (const auto& Pair : Before)
        {
            if (After.find(Pair.first) == After.end())
            {
                ChangeEntry Rm;
                Rm.Target = Pair.second.Target();
                Rm.Remove = true;
                Doc.Changes.push_back(std::move(Rm));
            }
        }
        // 2. Added and modified actors
        for (const auto& Pair : After)
        {
            const auto Prev = Before.find(Pair.first);
            if (Prev == Before.end())
            {
                EmitAddedActor(Pair.second, Doc);
            }
            else
            {
                EmitActorChanges(Prev->second, Pair.second, Doc);
            }
        }
        return Doc;
    }

    void Reset()
    {
        LastSent.clear();
        NextAddSeq = 0;
    }

private:
    static void EmitAddedActor(const ActorSnapshot& Actor, ChangeDocument& Doc)
    {
        AddEntry Add;
        Add.Name = Actor.AddedName.empty() ? Actor.Key : Actor.AddedName;
        Add.Kind = "actor";
        Add.ClassPath = Actor.ClassPath;
        Add.Set = Actor.Properties;
        // Fold root component transform/properties into actor add via dotted paths if present.
        for (const auto& CompPair : Actor.Components)
        {
            const auto& Comp = CompPair.second;
            for (const auto& Prop : Comp.Properties)
                Add.Set[Comp.ObjectName + "." + Prop.first] = Prop.second;
        }
        Doc.Adds.push_back(std::move(Add));
    }

    static void EmitActorChanges(const ActorSnapshot& Before, const ActorSnapshot& After, ChangeDocument& Doc)
    {
        // Actor-level property changes
        std::map<std::string, ChangeValue> ActorSet;
        for (const auto& Prop : After.Properties)
        {
            const auto Prev = Before.Properties.find(Prop.first);
            if (Prev == Before.Properties.end() || Prev->second != Prop.second)
                ActorSet[Prop.first] = Prop.second;
        }
        if (!ActorSet.empty())
        {
            ChangeEntry Ch;
            Ch.Target = After.Target();
            Ch.Set = std::move(ActorSet);
            Doc.Changes.push_back(std::move(Ch));
        }

        // Deleted components
        for (const auto& CompPair : Before.Components)
        {
            if (After.Components.find(CompPair.first) == After.Components.end())
            {
                ChangeEntry Rm;
                Rm.Target = After.ComponentTarget(CompPair.first);
                Rm.Remove = true;
                Doc.Changes.push_back(std::move(Rm));
            }
        }

        // Added or modified components
        for (const auto& CompPair : After.Components)
        {
            const auto& Comp = CompPair.second;
            const auto PrevIt = Before.Components.find(CompPair.first);
            if (PrevIt == Before.Components.end())
            {
                AddEntry Add;
                Add.Name = (After.IsAdded ? After.AddedName : After.ActorName) + "__" + Comp.ObjectName;
                Add.Kind = "component";
                Add.ClassPath = Comp.ClassPath;
                Add.To = After.Target();
                Add.Attach.Parent = Comp.AttachParent;
                Add.Attach.Socket = Comp.AttachSocket;
                Add.Set = Comp.Properties;
                Doc.Adds.push_back(std::move(Add));
            }
            else
            {
                const auto& Prev = PrevIt->second;
                std::map<std::string, ChangeValue> CompSet;
                for (const auto& Prop : Comp.Properties)
                {
                    const auto OldProp = Prev.Properties.find(Prop.first);
                    if (OldProp == Prev.Properties.end() || OldProp->second != Prop.second)
                        CompSet[Prop.first] = Prop.second;
                }
                const bool AttachChanged =
                    (Comp.AttachParent != Prev.AttachParent || Comp.AttachSocket != Prev.AttachSocket) &&
                    !Comp.AttachParent.empty();
                if (!CompSet.empty() || AttachChanged)
                {
                    ChangeEntry Ch;
                    Ch.Target = After.ComponentTarget(Comp.ObjectName);
                    if (AttachChanged)
                    {
                        Ch.Attach.Parent = Comp.AttachParent;
                        Ch.Attach.Socket = Comp.AttachSocket;
                    }
                    Ch.Set = std::move(CompSet);
                    Doc.Changes.push_back(std::move(Ch));
                }
            }
        }
    }

    std::map<std::string, ActorSnapshot> LastSent;
    std::uint64_t NextAddSeq = 0;
};

// Tracks live editor transactions by ID so Undo withdraws a transaction's change batch
// and Redo re-applies the exact same ChangeDocument cleanly.
class TransactionLedger
{
public:
    struct Record
    {
        std::string TxId;
        std::string Json;
        std::string BatchHandle; // "@change_set:N" returned by Tsuchi
        bool Active = false;
    };

    void RecordApplied(const std::string& TxId, const std::string& Json, const std::string& BatchHandle)
    {
        for (auto& R : Records)
        {
            if (R.TxId == TxId)
            {
                R.Json = Json;
                R.BatchHandle = BatchHandle;
                R.Active = true;
                return;
            }
        }
        Records.push_back(Record{TxId, Json, BatchHandle, true});
    }

    // Marks the transaction inactive on Undo and returns its BatchHandle (empty if not active).
    std::string MarkUndone(const std::string& TxId)
    {
        for (auto& R : Records)
        {
            if (R.TxId == TxId && R.Active)
            {
                R.Active = false;
                std::string Handle = R.BatchHandle;
                R.BatchHandle.clear();
                return Handle;
            }
        }
        return {};
    }

    // Looks up an inactive transaction for Redo and returns its JSON (empty if unknown/already active).
    std::string JsonForRedo(const std::string& TxId) const
    {
        for (const auto& R : Records)
            if (R.TxId == TxId && !R.Active) return R.Json;
        return {};
    }

    std::vector<std::string> ActiveHandles() const
    {
        std::vector<std::string> Out;
        for (const auto& R : Records)
            if (R.Active && !R.BatchHandle.empty()) Out.push_back(R.BatchHandle);
        return Out;
    }

    void Clear() { Records.clear(); }

private:
    std::vector<Record> Records;
};

}} // namespace P4MapKit::Changes
