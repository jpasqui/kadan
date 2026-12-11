// core/sage_decompile.h: round-trip tests compiling Switch 1 NVASM pixel shaders to Switch 2 SM86 (SF_GLSL_SAGE)
// via ConvertSwitchPayloadToSage and lifting them back with SageDecompile::LiftPixelPayload into Switch 1-equivalent
// bindings and NVASM lines executed by Kadan's symbolic tracer and material decompiler.
#include "material_decompile.h"
#include "material_program.h"
#include "material_source_compiled_coverage.h"
#include "material_unlit.h"
#include "own_payload.h"
#include "sage_convert.h"
#include "sage_decompile.h"
#include <cmath>
#include <iostream>

using namespace P4MapKit;
using namespace P4MapKit::CustomMaterial;
namespace S = OwnSage;
namespace M = Material;

static int Failures = 0;
static void Check(bool Ok, const std::string& What)
{
    if (!Ok)
    {
        std::cerr << "FAIL: " << What << "\n";
        ++Failures;
    }
}

static const char* kUnlitTexturePixel = R"(!!NVfp5.0
OPTION NV_internal;
OPTION NV_bindless_texture;
CBUFFER buf0[] = { program.buffer[0] };
CBUFFER buf1[] = { program.buffer[1] };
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
LDC.F32X4 R2, buf1[0];
MUL.F R1.xyz, R1, R2;
LDC.F32 R0.x, buf0[3840];
ADD.F R1.xyz, R1, R0.x;
MOV.F R1.w, {1.0}.x;
MOV.F result_color0, R1;
END
)";

int main()
try
{
    // 1. Compile Switch 1 NVASM -> Switch 2 SM86 SF_GLSL_SAGE payload (with View layout hash + moved member 3840->3824
    //    and View resource 51->52).
    OwnPayload::Description d;
    d.stage = OwnPayload::Stage::Pixel;
    d.inputs = {{"in_texcoord0", 2}};
    d.outputs = {{"out_Target0", 0}};
    d.layout_hashes = {0x166705f7u, 0}; // buf0 = View (1.1.1 hash), buf1 = Material
    d.textures = {{1, 0, 0}};
    d.samplers = {{1, 1, 0}};
    d.srvs = {{0, 51, 1}}; // View resource 51 (SkyIrradiance) -> moves to 52 in 2.0.0
    d.texture_slots = 2;
    d.sampler_slots = 1;
    d.uniform_buffers = 2;
    d.inout_mask = 1;
    const auto sw1 = OwnPayload::Compile(kUnlitTexturePixel, d);
    const auto sw2 = S::ConvertSwitchPayloadToSage(sw1.payload);

    Check(!SageDecompile::IsSagePayload(sw1.payload), "Switch 1 payload is not flagged as Sage");
    Check(SageDecompile::IsSagePayload(sw2.payload), "Switch 2 payload is detected as Sage");

    // 2. Lift the Switch 2 SM86 payload back to Switch 1-equivalent bindings + NVASM lines.
    ShaderBindings liftedHeader;
    std::vector<std::string> liftedLines;
    SageDecompile::LiftPixelPayload(sw2.payload, liftedHeader, liftedLines);

    Check(liftedHeader.layout_hashes.size() == 2 && liftedHeader.layout_hashes[0] == 0x166705f7u,
          "reverse-maps 2.0.0 View layout hash back to 1.1.1");
    Check(liftedHeader.inputs.size() == 1 && liftedHeader.inputs[0].name == "in_texcoord0" &&
              liftedHeader.inputs[0].location == 2,
          "recovers pixel input varying name and location from SHA-1");

    // Verify View resource 52 was reverse-mapped back to 51 in lifted srv table.
    bool foundRev51 = false;
    for (std::uint32_t w : liftedHeader.srv)
        if (((w >> 24) & 0xffu) == 0 && ((w >> 8) & 0xffffu) == 51)
            foundRev51 = true;
    Check(foundRev51, "reverse-maps 2.0.0 View resource 52 back to 51");

    // Verify 2.0.0 View constant offset 3824 was reverse-mapped back to 1.1.1 offset 3840.
    bool foundRev3840 = false;
    for (const auto& line : liftedLines)
        if (line.find("buf0[3840]") != std::string::npos)
            foundRev3840 = true;
    Check(foundRev3840, "reverse-maps 2.0.0 View offset 3824 back to 3840");

    // 3. Execute the lifted NVASM numerically through Kadan's NumericMachine and verify output matches the formula!
    M::NumericEnv env;
    env.attribs[2] = {{0.25, 0.75, 0.0, 0.0}};
    env.buffers[0][3840] = 0.125;
    env.buffers[1][0] = 2.0;
    env.buffers[1][4] = 3.0;
    env.buffers[1][8] = 4.0;
    env.buffers[1][12] = 1.0;
    env.texture = [](int tex, int samp, const std::array<double, 2>& uv) -> M::Vec {
        (void)tex;
        (void)samp;
        return {{uv[0], uv[1], uv[0] + uv[1], 1.0}};
    };
    const auto norm = M::NormalizeMaterialTraceDeclarations(liftedLines);
    const auto ran = M::trace(norm.Lines, env);
    const auto out = ran.registered("result_color0");
    // Expected: rgb = (0.25*2 + 0.125, 0.75*3 + 0.125, 1.0*4 + 0.125) = (0.625, 2.375, 4.125), a = 1.0
    Check(std::fabs(out[0].number() - 0.625) < 1e-4, "numeric output R matches (0.625)");
    Check(std::fabs(out[1].number() - 2.375) < 1e-4, "numeric output G matches (2.375)");
    Check(std::fabs(out[2].number() - 4.125) < 1e-4, "numeric output B matches (4.125)");
    Check(std::fabs(out[3].number() - 1.0) < 1e-4, "numeric output A matches (1.0)");

    // 4. Two-sided fragment.facing + OpacityMask KIL round-trip.
    static const char* kTwoSidedMaskedPixel = R"(!!NVfp5.0
OPTION NV_internal;
CBUFFER buf0[] = { program.buffer[0] };
ATTRIB fragment_attrib2[] = { fragment.attrib[2..2] };
TEMP R0, R1, RC;
OUTPUT result_color0 = result.color;
LDC.F32 R0.x, buf0[0];
SLT.F.CC RC.x, R0.x, {0.333}.x;
KIL NE.x;
SGT.S R1.x, fragment.facing.x, {0}.x;
I2F.S R1.x, R1.x;
MOV.F R0, fragment.attrib[2];
MUL.F R0.x, R0.x, R1.x;
MOV.F R0.w, {1.0}.x;
MOV.F result_color0, R0;
END
)";
    OwnPayload::Description d2;
    d2.stage = OwnPayload::Stage::Pixel;
    d2.inputs = {{"in_texcoord0", 2}};
    d2.outputs = {{"out_Target0", 0}};
    d2.layout_hashes = {0};
    d2.uniform_buffers = 1;
    d2.inout_mask = 1;
    const auto sw1Mask = OwnPayload::Compile(kTwoSidedMaskedPixel, d2);
    const auto sw2Mask = S::ConvertSwitchPayloadToSage(sw1Mask.payload);
    ShaderBindings maskHeader;
    std::vector<std::string> maskLines;
    SageDecompile::LiftPixelPayload(sw2Mask.payload, maskHeader, maskLines);

    const auto maskNorm = M::NormalizeMaterialTraceDeclarations(maskLines);
    const auto maskParsed = M::ParseMaterialAnchorInstructions(maskNorm.Lines);
    M::MaterialMaskAnchor maskAnchor;
    Check(M::FindMaterialMaskAnchor(maskParsed, maskAnchor), "recovers OpacityMask KIL anchor from SM86");
    Check(M::MaterialTwoSided(maskParsed), "detects fragment.facing (TwoSided) from SM86 IPA 0x3fc");

    M::NumericEnv envFront;
    envFront.attribs[2] = {{0.5, 0.25, 0.0, 0.0}};
    envFront.buffers[0][0] = 0.8; // above 0.333 mask threshold
    envFront.facing = 1.0;
    const auto outFront = M::trace(maskNorm.Lines, envFront).registered("result_color0");
    M::NumericEnv envBack = envFront;
    envBack.facing = -1.0;
    const auto outBack = M::trace(maskNorm.Lines, envBack).registered("result_color0");
    Check(std::fabs(outFront[0].number() - 0.5) < 1e-4, "front-facing IPA 0x3fc yields +1 * 0.5 = 0.5");
    Check(std::fabs(outBack[0].number() - 0.0) < 1e-4, "back-facing IPA 0x3fc yields 0 * 0.5 = 0.0");

    // 5. Compiled mask coverage (ReadOriginalRetainedStageProgram) accepts Switch 2 Sage payloads and detects KIL.
    const auto retainedMasked = M::ReadOriginalRetainedStageProgram(sw2Mask.payload);
    Check(M::MaterialProgramLimitsCoverage(retainedMasked),
          "Switch 2 masked payload with KILL limits coverage");
    const auto retainedUnlit = M::ReadOriginalRetainedStageProgram(sw2.payload);
    Check(!M::MaterialProgramLimitsCoverage(retainedUnlit),
          "Switch 2 opaque payload without KILL does not limit coverage");

    // 6. FloatLiteral shortest-exact formatting avoids 0.04f -> 0.0399999991 rounding drift.
    Check(SageDecompile::Detail::FloatLiteral(0x3d23d70au) == "{0.04}",
          "FloatLiteral formats 0.04f cleanly as {0.04}");
    Check(SageDecompile::Detail::FloatLiteral(0x3da3d70au) == "{0.08}",
          "FloatLiteral formats 0.08f cleanly as {0.08}");

    // 7. orderRGBPass CFG handling: swapped RBG BaseColor schedule with an if/else merge before EXIT
    //    must still recover exact RGB channel order {0, 2, 1} rather than falling back to {0, 1, 2}.
    {
        // Build a minimal synthetic SM86 instruction stream:
        //   0..2: DiffuseColor FFMA (R10=R from R20, R11=B from R22, R12=G from R21)
        //   3: @P0 BRA -> 7 (else)
        //   4..6: MOV R0=R10 (R), R1=R12 (G), R2=R11 (B); 7: BRA -> 11 (join)
        //   8..10: else branch: MOV R2=R11, MOV R1=R12, MOV R0=R10 (with dead clobber if fallen through)
        //   11: EXIT
        auto makeFma = [](unsigned dst, unsigned a, unsigned b, unsigned c, bool bNeg) {
            S::Instruction ins{};
            ins.SetBits(0, 12, 0x223); // FFMA form 1 (reg, reg, reg)
            ins.SetBits(12, 3, 7);     // PT
            ins.SetBits(16, 8, dst);
            ins.SetBits(24, 8, a);
            ins.SetBits(32, 8, b);
            ins.SetBits(64, 8, c);
            if (bNeg) ins.SetBits(63, 1, 1);
            return ins;
        };
        auto makeMov = [](unsigned dst, unsigned src) {
            S::Instruction ins{};
            ins.SetBits(0, 12, 0x202); // MOV form 1 (reg)
            ins.SetBits(12, 3, 7);
            ins.SetBits(16, 8, dst);
            ins.SetBits(32, 8, src);
            return ins;
        };
        auto makeBra = [](unsigned pred, std::int32_t relInsns) {
            S::Instruction ins{};
            ins.SetBits(0, 12, 0x947);
            ins.SetBits(12, 3, pred);
            ins.words[1] = std::uint32_t(relInsns * 16);
            return ins;
        };
        auto makeExit = []() {
            S::Instruction ins{};
            ins.SetBits(0, 12, 0x94d);
            ins.SetBits(12, 3, 7);
            return ins;
        };
        std::vector<S::Instruction> prog = {
            makeFma(10, 5, 20, 20, true), // 0: R10 = Met * -R20 + R20  (R)
            makeFma(11, 5, 22, 22, true), // 1: R11 = Met * -R22 + R22  (B)
            makeFma(12, 5, 21, 21, true), // 2: R12 = Met * -R21 + R21  (G)
            makeBra(0, 5),                // 3: @P0 BRA -> 9 (else)
            makeMov(25, 10),              // 4: then clobbers scratch R25 = R
            makeMov(0, 10),               // 5: R0 = R10 (R)
            makeMov(1, 12),               // 6: R1 = R12 (G)
            makeMov(2, 11),               // 7: R2 = R11 (B)
            makeBra(7, 2),                // 8: BRA -> 11 (skip else!)
            makeMov(2, 25),               // 9: else reads pre-if R25 (0); linear fallthrough would clobber R2 with R!
            makeMov(1, 12),               // 10: R1 = R12 (G)
            makeExit(),                   // 11: EXIT
        };
        const auto scan = SageDecompile::Detail::ScanLitAnchors(prog, -1);
        std::string bcX, bcY, bcZ;
        for (const auto& kv : scan.before)
            for (const auto& line : kv.second)
            {
                if (line.find("V_DIFF_BC.x") != std::string::npos) bcX = line;
                if (line.find("V_DIFF_BC.y") != std::string::npos) bcY = line;
                if (line.find("V_DIFF_BC.z") != std::string::npos) bcZ = line;
            }
        Check(bcX.find("R20.x") != std::string::npos && bcY.find("R21.x") != std::string::npos &&
                  bcZ.find("R22.x") != std::string::npos,
              "ScanLitAnchors resolves swapped RBG DiffuseColor across if/else BRA to exact RGB");
    }

    if (Failures)
    {
        std::cerr << "outFront=" << outFront[0].number() << " outBack=" << outBack[0].number() << "\n";
        for (const auto& l : maskLines)
            std::cerr << "  " << l << "\n";
        return 1;
    }
    std::cout << "sage_decompile_test: passed\n";
    return 0;
}
catch (const std::exception& e)
{
    std::cerr << "EXCEPTION: " << e.what() << "\n";
    return 1;
}
