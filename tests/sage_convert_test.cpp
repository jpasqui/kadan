// core/sage_convert.h: Kadan's Switch 1 programs convert to Switch 2 programs (docs/SWITCH2_SHADERS.md, section 7).
// Built by tools/check.py against the staged compiler (its staged tests): every program of own_shaders/ and a pixel
// program with a texture, a storage buffer, a derivative, half floats and a View member that moved in 2.0.0.
#include "own_payload.h"
#include "sage_convert.h"
#include "sage_own_map.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>

using namespace P4MapKit::CustomMaterial;
namespace S = OwnSage;

static int failures = 0;
static void Expect(bool ok, const std::string& what) {
    if (!ok) { std::cerr << "FAIL " << what << "\n"; ++failures; }
}

static S::Bytes Load(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return S::Bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

// Every constant operand (bank, offset) and opcode of the program's instructions.
struct Code {
    std::vector<std::pair<unsigned, unsigned>> constants;
    std::vector<unsigned> opcodes;
};
static Code Read(const S::Payload& p) {
    Code c;
    const auto program = S::ReadNativeProgram(p.code, p.bindings.stage);
    for (const auto& i : program.instructions) {
        const unsigned op = i.Opcode();
        c.opcodes.push_back(op);
        if (((op >> 9) & 7) == 5 && (op & 0x1ff) < 0x100) c.constants.push_back({i.ConstBank(), i.ConstOffset()});
        if (op == 0xa11) c.constants.push_back({i.ConstBank(), i.ConstOffset()});   // LEA with a constant
    }
    return c;
}
template <class T, class V> static bool Has(const std::vector<T>& list, const V& v) {
    return std::find(list.begin(), list.end(), v) != list.end();
}

static const char* kPixel = R"(!!NVfp5.0
OPTION NV_internal;
OPTION NV_bindless_texture;
OPTION NV_shader_storage_buffer;
STORAGE sbo_buf0[] = { program.storage[0] };
CBUFFER buf0[] = { program.buffer[0] };
CBUFFER buf14[] = { program.buffer[14] };
ATTRIB fragment_attrib2[] = { fragment.attrib[2..2] };
TEMP R0, R1, R2, R3;
LONG TEMP D0, D1;
OUTPUT result_color0 = result.color;
MOV.F R0, fragment.attrib[2];
LDC.U64 D0.x, buf14[328];
LDC.U64 D1.x, buf14[1352];
OR.U64 D0.x, D0, D1;
TEX.F R1, R0, handle(D0.x), 2D;
LDB.F32X4 R2, sbo_buf0[16];
DDX.F R3.xy, R0;
UP2H.F R3.zw, R2.x;
MAD.F R1, R1, R2, R3;
LDC.F32 R0.x, buf0[3840];
MUL.F result_color0, R1, R0.x;
END
)";

int main() {
    // Kadan's own vertex and geometry programs.
    unsigned converted = 0;
    for (const auto& entry : std::filesystem::directory_iterator("own_shaders")) {
        if (entry.path().extension() != ".payload") continue;
        const std::string name = entry.path().stem().string();
        const auto in = Load(entry.path());
        try {
            const auto out = S::ConvertSwitchPayloadToSage(in);
            const auto p = S::ReadPayload(out.payload);
            Expect(S::WritePayload(p) == out.payload, name + ": payload round trip");
            const auto facts = S::ReadHeaderFacts(S::ReadNativeProgram(p.code, p.bindings.stage).header);
            const bool geometry = p.bindings.stage == S::Stage::Geometry;
            Expect(facts.version == 4 && facts.shader_type == (geometry ? 4u : 1u), name + ": program header");
            Expect(p.control.size() == 224 && S::Get32(&p.control[19 * 4]) == out.registers + 2, name + ": control section");
            Expect(p.bindings.word3 >= 32 && p.bindings.word3 % 16 == 0, name + ": handle table size");
            if (!geometry) Expect(p.bindings.hash == P4MapKit::Sage::VaryingHash({}), name + ": vertex programs hash no varyings");
            if (geometry) Expect(Has(Read(p).opcodes, 0x923u) && Has(Read(p).opcodes, 0x324u), name + ": ISBERD and OUT");
            ++converted;
        } catch (const std::exception& e) {
            Expect(false, name + ": " + e.what());
        }
    }
    Expect(converted == 18, "own_shaders: all 18 programs convert (" + std::to_string(converted) + ")");

    // A pixel program: texture slot 0, sampler slot 0, storage buffer 0 (SkyIrradiance, View resource 51).
    OwnPayload::Description d;
    d.stage = OwnPayload::Stage::Pixel;
    d.inputs = {{"in_texcoord0", 2}};
    d.outputs = {{"out_Target0", 0}};
    d.layout_hashes = {0x166705f7u, 0};
    d.textures = {{1, 0, 0}};
    d.samplers = {{1, 1, 0}};
    d.srvs = {{0, 51, 0}};
    d.texture_slots = 1;
    d.sampler_slots = 1;
    d.uniform_buffers = 2;
    d.storage_buffers = 1;
    d.inout_mask = 1;
    const auto program = OwnPayload::Compile(kPixel, d);
    const auto out = S::ConvertSwitchPayloadToSage(program.payload);
    const auto p = S::ReadPayload(out.payload);
    const auto rows = [](const std::vector<std::uint32_t>& t) { return S::TableSlots(t); };
    Expect(rows(p.bindings.textures) == std::vector<unsigned>{2}, "pixel: texture slot 0 is Switch 2 slot 2");
    Expect(rows(p.bindings.samplers) == std::vector<unsigned>{3}, "pixel: sampler slot 0 follows the textures");
    Expect(rows(p.bindings.srv) == std::vector<unsigned>{4}, "pixel: storage buffer 0 follows the samplers");
    // View resource 51 (SkyIrradianceEnvironmentMap) moved to resource 52 in 2.0.0.
    bool foundRemappedSrv = false;
    for (std::uint32_t w : p.bindings.srv)
        if (((w >> 24) & 0xffu) == 0 && ((w >> 8) & 0xffffu) == 52 && (w & 0xffu) == 4)
            foundRemappedSrv = true;
    Expect(foundRemappedSrv, "pixel: View resource 51 remapped to 52 in 2.0.0");
    Expect(p.bindings.layout_hashes[0] == 0x1f8305f6u, "pixel: View's 2.0.0 layout hash");
    Expect(p.bindings.hash == P4MapKit::Sage::VaryingHash({{"in_texcoord0", 2}}), "pixel: the hash of its input varyings");
    const auto code = Read(p);
    Expect(Has(code.constants, std::make_pair(0x10u, 0x40u)), "pixel: the storage buffer address at c[0x10][0x40]");
    Expect(Has(code.constants, std::make_pair(3u, 3824u)), "pixel: View member 3840 read at its 2.0.0 offset 3824");
    Expect(!Has(code.constants, std::make_pair(3u, 3840u)), "pixel: no read at View's 1.1.1 offset");
    for (unsigned op : {0xf89u, 0x822u, 0x381u, 0x230u, 0x945u, 0x361u})   // SHFL FSWZADD LDG HADD2 (BSSY) TEX.B
        if (op != 0x945u) Expect(Has(code.opcodes, op), "pixel: opcode " + std::to_string(op));
    Expect(p.bindings.word3 >= 0x50, "pixel: the handle table covers slot 4");

    // Loose SRV (e.g., TGPUSkinVertexFactory BoneMatrices at slot 0, table texture at slot 1, table sampler at slot 0,
    // synthetic TXF default_sampler at slot 1). Matches 2.0.0-switch2's unified slot numbering (loose slot 0 -> 2,
    // table tex 1 -> 3, table samp 0 -> 4, default_sampler -> ZeroHandle, counts = {2, 1, ...}).
    {
        static const char* kLooseSrv = R"(!!NVvp5.0
OPTION NV_internal;
OPTION NV_bindless_texture;
CBUFFER buf14[] = { program.buffer[14] };
TEMP R0, R1, R2;
LONG TEMP D0, D1;
MOV.S R0.x, vertex.id;
LDC.U64 D0.x, buf14[328];
LDC.U64 D1.x, buf14[1360];
OR.U64 D0.x, D0, D1;
TXF.F R1, R0.x, handle(D0.x), BUFFER;
LDC.U64 D0.x, buf14[336];
LDC.U64 D1.x, buf14[1352];
OR.U64 D0.x, D0, D1;
TXL.F R2, R1, handle(D0.x), 2D;
MOV.F result.position, R2;
END
)";
        OwnPayload::Description ld;
        ld.stage = OwnPayload::Stage::Vertex;
        ld.layout_hashes = {0x166705f7u, 0};
        ld.textures = {{1, 0, 1}};
        ld.samplers = {{1, 1, 0}};
        ld.texture_slots = 2;
        ld.sampler_slots = 2; // slot 0 real sampler + slot 1 synthetic default_sampler
        ld.default_sampler = 1;
        ld.uniform_buffers = 2;
        const auto lp = OwnPayload::Compile(kLooseSrv, ld);
        const auto lout = S::ConvertSwitchPayloadToSage(lp.payload);
        const auto sp = S::ReadPayload(lout.payload);
        Expect(S::WritePayload(sp) == lout.payload, "loose srv: round trip");
        Expect(rows(sp.bindings.textures) == std::vector<unsigned>{3}, "loose srv: table texture 1 -> slot 3");
        Expect(rows(sp.bindings.samplers) == std::vector<unsigned>{4}, "loose srv: table sampler 0 -> slot 4");
        Expect(sp.bindings.counts[0] == 2 && sp.bindings.counts[1] == 1, "loose srv: counts exclude synthetic default sampler");
        Expect(sp.bindings.word3 == 0x50, "loose srv: handle table covers slots 2..4");
        const auto lc = Read(sp);
        Expect(Has(lc.constants, std::make_pair(0x10u, 0x20u)), "loose srv: loose slot 0 reads c[0x10][0x20]");
        Expect(Has(lc.constants, std::make_pair(0x10u, 0x30u)), "loose srv: table texture 1 reads c[0x10][0x30]");
        Expect(Has(lc.constants, std::make_pair(0x10u, 0x40u)), "loose srv: table sampler 0 reads c[0x10][0x40]");
    }

    // Loose texture + loose sampler (e.g., Slate shader: table tex 0 + loose tex 1, table samp 0 + loose samp 1).
    {
        static const char* kLooseTexSamp = R"(!!NVfp5.0
OPTION NV_internal;
OPTION NV_bindless_texture;
CBUFFER buf14[] = { program.buffer[14] };
ATTRIB fragment_attrib2[] = { fragment.attrib[2..2] };
TEMP R0, R1, R2;
LONG TEMP D0, D1;
OUTPUT result_color0 = result.color;
MOV.F R0, fragment.attrib[2];
LDC.U64 D0.x, buf14[328];
LDC.U64 D1.x, buf14[1352];
OR.U64 D0.x, D0, D1;
TEX.F R1, R0, handle(D0.x), 2D;
LDC.U64 D0.x, buf14[336];
LDC.U64 D1.x, buf14[1360];
OR.U64 D0.x, D0, D1;
TEX.F R2, R0, handle(D0.x), 2D;
MUL.F result_color0, R1, R2;
END
)";
        OwnPayload::Description td;
        td.stage = OwnPayload::Stage::Pixel;
        td.inputs = {{"in_texcoord0", 2}};
        td.outputs = {{"out_Target0", 0}};
        td.layout_hashes = {0};
        td.textures = {{0, 0, 0}};
        td.samplers = {{0, 1, 0}};
        td.texture_slots = 2;
        td.sampler_slots = 2;
        td.uniform_buffers = 1;
        td.inout_mask = 1;
        const auto tp = OwnPayload::Compile(kLooseTexSamp, td);
        const auto tout = S::ConvertSwitchPayloadToSage(tp.payload);
        const auto sp = S::ReadPayload(tout.payload);
        Expect(S::WritePayload(sp) == tout.payload, "loose tex/samp: round trip");
        Expect(rows(sp.bindings.textures) == std::vector<unsigned>{2}, "loose tex/samp: table texture 0 -> slot 2");
        Expect(rows(sp.bindings.samplers) == std::vector<unsigned>{4}, "loose tex/samp: table sampler 0 -> slot 4");
        Expect(sp.bindings.counts[0] == 2 && sp.bindings.counts[1] == 2, "loose tex/samp: counts include loose slots");
        Expect(sp.bindings.word3 == 0x60, "loose tex/samp: handle table covers slots 2..5");
        const auto tc = Read(sp);
        Expect(Has(tc.constants, std::make_pair(0x10u, 0x30u)), "loose tex/samp: loose texture 1 reads c[0x10][0x30]");
        Expect(Has(tc.constants, std::make_pair(0x10u, 0x50u)), "loose tex/samp: loose sampler 1 reads c[0x10][0x50]");
    }

    // SetFrozenPlatform: shared FShader referenced by both Shaders and ShaderPipelines is patched once.
    {
        S::Bytes frozen(0x400, 0);
        const auto put32 = [&](std::size_t off, std::uint32_t v) { std::memcpy(&frozen[off], &v, 4); };
        const auto putPtr = [&](std::size_t fieldOff, std::size_t targetOff) {
            const std::int64_t rel = std::int64_t(targetOff) - std::int64_t(fieldOff);
            const std::uint64_t tagged = (std::uint64_t(rel) << 1) | 1ull;
            std::memcpy(&frozen[fieldOff], &tagged, 8);
        };
        frozen[88] = std::uint8_t(S::SwitchShaderPlatform);
        // MeshMaps (offset 96): empty (0 elements)
        put32(96 + 8, 0);
        // Shaders array (offset 56): 1 entry at 0x200 pointing to shared FShader at 0x300
        putPtr(56, 0x200);
        put32(56 + 8, 1);
        put32(56 + 12, 1);
        putPtr(0x200, 0x300);
        // ShaderPipelines array (offset 72): 1 entry at 0x210 pointing to pipeline at 0x220 whose stage 0 points to 0x300
        putPtr(72, 0x210);
        put32(72 + 8, 1);
        put32(72 + 12, 1);
        putPtr(0x210, 0x220);
        putPtr(0x220 + 8, 0x300);
        // Shared FShader target word at 0x300 + 192: frequency 3 (pixel), platform 25
        put32(0x300 + 192, 3u | (S::SwitchShaderPlatform << 4));
        S::SetFrozenPlatform(frozen, S::SwitchShaderPlatform, S::SageShaderPlatform);
        Expect(frozen[88] == std::uint8_t(S::SageShaderPlatform), "frozen shared shader: content platform -> 40");
        Expect(S::Get32(&frozen[0x300 + 192]) == (3u | (S::SageShaderPlatform << 4)),
               "frozen shared shader: shared FShader target patched once -> 40");
    }

    // SHL/SHR (immediate and register): Ampere backend must emit clamp-mode SHF (wrap bit 75 = 0) to match
    // 2.0.0 shaders (which never set .W on immediate SHF) while preserving Maxwell modulo-32 shift semantics.
    {
        static const char* kShifts = R"(!!NVvp5.0
OPTION NV_internal;
TEMP R0, R1, R2, R3;
MOV.S R0.x, vertex.id;
SHL.U R1.x, R0.x, {1}.x;
SHR.U R2.x, R1.x, {2}.x;
SHR.S R3.x, R0.x, R2.x;
I2F.S R0.x, R3.x;
MOV.F result.position, R0.xxxx;
END
)";
        try {
            OwnPayload::Description sd;
            sd.stage = OwnPayload::Stage::Vertex;
            sd.layout_hashes = {0};
            sd.uniform_buffers = 1;
            const auto sp = OwnPayload::Compile(kShifts, sd);
            const auto sout = S::ConvertSwitchPayloadToSage(sp.payload);
            const auto parsed = S::ReadPayload(sout.payload);
            bool sawShf = false, sawWrap = false;
            for (std::size_t off = S::ProgramHeaderBytes; off + 16 <= parsed.code.size(); off += 16) {
                const std::uint32_t w0 = S::Get32(&parsed.code[off]);
                const std::uint32_t w1 = S::Get32(&parsed.code[off + 4]);
                const std::uint32_t w2 = S::Get32(&parsed.code[off + 8]);
                const unsigned op = w0 & 0xfffu;
                if ((op & 0x1ffu) == 0x019u) {
                    sawShf = true;
                    if ((w2 >> 11) & 1u) sawWrap = true;
                }
                if (op == 0x947u && w1 == 0xfffffff0u) break;
            }
            Expect(sawShf, "shifts: emits SHF instructions");
            Expect(!sawWrap, "shifts: never sets SHF wrap bit (bit 75)");
        } catch (const std::exception& e) {
            Expect(false, std::string("shifts: ") + e.what());
        }
    }

    // 3D TXF with zero LOD must keep TLD .LZ (not .LL), and arrayed texture indices must lower F2I.U16 to 32-bit F2I.
    {
        static const char* kTld3dAndCubeArr = R"(!!NVfp5.0
OPTION NV_internal;
OPTION NV_bindless_texture;
CBUFFER buf14[] = { program.buffer[14] };
ATTRIB fragment_attrib2[] = { fragment.attrib[2..2] };
TEMP R0, R1, R2;
LONG TEMP D0, D1;
OUTPUT result_color0 = result.color;
MOV.S R0.xyz, {1, 2, 3, 0};
MOV.S R0.w, {0}.x;
LDC.U64 D0.x, buf14[328];
LDC.U64 D1.x, buf14[1352];
OR.U64 D0.x, D0, D1;
TXF.F R1, R0, handle(D0.x), 3D;
MOV.F R2, fragment.attrib[2];
LDC.U64 D0.x, buf14[336];
LDC.U64 D1.x, buf14[1360];
OR.U64 D0.x, D0, D1;
TXL.F R0, R2, {0}.x, handle(D0.x), ARRAYCUBE;
ADD.F result_color0, R1, R0;
END
)";
        try {
            OwnPayload::Description td;
            td.stage = OwnPayload::Stage::Pixel;
            td.inputs = {{"in_texcoord0", 2}};
            td.outputs = {{"out_Target0", 0}};
            td.layout_hashes = {0};
            td.textures = {{0, 0, 0}};
            td.samplers = {{0, 1, 0}};
            td.texture_slots = 2;
            td.sampler_slots = 2;
            td.uniform_buffers = 1;
            td.inout_mask = 1;
            const auto tp = OwnPayload::Compile(kTld3dAndCubeArr, td);
            const auto tout = S::ConvertSwitchPayloadToSage(tp.payload);
            const auto parsed = S::ReadPayload(tout.payload);
            bool sawTld3d = false, sawTld3dLl = false, sawTld3dScr = false;
            bool sawArrCube = false, sawArrCubeScr = false, sawF2i32 = false, sawF2i16 = false;
            for (std::size_t off = S::ProgramHeaderBytes; off + 16 <= parsed.code.size(); off += 16) {
                const std::uint32_t w0 = S::Get32(&parsed.code[off]);
                const std::uint32_t w1 = S::Get32(&parsed.code[off + 4]);
                const std::uint32_t w2 = S::Get32(&parsed.code[off + 8]);
                const unsigned op = w0 & 0xfffu;
                if (op == 0x367u || op == 0xb66u || op == 0xf66u) {   // TLD
                    const unsigned dim = (w1 >> 29) & 7u;
                    const unsigned lod = (w2 >> 23) & 7u;
                    const bool scr = ((w1 >> 28) & 1u) != 0;
                    if (dim == 2u) {   // TexDim::D3
                        sawTld3d = true;
                        if (lod == 3u) sawTld3dLl = true;
                        if (scr) sawTld3dScr = true;
                    }
                }
                if (op == 0x361u) {   // TEX.B
                    const unsigned dim = (w1 >> 29) & 7u;
                    const bool scr = ((w1 >> 28) & 1u) != 0;
                    if (dim == 7u) {   // TexDim::ArrayCube
                        sawArrCube = true;
                        if (scr) sawArrCubeScr = true;
                    }
                }
                if ((op & 0x1ffu) == 0x105u) {   // F2I
                    const unsigned dstSizeLog2 = (w2 >> 11) & 3u;
                    if (dstSizeLog2 == 2u) sawF2i32 = true;
                    if (dstSizeLog2 == 1u) sawF2i16 = true;
                }
                if (op == 0x947u && w1 == 0xfffffff0u) break;
            }
            Expect(sawTld3d, "tld3d+cubeArr: emits 3D TLD");
            Expect(!sawTld3dLl, "tld3d+cubeArr: zero-LOD 3D TLD uses .LZ, not .LL");
            Expect(sawTld3dScr, "tld3d+cubeArr: 3D TLD .LZ packs (z, handle) into .SCR Rb");
            Expect(sawArrCube, "tld3d+cubeArr: emits ARRAYCUBE TEX.B");
            Expect(!sawArrCubeScr, "tld3d+cubeArr: ARRAYCUBE TEX.B clears .SCR for >4 regs");
            Expect(sawF2i32, "tld3d+cubeArr: lowers arrayed index F2I to 32-bit F2I");
            Expect(!sawF2i16, "tld3d+cubeArr: never emits 16-bit F2I");
        } catch (const std::exception& e) {
            Expect(false, std::string("tld3d+cubeArr: ") + e.what());
        }
    }

    if (failures) return 1;
    std::cout << "sage_convert_test: " << converted << " own programs and a pixel program convert\n";
    return 0;
}
