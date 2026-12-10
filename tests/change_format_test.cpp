#include "change_format.h"
#include <cassert>
#include <cstdio>

using namespace P4MapKit::Changes;

int main()
{
    // 1. JSON serialization of values, targets, adds, and changes
    {
        ChangeDocument Doc;
        AddEntry Glow;
        Glow.Name = "glow";
        Glow.Kind = "component";
        Glow.ClassPath = "/Script/Engine.PointLightComponent";
        Glow.To = ChangeTarget::LevelActor("/Game/Carrot4/Maps/Cave000_F00_P", "Cave000_F00_GameArea", "CMA_T02_CP_1x1_3");
        Glow.Attach = {"StaticMeshComponent0", ""};
        Glow.Set["Intensity"] = ChangeValue::Number(5000.0);
        Glow.Set["RelativeLocation"] = ChangeValue::Vec3(0, 0, 120);
        Doc.Adds.push_back(Glow);

        ChangeEntry Ch;
        Ch.Target = ChangeTarget::ActorComponent(
            "/Game/Carrot4/Maps/Cave000_F00_P", "Cave000_F00_GameArea", "CMA_T02_CP_1x1_3", "StaticMeshComponent0");
        Ch.Set["OverrideMaterials"] = ChangeValue::Array({ChangeValue::Null(), ChangeValue::String("/Game/Mods/m/M_Test.M_Test")});
        Ch.Set["MaterialParameters[0].Scalar.Roughness"] = ChangeValue::Number(0.25);
        Doc.Changes.push_back(Ch);

        const std::string Json = Doc.ToJson();
        assert(Json.find("\"add\":{\"glow\":{") != std::string::npos);
        assert(Json.find("\"kind\":\"component\"") != std::string::npos);
        assert(Json.find("\"OverrideMaterials\":[null,\"/Game/Mods/m/M_Test.M_Test\"]") != std::string::npos);
        assert(Json.find("\"MaterialParameters[0].Scalar.Roughness\":0.25") != std::string::npos);
    }

    // 2. State diff engine: actor move/property change, component add/attach/remove, actor add/remove
    {
        LiveStateTracker Tracker;
        std::map<std::string, ActorSnapshot> Base;
        ActorSnapshot A1;
        A1.Key = "level:CMA_T02_CP_1x1_3";
        A1.Map = "/Game/Carrot4/Maps/Cave000_F00_P";
        A1.Level = "Cave000_F00_GameArea";
        A1.ActorName = "CMA_T02_CP_1x1_3";
        A1.ClassPath = "/Script/Engine.StaticMeshActor";
        A1.Properties["CustomTimeDilation"] = ChangeValue::Number(1.0);
        ComponentSnapshot Root;
        Root.ObjectName = "StaticMeshComponent0";
        Root.ClassPath = "/Script/Engine.StaticMeshComponent";
        Root.Properties["RelativeLocation"] = ChangeValue::Vec3(10, 20, 30);
        A1.Components[Root.ObjectName] = Root;
        Base[A1.Key] = A1;

        ActorSnapshot Placement;
        Placement.Key = "placement:17179869268";
        Placement.Map = "/Game/Carrot4/Maps/Cave000_F00_P";
        Placement.PlacementList = "/Game/Carrot4/Maps/AP_Cave000";
        Placement.PlacementRow = "17179869268";
        Placement.Properties["RelativeLocation"] = ChangeValue::Vec3(100, 200, 0);
        Base[Placement.Key] = Placement;

        Tracker.SetBaseline(Base);

        // Next state: move A1, add PointLight component to A1, remove placement, spawn a new actor
        auto Next = Base;
        Next[A1.Key].Components["StaticMeshComponent0"].Properties["RelativeLocation"] = ChangeValue::Vec3(50, 20, 30);
        ComponentSnapshot Light;
        Light.ObjectName = "PointLight0";
        Light.ClassPath = "/Script/Engine.PointLightComponent";
        Light.AttachParent = "StaticMeshComponent0";
        Light.Properties["Intensity"] = ChangeValue::Number(3000.0);
        Next[A1.Key].Components[Light.ObjectName] = Light;

        Next.erase(Placement.Key);

        ActorSnapshot Spawned;
        Spawned.Key = "editor:99";
        Spawned.IsAdded = true;
        Spawned.AddedName = Tracker.AllocateAddName("actor");
        Spawned.ClassPath = "/Script/Engine.StaticMeshActor";
        ComponentSnapshot SR;
        SR.ObjectName = "StaticMeshComponent0";
        SR.Properties["StaticMesh"] = ChangeValue::String("/Game/Mods/demo/SM_Crate.SM_Crate");
        Spawned.Components[SR.ObjectName] = SR;
        Next[Spawned.Key] = Spawned;

        ChangeDocument Diff = Tracker.DiffAndCommit(Next);
        assert(Diff.Adds.size() == 2);    // PointLight0 component + Spawned actor
        assert(Diff.Changes.size() == 2); // Placement removal + StaticMeshComponent0 move
        const std::string DiffJson = Diff.ToJson();
        assert(DiffJson.find("\"remove\":true") != std::string::npos);
        assert(DiffJson.find("\"placements\":\"/Game/Carrot4/Maps/AP_Cave000\"") != std::string::npos);
        assert(DiffJson.find("\"kind\":\"actor\"") != std::string::npos);
        assert(DiffJson.find("\"kind\":\"component\"") != std::string::npos);

        // Second diff with identical state is empty
        ChangeDocument Empty = Tracker.DiffAndCommit(Next);
        assert(Empty.Empty());
    }

    // 3. Live asset path versioning & document rewrite
    {
        LiveAssetRegistry Reg("my_mod");
        const std::string V1 = Reg.NextVersionedPackage("/Game/Mods/my_mod/SM_Box");
        const std::string V2 = Reg.NextVersionedPackage("/Game/Mods/my_mod/SM_Box");
        assert(V1 == "/Game/Mods/_live/my_mod/SM_Box_v1");
        assert(V2 == "/Game/Mods/_live/my_mod/SM_Box_v2");
        assert(Reg.VersionOf("/Game/Mods/my_mod/SM_Box") == 2);
        Reg.RegisterObjectAlias("/Game/Mods/my_mod/SM_Box.SM_Box", V2 + ".SM_Box");

        ChangeDocument Doc;
        ChangeEntry Ch;
        Ch.Target = ChangeTarget::ByAdded("actor_1", "StaticMeshComponent0");
        Ch.Set["StaticMesh"] = ChangeValue::String("/Game/Mods/my_mod/SM_Box.SM_Box");
        Doc.Changes.push_back(Ch);

        RewritePathsInDocument(Doc, Reg.ObjectAliases());
        assert(Doc.Changes[0].Set["StaticMesh"].StrVal == "/Game/Mods/_live/my_mod/SM_Box_v2.SM_Box");
    }

    // 4. Transaction ledger undo/redo lifecycle
    {
        TransactionLedger Ledger;
        Ledger.RecordApplied("tx-1", "{\"change\":[]}", "@change_set:1");
        Ledger.RecordApplied("tx-2", "{\"change\":[]}", "@change_set:2");
        assert(Ledger.ActiveHandles().size() == 2);
        assert(Ledger.MarkUndone("tx-2") == "@change_set:2");
        assert(Ledger.ActiveHandles().size() == 1);
        assert(Ledger.JsonForRedo("tx-2") == "{\"change\":[]}");
        assert(Ledger.JsonForRedo("tx-1").empty()); // already active
        Ledger.RecordApplied("tx-2", "{\"change\":[]}", "@change_set:3");
        assert(Ledger.ActiveHandles().size() == 2);
    }

    std::puts("change_format_test: OK");
    return 0;
}
