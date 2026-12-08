#include "blueprint_graph_signatures.h"
#include <iostream>
#include <stdexcept>
#include <unordered_map>

using namespace P4MapKit::Blueprint;

namespace
{
void Check(bool Ok, const char* Message)
{
    if (!Ok)
        throw std::runtime_error(Message);
}

J MakeReflection()
{
    J EmptySig = J::Object();
    EmptySig["parameters"] = J::Array();
    J Fn1 = J::Object({{"path", "/Script/Engine.Actor.GetActorLocation"}, {"flags", "0x0"}, {"script_signature", EmptySig}});
    J Fn2 = J::Object({{"path", "/Script/Engine.Actor.SharedName"}, {"flags", "0x0"}, {"script_signature", EmptySig}});
    J Fn3 = J::Object({{"path", "/Script/Engine.SceneComponent.SharedName"}, {"flags", "0x0"}, {"script_signature", EmptySig}});
    J TypeDetail = J::Object();
    TypeDetail["kind"] = "object";
    J Fields = J::Array();
    Fields.Items.push_back(J::Object({{"name", "RootComponent"}, {"type_detail", TypeDetail}}));
    J Structs = J::Array();
    Structs.Items.push_back(J::Object({{"path", "/Script/Engine.Actor"},
                                       {"super_path", "/Script/CoreUObject.Object"},
                                       {"fields", Fields}}));
    J EnumValues = J::Array();
    for (const char* Val : {"Static", "Stationary", "Movable"})
    {
        J Item = J::Object();
        Item["name"] = Val;
        EnumValues.Items.push_back(std::move(Item));
    }
    J Enums = J::Array();
    Enums.Items.push_back(J::Object({{"path", "/Script/Engine.EComponentMobility"}, {"values", EnumValues}}));
    return J::Object({{"functions", J::Array({Fn1, Fn2, Fn3})},
                      {"structures", Structs},
                      {"enums", Enums}});
}

J MakeDoc(const std::string& Package, const std::string& Super, const std::string& FnName)
{
    J Fns = J::Object();
    Fns[FnName] = J::Object({{"flags", "0x0"}, {"properties", J::Array()}});
    return J::Object({{"package", Package},
                      {"class", J::Object({{"name", "BP_C"}, {"super", Super}})},
                      {"functions", Fns}});
}
} // namespace

int main()
try
{
    // ASCII fast path and non-ASCII Greek final sigma parity.
    Check(SignatureUnicode::Lower("GetActorLocation_123") == "getactorlocation_123", "ASCII fold");
    Check(SignatureUnicode::Lower("\xce\x9f\xce\xa3") == "\xce\xbf\xcf\x82", "Greek final sigma fold");

    const J Reflection = MakeReflection();
    GraphSignatures::Sources Sources = {{"/Game/BaseBP", "/Game/BaseBP"}, {"/Game/ChildBP", "/Game/ChildBP"}};
    std::unordered_map<std::string, J> Preloaded;
    Preloaded.emplace("/Game/BaseBP", MakeDoc("/Game/BaseBP", "/Script/Engine.Actor", "BaseFunc"));

    int LoaderCalls = 0;
    GraphSignatures Base(
        Reflection, Sources,
        [&](const std::string& Name) -> J
        {
            ++LoaderCalls;
            if (Name == "/Game/ChildBP")
                return MakeDoc("/Game/ChildBP", "/Game/BaseBP.BP_C", "ChildFunc");
            return J();
        },
        std::move(Preloaded));

    // O(1) Anywhere lookup distinguishes unique vs ambiguous function names.
    Check(Base.Anywhere("GetActorLocation") == "/Script/Engine.Actor.GetActorLocation", "Unique Anywhere match");
    Check(Base.Anywhere("getactorlocation") == "/Script/Engine.Actor.GetActorLocation", "Case-insensitive Anywhere");
    Check(Base.Anywhere("SharedName").empty(), "Ambiguous Anywhere returns empty");
    Check(Base.Anywhere("NonExistent").empty(), "Missing Anywhere returns empty");

    // Two copied workers share Base's immutable maps/PreloadedDocs without copying them,
    // while isolating local PutDocument overrides and Touched sets.
    GraphSignatures WorkerA(Base);
    GraphSignatures WorkerB(Base);

    const J* BaseDocA = WorkerA.Doc("/Game/BaseBP");
    const J* BaseDocB = WorkerB.Doc("/game/basebp");
    Check(BaseDocA != nullptr && BaseDocA == BaseDocB, "Preloaded doc is zero-copy shared across workers");
    Check(LoaderCalls == 0, "Preloaded doc did not invoke fallback Loader");
    Check(WorkerA.Touched.count("/Game/BaseBP") == 1, "WorkerA tracked Touched");

    // WorkerA overrides BaseBP via PutDocument (with different casing); WorkerB still sees original preloaded doc.
    WorkerA.PutDocument("/GAME/BASEBP", MakeDoc("/GAME/BASEBP", "/Script/Engine.Actor", "OverriddenFunc"));
    Check(WorkerA.Find("/Game/BaseBP.BP_C", "OverriddenFunc") == "/Game/BaseBP.BP_C.OverriddenFunc",
          "WorkerA PutDocument override wins even with different case");
    Check(WorkerB.Find("/Game/BaseBP.BP_C", "BaseFunc") == "/Game/BaseBP.BP_C.BaseFunc",
          "WorkerB remains isolated from WorkerA PutDocument");
    Check(WorkerB.Find("/Game/BaseBP.BP_C", "OverriddenFunc").empty(),
          "WorkerB does not see WorkerA PutDocument function");

    // Fallback Loader works for non-preloaded packages and chains into native reflection.
    Check(WorkerB.Find("/Game/ChildBP.BP_C", "GetActorLocation") == "/Script/Engine.Actor.GetActorLocation",
          "Chain traverses preloaded + loader + native");
    Check(LoaderCalls == 1, "Fallback loader called once for ChildBP");
    Check(WorkerA.Touched.count("/Game/ChildBP") == 0 && WorkerB.Touched.count("/Game/ChildBP") == 1,
          "Touched sets remain isolated across workers");

    std::cout << "blueprint_graph_signatures_test: ok\n";
    return 0;
}
catch (const std::exception& Error)
{
    std::cerr << "FAIL: " << Error.what() << "\n";
    return 1;
}
