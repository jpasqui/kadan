// Lifter from Switch 2 Ampere SM86 shaders (SF_GLSL_SAGE) to Switch 1-equivalent bindings and NV_gpu_program5 lines
// for Kadan's material recovery pipeline (core/material_prepare.h, core/material_decompile.h).
//
// Design:
// - Bindings: reverse-maps 2.0.0 uniform buffer layout hashes, resource indices and constant byte offsets back to
//   1.1.1 via OwnSage::SageMovedLayouts(), renumbers Switch 2's unified c[0x10] resource slots back into Switch 1's
//   separate texture / sampler / storage slot spaces, and recovers input varying names from the payload SHA-1
//   (core/sage_varyings.h).
// - Instructions: decodes the SM86 instruction set observed across all 20,921 pixel shaders in Pikmin 4 2.0.0
//   Carrot4_Chunk0, tracks uniform registers (UR0..UR63) and bindless handle combinations (c[0x10]), resolves
//   perspective IPA + 1/w divides and SHFL+FSWZADD quad derivatives, structures forward branches into IF/ELSE/ENDIF,
//   and synthesizes canonical vector anchor instructions for UE 4.27's scalarized lighting-boundary formulas
//   (ComputeF0, DiffuseColor, EnvBRDFApprox, NormalWorld, Normal/CameraVector reflection, NormalDecal, AO, OpacityMask)
//   so Kadan's existing anchor scanner, symbolic tracer, binder and lifter recover Switch 2 materials cleanly.
#pragma once
#include "custom_material_bindings.h"
#include "own_game_layouts_sage.h"
#include "own_sage_payload.h"
#include "sage_varyings.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace P4MapKit
{
namespace SageDecompile
{

namespace Own = CustomMaterial::OwnSage;

inline bool TryReadSagePayload(const CustomMaterial::Bytes& payload, Own::Payload& out)
{
    if (payload.size() < 64)
        return false;
    if (Own::Get32(payload.data()) != Own::PayloadMarker)
        return false;
    try
    {
        out = Own::ReadPayload(payload);
        return true;
    }
    catch (const std::exception&)
    {
        return false;
    }
}

inline bool IsSagePayload(const CustomMaterial::Bytes& payload)
{
    Own::Payload parsed;
    return TryReadSagePayload(payload, parsed);
}

namespace Detail
{

inline std::string FloatLiteral(std::uint32_t bits)
{
    float v = 0.0f;
    std::memcpy(&v, &bits, 4);
    if (!std::isfinite(v))
        v = 0.0f;
    if (v == 0.0f)
        return "{0}";
    for (int prec : {6, 7, 8, 9})
    {
        std::ostringstream os;
        os.imbue(std::locale::classic());
        os << std::setprecision(prec) << v;
        const std::string s = os.str();
        char* end = nullptr;
        const float parsed = std::strtof(s.c_str(), &end);
        if (end && *end == '\0' && parsed == v)
            return "{" + s + "}";
    }
    std::ostringstream os;
    os.imbue(std::locale::classic());
    os << std::setprecision(9) << v;
    return "{" + os.str() + "}";
}

inline std::string FloatValueLiteral(double v)
{
    if (!std::isfinite(v))
        v = 0.0;
    std::ostringstream os;
    os.imbue(std::locale::classic());
    os << std::setprecision(9) << v;
    std::string s = os.str();
    if (s == "-0")
        s = "0";
    return "{" + s + "}";
}

inline std::string IntLiteral(std::int64_t v)
{
    return "{" + std::to_string(v) + "}";
}

inline bool NearFloat(float a, float b, float tol = 1e-4f)
{
    return std::isfinite(a) && std::fabs(a - b) <= tol * std::max(1.0f, std::fabs(b));
}

inline float BitsToFloat(std::uint32_t bits)
{
    float f = 0.0f;
    std::memcpy(&f, &bits, 4);
    return f;
}

inline const Own::MovedLayout* FindLayoutByNewHash(std::uint32_t newHash)
{
    for (const auto& m : Own::SageMovedLayouts())
        if (m.new_hash == newHash)
            return &m;
    return nullptr;
}

inline std::uint32_t ReverseMemberOffset(const Own::MovedLayout* moved, std::uint32_t newOffset)
{
    if (!moved)
        return newOffset;
    for (const auto& m : moved->members)
    {
        if (m.new_start < 0)
            continue;
        const std::uint32_t ns = std::uint32_t(m.new_start);
        const std::uint32_t len = m.old_end - m.old_start;
        if (newOffset >= ns && newOffset < ns + len)
            return m.old_start + (newOffset - ns);
    }
    return newOffset;
}

inline std::uint32_t ReverseResourceIndex(const Own::MovedLayout* moved, std::uint32_t newIndex)
{
    if (!moved)
        return newIndex;
    for (const auto& r : moved->resources)
    {
        if (r.new_index >= 0 && std::uint32_t(r.new_index) == newIndex)
            return r.old_index;
    }
    return newIndex;
}

inline bool TryCanonicalVaryingOrders(const std::array<std::uint8_t, 20>& hash, const std::vector<Sage::Varying>& list)
{
    if (Sage::VaryingHash(list) == hash)
        return true;
    // UE 4.27's GLSL cross-compiler frequently places VertexFactory interpolants first and material UVs
    // (in_texcoord0..3) at the end of the hashed varying container.
    std::vector<Sage::Varying> vfFirst, uvTail;
    for (const auto& v : list)
    {
        if (v.first == "in_texcoord0" || v.first == "in_texcoord1" || v.first == "in_texcoord2" ||
            v.first == "in_texcoord3")
            uvTail.push_back(v);
        else
            vfFirst.push_back(v);
    }
    if (!uvTail.empty() && !vfFirst.empty())
    {
        std::vector<Sage::Varying> m = vfFirst;
        m.insert(m.end(), uvTail.begin(), uvTail.end());
        if (Sage::VaryingHash(m) == hash)
            return true;
        if (uvTail.size() > 1)
        {
            std::vector<Sage::Varying> m2 = vfFirst;
            for (auto it = uvTail.rbegin(); it != uvTail.rend(); ++it)
                m2.push_back(*it);
            if (Sage::VaryingHash(m2) == hash)
                return true;
        }
    }
    std::vector<Sage::Varying> rev(list.rbegin(), list.rend());
    return Sage::VaryingHash(rev) == hash;
}

inline std::vector<Sage::Varying> RecoverVaryingsBounded(const std::array<std::uint8_t, 20>& hash,
                                                         const std::vector<int>& declared, bool& found)
{
    found = false;
    if (Sage::VaryingHash({}) == hash)
    {
        found = true;
        return {};
    }
    static const std::vector<std::string> Extended = {
        "in_texcoord10_centroid", "in_texcoord11_centroid", "in_texcoord10", "in_texcoord11",
        "in_color0", "in_color1", "in_texcoord0", "in_texcoord1", "in_texcoord2", "in_texcoord3",
        "in_texcoord4", "in_texcoord5", "in_texcoord6", "in_texcoord7", "in_texcoord8", "in_texcoord9"};
    const int top = declared.empty() ? 0 : *std::max_element(declared.begin(), declared.end());
    std::vector<int> free;
    for (int l = 0; l <= top; ++l)
        if (std::find(declared.begin(), declared.end(), l) == declared.end())
            free.push_back(l);
    // Pass 1: Fast canonical UE4 orders without k! permutation blowup (supports up to k=10).
    for (int pass = 0; pass < 2; ++pass)
    {
        const auto& order = pass == 0 ? Sage::InterpolantOrder() : Extended;
        const std::size_t maxExtra =
            pass == 0 ? std::min<std::size_t>(free.size(), 3) : std::min<std::size_t>(free.size(), 1);
        for (std::size_t extra = 0; extra <= maxExtra; ++extra)
        {
            std::vector<bool> pick(free.size(), false);
            std::fill(pick.begin(), pick.begin() + std::ptrdiff_t(extra), true);
            do
            {
                std::vector<int> locs = declared;
                for (std::size_t i = 0; i < free.size(); ++i)
                    if (pick[i])
                        locs.push_back(free[i]);
                std::sort(locs.begin(), locs.end());
                const std::size_t k = locs.size();
                if (k == 0 || k > order.size() || k > 10)
                    continue;
                std::vector<bool> take(order.size(), false);
                std::fill(take.begin(), take.begin() + std::ptrdiff_t(k), true);
                do
                {
                    std::vector<Sage::Varying> list;
                    list.reserve(k);
                    for (std::size_t i = 0, j = 0; i < order.size(); ++i)
                        if (take[i])
                            list.emplace_back(order[i], locs[j++]);
                    if (TryCanonicalVaryingOrders(hash, list))
                    {
                        found = true;
                        return list;
                    }
                } while (std::prev_permutation(take.begin(), take.end()));
            } while (std::prev_permutation(pick.begin(), pick.end()));
        }
    }
    // Pass 2: Bounded general permutation fallback (capped at 30,000 SHA-1 evaluations so misses never stall).
    const auto& order = Sage::InterpolantOrder();
    std::size_t used = 0;
    constexpr std::size_t kMaxHashes = 30000;
    for (std::size_t extra = 0; extra <= std::min<std::size_t>(free.size(), 2) && used < kMaxHashes; ++extra)
    {
        std::vector<bool> pick(free.size(), false);
        std::fill(pick.begin(), pick.begin() + std::ptrdiff_t(extra), true);
        do
        {
            std::vector<int> locs = declared;
            for (std::size_t i = 0; i < free.size(); ++i)
                if (pick[i])
                    locs.push_back(free[i]);
            std::sort(locs.begin(), locs.end());
            const std::size_t k = locs.size();
            if (k == 0 || k > order.size() || k > 6)
                continue;
            std::vector<bool> take(order.size(), false);
            std::fill(take.begin(), take.begin() + std::ptrdiff_t(k), true);
            do
            {
                std::vector<Sage::Varying> list;
                list.reserve(k);
                for (std::size_t i = 0, j = 0; i < order.size(); ++i)
                    if (take[i])
                        list.emplace_back(order[i], locs[j++]);
                std::vector<std::size_t> perm(k);
                for (std::size_t i = 0; i < k; ++i)
                    perm[i] = i;
                do
                {
                    if (++used > kMaxHashes)
                        return {};
                    std::vector<Sage::Varying> hashed;
                    hashed.reserve(k);
                    for (auto i : perm)
                        hashed.push_back(list[i]);
                    if (Sage::VaryingHash(hashed) == hash)
                    {
                        found = true;
                        return list;
                    }
                } while (std::next_permutation(perm.begin(), perm.end()));
            } while (std::prev_permutation(take.begin(), take.end()));
        } while (std::prev_permutation(pick.begin(), pick.end()));
    }
    return {};
}

inline std::vector<Sage::Varying> RecoverVaryingsCached(const std::array<std::uint8_t, 20>& hash,
                                                        const std::vector<int>& declared, bool& found)
{
    struct CacheKey
    {
        std::array<std::uint8_t, 20> hash;
        std::vector<int> declared;
        bool operator<(const CacheKey& o) const
        {
            return hash != o.hash ? hash < o.hash : declared < o.declared;
        }
    };
    static std::mutex mu;
    static std::map<CacheKey, std::pair<bool, std::vector<Sage::Varying>>> cache;
    const CacheKey key{hash, declared};
    {
        std::lock_guard<std::mutex> lock(mu);
        auto it = cache.find(key);
        if (it != cache.end())
        {
            found = it->second.first;
            return it->second.second;
        }
    }
    bool ok = false;
    auto list = RecoverVaryingsBounded(hash, declared, ok);
    {
        std::lock_guard<std::mutex> lock(mu);
        if (cache.size() < 4096)
            cache.emplace(key, std::make_pair(ok, list));
    }
    found = ok;
    return list;
}

struct SlotMap
{
    std::map<unsigned, unsigned> texSlot;     // Switch 2 c[0x10] slot -> Switch 1 texture slot (0..)
    std::map<unsigned, unsigned> sampSlot;    // Switch 2 c[0x10] slot -> Switch 1 sampler slot (0..)
    std::map<unsigned, unsigned> storageSlot; // Switch 2 c[0x10] slot -> Switch 1 storage slot (0..)
};

inline std::vector<std::uint32_t> RemapSageTableToSwitch(const std::vector<std::uint32_t>& table,
                                                         const std::vector<std::uint32_t>& newHashes,
                                                         const std::map<unsigned, unsigned>& slotMap,
                                                         const std::map<unsigned, unsigned>* altSlotMap = nullptr)
{
    std::vector<std::uint32_t> out = table;
    std::size_t head = out.size();
    for (std::size_t i = 0; i < out.size(); ++i)
    {
        if (out[i] == 0xffffffffu)
        {
            head = i;
            break;
        }
        if (out[i])
        {
            head = out[i];
            break;
        }
    }
    for (std::size_t i = head; i < out.size() && out[i] != 0xffffffffu; ++i)
    {
        const std::uint32_t row = out[i];
        const unsigned buf = (row >> 24) & 0xffu;
        unsigned res = (row >> 8) & 0xffffu;
        const unsigned oldSlot = row & 0xffu;
        if (buf < newHashes.size())
            res = ReverseResourceIndex(FindLayoutByNewHash(newHashes[buf]), res);
        unsigned newSlot = oldSlot;
        auto it = slotMap.find(oldSlot);
        if (it != slotMap.end())
            newSlot = it->second;
        else if (altSlotMap)
        {
            auto it2 = altSlotMap->find(oldSlot);
            if (it2 != altSlotMap->end())
                newSlot = it2->second;
        }
        out[i] = (buf << 24) | ((res & 0xffffu) << 8) | (newSlot & 0xffu);
    }
    return out;
}

inline SlotMap BuildSlotMap(const Own::Payload& p, const Own::NativeProgram& prog)
{
    SlotMap sm;
    // Detect which c[0x10] slots are used as 64-bit global/storage addresses (read at +4 or ULDC.64).
    std::set<unsigned> storageCandidates;
    for (const auto& ins : prog.instructions)
    {
        const unsigned op = ins.Opcode(), form = (op >> 9) & 7, base = op & 0x1ff;
        if ((op == 0xab9 || op == 0xabb) && ins.ConstBank() == 0x10)
        {
            if (ins.Bits(73, 3) == 5 || (ins.ConstOffset() % 16) == 4)
                storageCandidates.insert(ins.ConstOffset() / 16);
        }
        else if (((form == 3 || form == 5) && base < 0x100) || op == 0xb82)
        {
            if (ins.ConstBank() == 0x10 && (ins.ConstOffset() % 16) == 4)
                storageCandidates.insert(ins.ConstOffset() / 16);
        }
    }
    std::set<unsigned> texSet, sampSet, sboSet;
    for (unsigned s : Own::TableSlots(p.bindings.textures))
        texSet.insert(s);
    for (unsigned s : Own::TableSlots(p.bindings.samplers))
        sampSet.insert(s);
    for (unsigned s : Own::TableSlots(p.bindings.srv))
    {
        if (storageCandidates.count(s) && !texSet.count(s))
            sboSet.insert(s);
        else
            texSet.insert(s);
    }
    unsigned nextTex = 0, nextSamp = 0, nextSbo = 0;
    for (unsigned s : texSet)
        sm.texSlot[s] = nextTex++;
    for (unsigned s : sampSet)
        sm.sampSlot[s] = nextSamp++;
    for (unsigned s : sboSet)
        sm.storageSlot[s] = nextSbo++;
    return sm;
}

inline CustomMaterial::ShaderBindings LiftBindings(const Own::Payload& p, const Own::NativeProgram& prog,
                                                   const SlotMap& sm)
{
    CustomMaterial::ShaderBindings out;
    out.version = CustomMaterial::kRenderBindingVersion;
    out.resource_bits = p.bindings.resource_bits;
    out.layout_hashes = p.bindings.layout_hashes;
    for (auto& h : out.layout_hashes)
        if (const auto* moved = FindLayoutByNewHash(h))
            h = moved->old_hash;
    out.textures = RemapSageTableToSwitch(p.bindings.textures, p.bindings.layout_hashes, sm.texSlot);
    out.samplers = RemapSageTableToSwitch(p.bindings.samplers, p.bindings.layout_hashes, sm.sampSlot);
    out.srv = RemapSageTableToSwitch(p.bindings.srv, p.bindings.layout_hashes, sm.texSlot, &sm.storageSlot);
    out.uav = p.bindings.uav;
    out.counts = {{std::uint8_t(sm.texSlot.size()), std::uint8_t(sm.sampSlot.size()), p.bindings.counts[2],
                   std::uint8_t(sm.storageSlot.size()), 0}};
    out.default_sampler = -1;

    if (p.bindings.stage == Own::Stage::Pixel)
    {
        const auto facts = Own::ReadHeaderFacts(prog.header);
        unsigned outMask = 0;
        for (unsigned rt = 0; rt < 8; ++rt)
        {
            if ((facts.omap_target >> (rt * 4)) & 0xfu)
            {
                outMask |= (1u << rt);
                out.outputs.push_back({"out_Target" + std::to_string(rt), std::int32_t(rt)});
            }
        }
        if (facts.writes_depth)
            outMask |= 0x8000u;
        out.inout_mask = outMask;

        const auto declared = Sage::DeclaredAttributes(prog.header);
        bool found = false;
        const auto varyings = RecoverVaryingsCached(p.bindings.hash, declared, found);
        if (!found)
            throw std::runtime_error("sage decompile: could not recover pixel input varying names from hash");
        for (const auto& v : varyings)
            out.inputs.push_back({v.first, std::int32_t(v.second)});
    }
    return out;
}

// Structured forward-branch regions (IF / ELSE / ENDIF) recovered from SM86 BRA instructions.
struct BranchPlan
{
    // insIdx -> emit "IF <cond>" before instruction insIdx (for @P BRA target -> skip body if P is true, so IF EQ.x)
    struct IfHead
    {
        unsigned pred = 7;
        bool enterWhenTrue = true; // true: enter body when pred != 0; false: enter when pred == 0
        std::size_t elseAt = 0;    // 0 if no else, else index of unconditional BRA at end of then-block
        std::size_t joinAt = 0;    // index where ENDIF is placed before
    };
    struct KillBranch
    {
        unsigned pred = 7;
        bool killWhenTrue = true;
    };
    std::map<std::size_t, IfHead> ifs;
    std::map<std::size_t, KillBranch> killOnBranch;
    std::set<std::size_t> skipInsn;
    std::set<std::size_t> skipElseBra;        // unconditional BRA at end of then-block (replaced by ELSE)
    std::map<std::size_t, int> endifsBefore;  // insIdx -> number of ENDIFs to emit before insIdx
    std::set<std::size_t> backwardBranches;   // loop branches (emit REP/BRK marker so lighting loops refuse if run)
};

inline BranchPlan AnalyzeBranches(const std::vector<Own::Instruction>& insns)
{
    BranchPlan plan;
    const std::size_t n = insns.size();
    auto isIgnorable = [](const Own::Instruction& x) {
        const unsigned o = x.Opcode();
        return o == 0x918 || o == 0x91a || o == 0x941 || o == 0x945 || o == 0x948;
    };
    struct Pending { std::size_t start, elseAt, joinAt; };
    std::vector<Pending> stack;
    for (std::size_t k = 0; k < n; ++k)
    {
        const auto& ins = insns[k];
        if (ins.Opcode() != 0x947)
            continue;
        if (Own::IsSelfBranch(ins))
            continue;
        const std::int64_t rel = std::int64_t(std::int32_t(ins.words[1])) / 16;
        const std::int64_t dst = std::int64_t(k) + 1 + rel;
        if (dst < 0 || std::size_t(dst) >= n)
            continue;
        const std::size_t target = std::size_t(dst);
        if (target <= k)
        {
            plan.backwardBranches.insert(k);
            continue;
        }
        const unsigned p = ins.Predicate();
        const bool pn = ins.PredicateNegated();
        if (p == 7 && !pn)
        {
            // Unconditional forward branch: check if this is an ELSE jump of an active IF.
            continue;
        }
        // Idiom 1: conditional forward BRA to an unconditional KILL block (@P BRA kill_block).
        // Treat as a guarded KIL at k rather than wrapping the rest of the shader in an IF.
        std::size_t firstTarget = target;
        while (firstTarget < n && isIgnorable(insns[firstTarget]))
            ++firstTarget;
        if (firstTarget < n && insns[firstTarget].Opcode() == 0x95b && insns[firstTarget].Predicate() == 7)
        {
            plan.killOnBranch[k] = {p, !pn};
            if (target > 0)
            {
                std::size_t prev = target - 1;
                while (prev > 0 && isIgnorable(insns[prev]))
                    --prev;
                const auto& pi = insns[prev];
                if ((pi.Opcode() == 0x94d || pi.Opcode() == 0x947) && pi.Predicate() == 7 && !pi.PredicateNegated())
                    plan.skipInsn.insert(firstTarget);
            }
            continue;
        }
        // Idiom 2: conditional forward BRA skipping a tiny KILL-only block (@!P BRA skip; KILL; [EXIT;] skip:).
        bool onlyKill = false;
        bool validSkip = true;
        std::vector<std::size_t> toSkip;
        for (std::size_t j = k + 1; j < target; ++j)
        {
            if (isIgnorable(insns[j]))
                continue;
            const unsigned jo = insns[j].Opcode();
            if (jo == 0x95b && insns[j].Predicate() == 7)
            {
                onlyKill = true;
                toSkip.push_back(j);
            }
            else if (jo == 0x94d && insns[j].Predicate() == 7)
            {
                toSkip.push_back(j);
            }
            else
            {
                validSkip = false;
                break;
            }
        }
        if (onlyKill && validSkip)
        {
            plan.killOnBranch[k] = {p, pn};
            for (std::size_t j : toSkip)
                plan.skipInsn.insert(j);
            continue;
        }
        // Conditional forward branch: if condition holds, jump to `target` (skipping k+1..target-1).
        // Therefore the body k+1..target-1 executes when the branch is NOT taken.
        std::size_t elseAt = 0, joinAt = target;
        if (target > k + 1 && insns[target - 1].Opcode() == 0x947 && insns[target - 1].Predicate() == 7 &&
            !insns[target - 1].PredicateNegated() && !Own::IsSelfBranch(insns[target - 1]))
        {
            const std::int64_t erel = std::int64_t(std::int32_t(insns[target - 1].words[1])) / 16;
            const std::int64_t edst = std::int64_t(target - 1) + 1 + erel;
            if (edst > std::int64_t(target) && std::size_t(edst) < n)
            {
                elseAt = target - 1;
                joinAt = std::size_t(edst);
            }
        }
        // Enforce strict nesting: only admit if joinAt does not cross any outer open region's boundary.
        bool wellNested = true;
        for (const auto& open : stack)
        {
            if (k < open.joinAt && joinAt > open.joinAt)
                wellNested = false;
            if (open.elseAt && k < open.elseAt && joinAt > open.elseAt)
                wellNested = false;
        }
        if (!wellNested)
            continue;
        BranchPlan::IfHead head;
        head.pred = p;
        head.enterWhenTrue = pn; // @!P BRA skips when P==0 -> body runs when P!=0
        head.elseAt = elseAt;
        head.joinAt = joinAt;
        plan.ifs[k] = head;
        if (elseAt)
            plan.skipElseBra.insert(elseAt);
        plan.endifsBefore[joinAt]++;
        stack.push_back({k, elseAt, joinAt});
        // Pop any closed regions before moving on (we also clean up dynamically below).
        while (!stack.empty() && stack.back().joinAt <= k)
            stack.pop_back();
    }
    return plan;
}

// Track known float values loaded into scalar registers for anchor recognition.
struct AnchorScan
{
    // Index -> synthetic vector anchor lines to emit right before instruction `idx`
    std::map<std::size_t, std::vector<std::string>> before;
    // Index -> synthetic vector anchor lines to emit right after instruction `idx`
    std::map<std::size_t, std::vector<std::string>> after;
};

inline bool GetImmFloat(const Own::Instruction& ins, float& out)
{
    const unsigned op = ins.Opcode(), form = (op >> 9) & 7;
    if (form == 2 || form == 4)
    {
        out = BitsToFloat(ins.words[1]);
        return std::isfinite(out);
    }
    return false;
}

// Scans SM86 instructions to recognize UE 4.27's scalarized lighting-boundary patterns and emit canonical vector
// NVASM anchor lines (without changing register semantics) so FindMaterialAnchors & FindMaterialMaskAnchor match.
inline AnchorScan ScanLitAnchors(const std::vector<Own::Instruction>& insns, int tangentZLoc)
{
    AnchorScan scan;
    const std::size_t n = insns.size();

    // Track per-instruction constant float known in each register and TangentZ (in_texcoord11) component carriers.
    std::vector<std::array<bool, 256>> hasConst(n + 1);
    std::vector<std::array<float, 256>> constVal(n + 1);
    std::vector<std::array<int, 256>> tzComp(n + 1); // -1 or 0..2 for TangentZ.x/y/z
    hasConst[0].fill(false);
    constVal[0].fill(0.0f);
    tzComp[0].fill(-1);
    std::array<int, 256> rawTz{};
    rawTz.fill(-1);
    std::set<unsigned> invW, wReg;

    auto writesGpr = [](const Own::Instruction& ins) -> bool {
        const unsigned op = ins.Opcode(), base = op & 0x1ff;
        if (ins.Dst() >= 255) return false;
        // Uniform datapath ops (bit 91 or ULDC/ULOP3/UMOV/UIADD3/USHF/VOTE.U) write UR, never R.
        if (op == 0xab9 || op == 0xabb || op == 0x292 || op == 0x892 || op == 0x882 || op == 0xc82 ||
            op == 0x890 || op == 0x899 || op == 0x886)
            return false;
        // Control flow, barriers, stores, predicate-only writers never write R.
        if (op == 0x918 || op == 0x91a || op == 0x941 || op == 0x942 || op == 0x944 || op == 0x945 ||
            op == 0x947 || op == 0x948 || op == 0x94d || op == 0x950 || op == 0x95b || op == 0x387 ||
            op == 0x804 || op == 0x81c || base == 0x00b || base == 0x00c)
            return false;
        return true;
    };

    for (std::size_t k = 0; k < n; ++k)
    {
        hasConst[k + 1] = hasConst[k];
        constVal[k + 1] = constVal[k];
        tzComp[k + 1] = tzComp[k];
        const auto& ins = insns[k];
        const unsigned op = ins.Opcode(), form = (op >> 9) & 7, base = op & 0x1ff;
        const unsigned dst = ins.Dst();
        if (op == 0x326 && dst < 255) // IPA
        {
            const unsigned addr = ins.Bits(64, 8) * 4;
            const unsigned freq = ins.Bits(78, 2);
            hasConst[k + 1][dst] = false;
            tzComp[k + 1][dst] = -1;
            rawTz[dst] = -1;
            if (addr == 0x7c) invW.insert(dst);
            else if (tangentZLoc >= 0 && addr >= unsigned(0x80 + 16 * tangentZLoc) &&
                     addr < unsigned(0x80 + 16 * tangentZLoc + 12))
            {
                const int comp = int((addr - unsigned(0x80 + 16 * tangentZLoc)) / 4);
                if (freq == 0) rawTz[dst] = comp;
                else tzComp[k + 1][dst] = comp;
            }
            continue;
        }
        if (base == 0x108 && ins.Bits(74, 6) == 4 && form == 1 && dst < 255) // MUFU.RCP
        {
            if (invW.count(ins.Bits(32, 8))) wReg.insert(dst);
            hasConst[k + 1][dst] = false;
            tzComp[k + 1][dst] = -1;
            rawTz[dst] = -1;
            continue;
        }
        if (base == 0x020 && form == 1 && dst < 255) // FMUL
        {
            const unsigned ra = ins.SrcA(), rb = ins.Bits(32, 8);
            int matched = -1;
            if (wReg.count(ra) && rb < 255 && rawTz[rb] >= 0) matched = rawTz[rb];
            else if (wReg.count(rb) && ra < 255 && rawTz[ra] >= 0) matched = rawTz[ra];
            hasConst[k + 1][dst] = false;
            tzComp[k + 1][dst] = matched;
            rawTz[dst] = -1;
            continue;
        }
        if (writesGpr(ins))
        {
            rawTz[dst] = -1;
            tzComp[k + 1][dst] = -1;
            if (base == 0x002 && !ins.Bits(91, 1) && form == 4 && ins.Predicate() == 7)
            {
                hasConst[k + 1][dst] = true;
                constVal[k + 1][dst] = BitsToFloat(ins.words[1]);
            }
            else if (base == 0x024 && form == 2 && ins.SrcA() == 255 && ins.SrcC() == 255 && ins.Predicate() == 7)
            {
                hasConst[k + 1][dst] = true;
                constVal[k + 1][dst] = BitsToFloat(ins.words[1]);
            }
            else if (base == 0x002 && !ins.Bits(91, 1) && form == 1 && ins.Predicate() == 7)
            {
                const unsigned s = ins.Bits(32, 8);
                if (s == 255)
                {
                    hasConst[k + 1][dst] = true;
                    constVal[k + 1][dst] = 0.0f;
                }
                else if (s < 255 && hasConst[k][s])
                {
                    hasConst[k + 1][dst] = true;
                    constVal[k + 1][dst] = constVal[k][s];
                }
                else
                    hasConst[k + 1][dst] = false;
                if (s < 255) tzComp[k + 1][dst] = tzComp[k][s];
            }
            else
            {
                hasConst[k + 1][dst] = false;
            }
        }
    }

    auto regFloat = [&](std::size_t k, unsigned r, bool neg, float& out) -> bool {
        if (r == 255)
        {
            out = 0.0f;
            return true;
        }
        if (r < 255 && hasConst[k][r])
        {
            out = neg ? -constVal[k][r] : constVal[k][r];
            return std::isfinite(out);
        }
        return false;
    };

    // Helper: decode FFMA operands (a, aNeg, b, bNeg, bIsImm, bImm, c, cNeg, cIsImm, cImm)
    struct FmaInfo
    {
        bool ok = false;
        unsigned dst = 255, a = 255, b = 255, c = 255;
        bool aNeg = false, bNeg = false, cNeg = false;
        bool bIsImm = false, cIsImm = false;
        float bImm = 0.0f, cImm = 0.0f;
    };
    auto decodeFma = [&](std::size_t k) -> FmaInfo {
        FmaInfo f;
        const auto& ins = insns[k];
        const unsigned op = ins.Opcode(), form = (op >> 9) & 7, base = op & 0x1ff;
        if (base != 0x023 || ins.Predicate() != 7)
            return f;
        f.ok = true;
        f.dst = ins.Dst();
        f.a = ins.SrcA();
        f.aNeg = ins.Bits(72, 1) != 0;
        if (form == 1)
        {
            f.b = ins.Bits(32, 8);
            f.bNeg = ins.Bits(63, 1) != 0;
            f.c = ins.SrcC();
            f.cNeg = ins.Bits(75, 1) != 0;
        }
        else if (form == 2)
        {
            f.b = ins.SrcC();
            f.bNeg = ins.Bits(75, 1) != 0;
            f.cIsImm = true;
            f.cImm = BitsToFloat(ins.words[1]);
        }
        else if (form == 4)
        {
            f.bIsImm = true;
            f.bImm = BitsToFloat(ins.words[1]);
            f.c = ins.SrcC();
            f.cNeg = ins.Bits(75, 1) != 0;
        }
        else
            f.ok = false;
        return f;
    };

    // Order 3 scalar RGB channel definitions (defIdx[0..2], dstReg[0..2]) into {idxForR, idxForG, idxForB}
    // by forward dataflow taint propagation to the pixel shader color outputs R0 (R), R1 (G), R2 (B).
    auto orderRGBPass = [&](const std::array<std::size_t, 3>& defIdx, const std::array<unsigned, 3>& dstReg,
                            bool dropMixed, std::array<int, 3>& outPerm) -> bool {
        std::size_t start = std::min({defIdx[0], defIdx[1], defIdx[2]});
        std::array<std::uint8_t, 256> taint{};
        std::map<std::int32_t, std::uint8_t> stackTaint;
        std::array<std::uint8_t, 3> exitTaint{0, 0, 0};
        std::array<std::uint8_t, 3> lastSingle{0, 0, 0};
        bool sawExit = false;
        struct TaintState
        {
            std::array<std::uint8_t, 256> reg{};
            std::map<std::int32_t, std::uint8_t> stk;
        };
        std::map<std::size_t, TaintState> joins;
        bool live = true;
        auto mergeIntoJoin = [&](std::size_t target) {
            auto jt = joins.find(target);
            if (jt == joins.end())
            {
                joins.emplace(target, TaintState{taint, stackTaint});
                return;
            }
            for (int r = 0; r < 256; ++r)
                jt->second.reg[r] |= taint[r];
            for (const auto& kv : stackTaint)
                jt->second.stk[kv.first] |= kv.second;
        };
        auto rd = [&](unsigned r) -> std::uint8_t { return r < 255 ? taint[r] : 0; };
        auto store = [&](unsigned d, std::uint8_t m, unsigned pred) {
            if (d >= 255)
                return;
            std::uint8_t v = (pred == 7) ? m : std::uint8_t(taint[d] | m);
            if (dropMixed && v != 0 && v != 1 && v != 2 && v != 4)
                v = 0;
            taint[d] = v;
            if (d < 3 && (v == 1 || v == 2 || v == 4))
                lastSingle[d] = v;
        };
        for (std::size_t t = start; t < n; ++t)
        {
            auto jt = joins.find(t);
            if (jt != joins.end())
            {
                if (!live)
                {
                    taint = jt->second.reg;
                    stackTaint = jt->second.stk;
                }
                else
                {
                    for (int r = 0; r < 256; ++r)
                        taint[r] |= jt->second.reg[r];
                    for (const auto& kv : jt->second.stk)
                        stackTaint[kv.first] |= kv.second;
                }
                if (dropMixed)
                {
                    for (int r = 0; r < 256; ++r)
                        if (taint[r] != 0 && taint[r] != 1 && taint[r] != 2 && taint[r] != 4)
                            taint[r] = 0;
                }
                live = true;
                joins.erase(jt);
            }
            bool isDef = false;
            for (int c = 0; c < 3; ++c)
            {
                if (t == defIdx[c])
                {
                    live = true;
                    if (dstReg[c] < 255)
                        taint[dstReg[c]] = std::uint8_t(1u << c);
                    isDef = true;
                    break;
                }
            }
            if (isDef || !live)
                continue;
            const auto& ins = insns[t];
            const unsigned op = ins.Opcode(), form = (op >> 9) & 7, base = op & 0x1ff;
            if (op == 0x94d) // EXIT
            {
                for (int c = 0; c < 3; ++c)
                    exitTaint[c] |= taint[c];
                sawExit = true;
                if (ins.Predicate() == 7 && !ins.PredicateNegated())
                    live = false;
                continue;
            }
            if (op == 0x947) // BRA
            {
                if (!Own::IsSelfBranch(ins))
                {
                    const std::int64_t rel = std::int64_t(std::int32_t(ins.words[1])) / 16;
                    const std::int64_t dst = std::int64_t(t) + 1 + rel;
                    if (dst > std::int64_t(t) && std::size_t(dst) < n)
                    {
                        mergeIntoJoin(std::size_t(dst));
                        if (ins.Predicate() == 7 && !ins.PredicateNegated())
                            live = false;
                    }
                }
                continue;
            }
            if (op == 0x95b || op == 0x945 || op == 0x941 || op == 0x918 || op == 0x91a ||
                op == 0x942 || op == 0x943)
                continue;
            if (base >= 0x080 && base <= 0x0ff)
                continue;
            if (op == 0x387) // STL [addr + off], data
            {
                std::int32_t off = std::int32_t(ins.Bits(40, 24));
                if (off & 0x800000)
                    off |= ~0xffffff;
                stackTaint[off] = rd(ins.Bits(32, 8));
                continue;
            }
            if (op == 0x983) // LDL dst, [addr + off]
            {
                std::int32_t off = std::int32_t(ins.Bits(40, 24));
                if (off & 0x800000)
                    off |= ~0xffffff;
                const auto it = stackTaint.find(off);
                store(ins.Dst(), it != stackTaint.end() ? it->second : 0, ins.Predicate());
                continue;
            }
            if (op == 0x361 || op == 0xb60 || op == 0xf60 || op == 0x367 || op == 0xb66 || op == 0xf66 ||
                op == 0x364 || op == 0xb63 || op == 0xf63 || op == 0x370 || op == 0xb6f)
            {
                const unsigned d0 = ins.Dst(), d1 = ins.Bits(64, 8);
                if (ins.Predicate() == 7)
                {
                    if (d0 < 255) taint[d0] = 0;
                    if (d0 + 1 < 255) taint[d0 + 1] = 0;
                    if (d1 < 255) taint[d1] = 0;
                    if (d1 + 1 < 255) taint[d1 + 1] = 0;
                }
                continue;
            }
            if (op == 0x326 || op == 0xb82 || op == 0x919 || op == 0x381 || op == 0x981 || op == 0x984 ||
                op == 0x91c)
            {
                const unsigned d = ins.Dst();
                if (d < 255 && ins.Predicate() == 7)
                    taint[d] = 0;
                continue;
            }
            if (base == 0x00b || base == 0x00c || base == 0x01c || base == 0x00d || base == 0x01d)
                continue;
            std::uint8_t m = 0;
            if (op == 0x822) // FSWZADD
                m = rd(ins.SrcA()) | rd(ins.Bits(32, 8));
            else if (op == 0x389 || op == 0xf89) // SHFL
                m = rd(ins.SrcA());
            else if (base == 0x002 || base == 0x104 || base == 0x105 || base == 0x106 || base == 0x045 ||
                     base == 0x107 || base == 0x108 || base == 0x109 || base == 0x100 || base == 0x013)
            {
                if (form == 1)
                    m = rd(ins.Bits(32, 8));
            }
            else if (base == 0x020 || base == 0x021 || base == 0x009 || base == 0x007 || base == 0x008 ||
                     base == 0x00a || base == 0x017 || base == 0x030 || base == 0x032 || base == 0x03e)
            {
                m = rd(ins.SrcA());
                if (form == 1)
                    m |= rd(ins.Bits(32, 8));
            }
            else if (base == 0x023 || base == 0x031 || base == 0x010 || base == 0x012 || base == 0x016 ||
                     base == 0x019 || base == 0x024 || base == 0x025 || base == 0x011)
            {
                m = rd(ins.SrcA());
                if (form == 1)
                    m |= rd(ins.Bits(32, 8));
                if (form >= 1 && form <= 5)
                    m |= rd(ins.SrcC());
            }
            else
                continue;
            store(ins.Dst(), m, ins.Predicate());
        }
        auto extractPerm = [](const std::array<std::uint8_t, 3>& masks, std::array<int, 3>& perm) -> bool {
            if ((masks[0] | masks[1] | masks[2]) != 7u)
                return false;
            auto bitIndex = [](std::uint8_t m) -> int {
                if (m == 1u) return 0;
                if (m == 2u) return 1;
                if (m == 4u) return 2;
                return -1;
            };
            int i0 = bitIndex(masks[0]), i1 = bitIndex(masks[1]), i2 = bitIndex(masks[2]);
            if (i0 >= 0 && i1 >= 0 && i2 >= 0)
            {
                perm = {i0, i1, i2};
                return true;
            }
            // UE Fresnel (saturate(50 * F0.g)) mixes F0.g into all 3 specular channels, so exitTaint is
            // {R|G, G, B|G}: G is uniquely single-bit in R1, and stripping G isolates R in R0 and B in R2.
            if (i1 >= 0)
            {
                const std::uint8_t gBit = std::uint8_t(1u << i1);
                const int r = bitIndex(std::uint8_t(masks[0] & ~gBit));
                const int b = bitIndex(std::uint8_t(masks[2] & ~gBit));
                if (r >= 0 && b >= 0 && r != b && r != i1 && b != i1)
                {
                    perm = {r, i1, b};
                    return true;
                }
            }
            return false;
        };
        if (sawExit && extractPerm(exitTaint, outPerm))
            return true;
        if (extractPerm(lastSingle, outPerm))
            return true;
        return false;
    };
    auto orderRGB = [&](const std::array<std::size_t, 3>& defIdx,
                        const std::array<unsigned, 3>& dstReg) -> std::array<int, 3> {
        std::array<int, 3> perm{0, 1, 2};
        if (orderRGBPass(defIdx, dstReg, false, perm))
            return perm;
        if (orderRGBPass(defIdx, dstReg, true, perm))
            return perm;
        return {0, 1, 2};
    };

    // 1. Collect all DiffuseColor candidates: 3 scalar FFMA d_i, Met, -BC_i, BC_i within 64 instructions.
    //    (DBuffer decal alpha blends before BaseColor have the same shape lerp(x, 0, t), so we collect all
    //    candidates and pair with ComputeF0's BaseColor registers rather than stopping at the first match.)
    struct DiffCand
    {
        std::array<std::size_t, 3> idxs{0, 0, 0};
        std::array<unsigned, 3> dsts{255, 255, 255};
        std::array<unsigned, 3> bcs{255, 255, 255};
        unsigned met = 255;
        std::array<int, 3> perm{0, 1, 2};
        bool proven = false;
    };
    std::vector<DiffCand> diffCands;
    for (std::size_t k = 0; k < n; ++k)
    {
        const auto f0 = decodeFma(k);
        if (!f0.ok || f0.bIsImm || f0.cIsImm)
            continue;
        auto matchDiffuse = [&](const FmaInfo& f, unsigned& met, unsigned& bc) -> bool {
            if (!f.ok || f.bIsImm || f.cIsImm || f.cNeg || f.c >= 255)
                return false;
            if (f.b == f.c && f.bNeg && !f.aNeg && f.a < 255)
            {
                met = f.a;
                bc = f.c;
                return true;
            }
            if (f.a == f.c && f.aNeg && !f.bNeg && f.b < 255)
            {
                met = f.b;
                bc = f.c;
                return true;
            }
            return false;
        };
        unsigned met = 255, bc0 = 255;
        if (!matchDiffuse(f0, met, bc0))
            continue;
        std::vector<std::size_t> idxs{k};
        std::vector<unsigned> dsts{f0.dst};
        std::vector<unsigned> bcs{bc0};
        for (std::size_t j = k + 1; j < std::min(k + 64, n) && bcs.size() < 3; ++j)
        {
            const auto fj = decodeFma(j);
            unsigned mj = 255, bcj = 255;
            if (matchDiffuse(fj, mj, bcj) && mj == met && bcj != bc0 &&
                (bcs.size() < 2 || bcj != bcs[1]))
            {
                idxs.push_back(j);
                dsts.push_back(fj.dst);
                bcs.push_back(bcj);
            }
        }
        if (bcs.size() == 3)
        {
            DiffCand dc;
            dc.idxs = {idxs[0], idxs[1], idxs[2]};
            dc.dsts = {dsts[0], dsts[1], dsts[2]};
            dc.bcs = {bcs[0], bcs[1], bcs[2]};
            dc.met = met;
            dc.proven = orderRGBPass(dc.idxs, dc.dsts, false, dc.perm) ||
                        orderRGBPass(dc.idxs, dc.dsts, true, dc.perm);
            diffCands.push_back(dc);
            k = idxs[2];
        }
    }

    // 2. ComputeF0: 3 scalar FADD d_i, -Spec08, BC_i (register or immediate -Spec08) + 3 FFMA _, d_i, Met, Spec08
    //    Handles both constant Spec08 (e.g. 0.04) and variable Spec08 (from FMUL Spec, 0.08).
    bool foundF0 = false;
    int pairedDiffIdx = -1;
    for (std::size_t k = 0; k < n && !foundF0; ++k)
    {
        struct F0Sub
        {
            bool ok = false;
            bool isImm = false;
            unsigned dst = 255, bc = 255, specReg = 255;
            float specImm = 0.0f;
        };
        auto decodeF0Sub = [&](std::size_t idx) -> F0Sub {
            F0Sub s;
            const auto& ins = insns[idx];
            const unsigned op = ins.Opcode(), form = (op >> 9) & 7, base = op & 0x1ff;
            if (base != 0x021 || ins.Predicate() != 7)
                return s;
            s.dst = ins.Dst();
            if (form == 1)
            {
                if (ins.Bits(72, 1) && !ins.Bits(63, 1))
                    s.specReg = ins.SrcA(), s.bc = ins.Bits(32, 8);
                else if (!ins.Bits(72, 1) && ins.Bits(63, 1))
                    s.bc = ins.SrcA(), s.specReg = ins.Bits(32, 8);
                else
                    return s;
                s.ok = s.specReg < 255 && s.bc < 255;
            }
            else if (form == 2 && !ins.Bits(72, 1))
            {
                const float imm = BitsToFloat(ins.words[1]);
                if (imm < 0.0f && imm >= -0.0801f && ins.SrcA() < 255)
                {
                    s.isImm = true;
                    s.bc = ins.SrcA();
                    s.specImm = -imm;
                    s.ok = true;
                }
            }
            return s;
        };
        const auto s0 = decodeF0Sub(k);
        if (!s0.ok)
            continue;
        struct Pair
        {
            std::size_t subIdx;
            unsigned diffReg, bcReg;
            std::size_t fmaIdx = 0;
            unsigned fmaDst = 255;
            bool matched = false;
        };
        std::vector<Pair> pairs{{k, s0.dst, s0.bc}};
        for (std::size_t j = k + 1; j < std::min(k + 20, n) && pairs.size() < 3; ++j)
        {
            const auto sj = decodeF0Sub(j);
            if (!sj.ok || sj.isImm != s0.isImm)
                continue;
            if (s0.isImm ? NearFloat(sj.specImm, s0.specImm, 1e-6f) : (sj.specReg == s0.specReg))
                pairs.push_back({j, sj.dst, sj.bc});
        }
        if (pairs.size() != 3)
            continue;
        // Look for matching 3 FFMAs: dst = diffReg * Met + spec08
        unsigned met = 255;
        int matchedFmas = 0;
        std::size_t lastFmaIdx = k;
        for (std::size_t j = k + 1; j < std::min(k + 28, n); ++j)
        {
            const auto fj = decodeFma(j);
            if (!fj.ok || fj.bIsImm)
                continue;
            const bool cMatches = s0.isImm
                ? (fj.cIsImm && NearFloat(fj.cImm, s0.specImm, 1e-6f))
                : (!fj.cIsImm && fj.c == s0.specReg && !fj.cNeg);
            if (!cMatches)
                continue;
            for (auto& pr : pairs)
            {
                if (pr.matched)
                    continue;
                unsigned mCand = 255;
                if (fj.a == pr.diffReg && !fj.aNeg && !fj.bNeg && fj.b < 255)
                    mCand = fj.b;
                else if (fj.b == pr.diffReg && !fj.bNeg && !fj.aNeg && fj.a < 255)
                    mCand = fj.a;
                if (mCand < 255 && (met == 255 || met == mCand))
                {
                    met = mCand;
                    pr.fmaIdx = j;
                    pr.fmaDst = fj.dst;
                    pr.matched = true;
                    lastFmaIdx = j;
                    ++matchedFmas;
                    break;
                }
            }
        }
        if (matchedFmas == 3 && met < 255)
        {
            foundF0 = true;
            // Find a DiffuseColor candidate using the exact same 3 BaseColor registers (and same Metallic).
            std::array<int, 3> perm{0, 1, 2};
            bool permResolved = false;
            for (int di = int(diffCands.size()) - 1; di >= 0; --di)
            {
                const auto& dc = diffCands[size_t(di)];
                if (dc.met != met)
                    continue;
                std::array<int, 3> byDiff{-1, -1, -1};
                for (int ch = 0; ch < 3; ++ch)
                {
                    const unsigned bcWant = dc.bcs[dc.perm[ch]];
                    for (int p = 0; p < 3; ++p)
                        if (pairs[p].bcReg == bcWant)
                            byDiff[ch] = p;
                }
                if (byDiff[0] >= 0 && byDiff[1] >= 0 && byDiff[2] >= 0 &&
                    byDiff[0] != byDiff[1] && byDiff[1] != byDiff[2] && byDiff[0] != byDiff[2])
                {
                    pairedDiffIdx = di;
                    if (dc.proven)
                    {
                        perm = byDiff;
                        permResolved = true;
                    }
                    break;
                }
            }
            if (!permResolved)
                perm = orderRGB({pairs[0].fmaIdx, pairs[1].fmaIdx, pairs[2].fmaIdx},
                                {pairs[0].fmaDst, pairs[1].fmaDst, pairs[2].fmaDst});
            static const char C[4] = "xyz";
            for (int ch = 0; ch < 3; ++ch)
            {
                const int p = perm[ch];
                scan.before[pairs[p].subIdx].push_back("MOV.F V_F0_BC." + std::string(1, C[ch]) + ", R" +
                                                       std::to_string(pairs[p].bcReg) + ".x");
            }
            float constSpec08 = 0.0f;
            const bool hasConstSpec = s0.isImm
                ? ((constSpec08 = s0.specImm), true)
                : (regFloat(k, s0.specReg, false, constSpec08) && constSpec08 > 0.0f && constSpec08 <= 0.0801f);
            auto& out = scan.before[lastFmaIdx];
            if (hasConstSpec)
            {
                // Avoid IEEE float32 rounding (0.04f -> 0.0399999991) turning default Specular=0.5 into 0.49999998875.
                const double cleanVal = NearFloat(constSpec08, 0.04f, 1e-5f) ? 0.04 : double(constSpec08);
                const std::string negC = FloatValueLiteral(-cleanVal);
                const std::string posC = FloatValueLiteral(cleanVal);
                out.push_back("ADD.F V_F0_D.xyz, V_F0_BC, " + negC);
                out.push_back("MAD.F V_F0_OUT.xyz, R" + std::to_string(met) + ".x, V_F0_D, " + posC);
            }
            else
            {
                // Variable Specular: Spec08 = 0.08 * Specular -> recover Specular = Spec08 * 12.5
                out.push_back("MUL.F V_F0_SPEC.x, R" + std::to_string(s0.specReg) + ".x, {12.5}");
                out.push_back("MAD.F V_F0_D.xyz, -V_F0_SPEC.x, {0.08}, V_F0_BC");
                out.push_back("MAD.F V_F0_OUT.xyz, R" + std::to_string(met) + ".x, V_F0_D, R" +
                              std::to_string(s0.specReg) + ".x");
            }
        }
    }

    // Emit the chosen DiffuseColor candidate: prefer the one paired with ComputeF0, otherwise the last proven match.
    if (!diffCands.empty())
    {
        int chosen = pairedDiffIdx;
        if (chosen < 0)
        {
            for (int di = int(diffCands.size()) - 1; di >= 0; --di)
                if (diffCands[size_t(di)].proven) { chosen = di; break; }
        }
        if (chosen < 0)
            chosen = int(diffCands.size()) - 1;
        const auto& dc = diffCands[size_t(chosen)];
        static const char C[4] = "xyz";
        for (int ch = 0; ch < 3; ++ch)
        {
            const int p = dc.perm[ch];
            scan.before[dc.idxs[p]].push_back("MOV.F V_DIFF_BC." + std::string(1, C[ch]) + ", R" +
                                              std::to_string(dc.bcs[p]) + ".x");
        }
        scan.before[dc.idxs[2]].push_back("MAD.F V_DIFF_OUT.xyz, R" + std::to_string(dc.met) +
                                          ".x, -V_DIFF_BC, V_DIFF_BC");
    }

    // 2b. Fully rough non-metallic fallback (Metallic == 0, Roughness == 1): UE folds
    //     DiffuseColor + 0.45 * SpecularColor into 3 scalar FADD d_i, BC_i, 0.018.
    if (!foundF0 && diffCands.empty())
    {
        for (std::size_t k = 0; k < n; ++k)
        {
            auto decodeR1Add = [&](std::size_t idx, unsigned& dst, unsigned& bc, float& c) -> bool {
                const auto& ins = insns[idx];
                const unsigned op = ins.Opcode(), form = (op >> 9) & 7, base = op & 0x1ff;
                if (base != 0x021 || ins.Predicate() != 7 || ins.Dst() >= 255)
                    return false;
                dst = ins.Dst();
                if (form == 2 && !ins.Bits(72, 1) && ins.SrcA() < 255)
                {
                    c = BitsToFloat(ins.words[1]);
                    bc = ins.SrcA();
                    return NearFloat(c, 0.018f, 1e-4f);
                }
                if (form == 1 && !ins.Bits(72, 1) && !ins.Bits(63, 1))
                {
                    const unsigned ra = ins.SrcA(), rb = ins.Bits(32, 8);
                    float v = 0.0f;
                    if (ra < 255 && rb < 255)
                    {
                        if (regFloat(idx, rb, false, v) && NearFloat(v, 0.018f, 1e-4f))
                        {
                            bc = ra;
                            c = v;
                            return true;
                        }
                        if (regFloat(idx, ra, false, v) && NearFloat(v, 0.018f, 1e-4f))
                        {
                            bc = rb;
                            c = v;
                            return true;
                        }
                    }
                }
                return false;
            };
            unsigned d0 = 255, b0 = 255;
            float c0 = 0.0f;
            if (!decodeR1Add(k, d0, b0, c0))
                continue;
            std::vector<std::size_t> idxs{k};
            std::vector<unsigned> dsts{d0}, bcs{b0};
            for (std::size_t j = k + 1; j < std::min(k + 24, n) && bcs.size() < 3; ++j)
            {
                unsigned dj = 255, bj = 255;
                float cj = 0.0f;
                if (decodeR1Add(j, dj, bj, cj) && NearFloat(cj, c0, 1e-5f) &&
                    bj != b0 && (bcs.size() < 2 || bj != bcs[1]))
                {
                    idxs.push_back(j);
                    dsts.push_back(dj);
                    bcs.push_back(bj);
                }
            }
            if (bcs.size() == 3)
            {
                const auto perm = orderRGB({idxs[0], idxs[1], idxs[2]}, {dsts[0], dsts[1], dsts[2]});
                static const char C[4] = "xyz";
                for (int ch = 0; ch < 3; ++ch)
                {
                    const int p = perm[ch];
                    scan.before[idxs[p]].push_back("MOV.F V_R1_BC." + std::string(1, C[ch]) + ", R" +
                                                   std::to_string(bcs[p]) + ".x");
                }
                scan.before[idxs[2]].push_back("ADD.F V_R1_OUT.xyz, V_R1_BC, {0.018}");
                break;
            }
        }
    }

    // 3. EnvBRDFApprox (Roughness): FFMA _, Rrough, -0.0275, 0.0425 and FFMA _, Rrough, -0.572, 1.04
    bool foundRoughness = false;
    for (std::size_t k = 0; k < n && !foundRoughness; ++k)
    {
        const auto f = decodeFma(k);
        if (!f.ok || !f.cIsImm || !NearFloat(f.cImm, 0.0425f, 1e-3f))
            continue;
        unsigned rough = 255;
        float kVal = 0.0f;
        if (!f.bIsImm && regFloat(k, f.b, f.bNeg, kVal) && NearFloat(kVal, -0.0275f, 1e-3f) && !f.aNeg)
            rough = f.a;
        else if (f.bIsImm && NearFloat(f.bImm, -0.0275f, 1e-3f) && !f.aNeg)
            rough = f.a;
        else if (!f.bIsImm && regFloat(k, f.a, f.aNeg, kVal) && NearFloat(kVal, -0.0275f, 1e-3f) && !f.bNeg)
            rough = f.b;
        if (rough >= 255)
            continue;
        // Confirm a second EnvBRDFApprox term (1.04 or -0.04) on the same register nearby.
        bool confirmed = false;
        for (std::size_t j = k + 1; j < std::min(k + 40, n); ++j)
        {
            const auto fj = decodeFma(j);
            if (!fj.ok || !fj.cIsImm)
                continue;
            if ((NearFloat(fj.cImm, 1.04f, 1e-3f) || NearFloat(fj.cImm, -0.04f, 1e-3f)) &&
                (fj.a == rough || (!fj.bIsImm && fj.b == rough)))
            {
                confirmed = true;
                break;
            }
        }
        if (confirmed)
        {
            foundRoughness = true;
            scan.before[k].push_back("MAD.F V_BRDF_OUT, R" + std::to_string(rough) +
                                     ".x, {-1.0, -0.0275, -0.572, 0.022}, {1.0, 0.0425, 1.04, -0.04}");
        }
    }

    // 4. NormalWorld: detect tangent-to-world MAD with TangentZ (in_texcoord11) -> normalize(DP3 + RSQ + MUL.xyz),
    //    or direct normalize(TangentZ) when no normal map is used.
    bool foundNormalWorld = false;
    if (tangentZLoc >= 0)
    {
        const std::string tzAttr = "fragment.attrib[" + std::to_string(tangentZLoc) + "]";
        // 4a. Tangent-space normal transform: 3 FFMAs dst_c = tz_c * nz + acc_c (c = 0,1,2)
        for (std::size_t k = 0; k < n && !foundNormalWorld; ++k)
        {
            const auto f0 = decodeFma(k);
            if (!f0.ok || f0.bIsImm || f0.cIsImm || f0.aNeg || f0.bNeg || f0.cNeg)
                continue;
            auto matchTz = [&](std::size_t at, const FmaInfo& f, int& comp, unsigned& nz, unsigned& acc) -> bool {
                if (!f.ok || f.bIsImm || f.cIsImm || f.aNeg || f.bNeg || f.cNeg || f.c >= 255)
                    return false;
                if (f.a < 255 && tzComp[at][f.a] >= 0 && f.b < 255)
                {
                    comp = tzComp[at][f.a];
                    nz = f.b;
                    acc = f.c;
                    return true;
                }
                if (f.b < 255 && tzComp[at][f.b] >= 0 && f.a < 255)
                {
                    comp = tzComp[at][f.b];
                    nz = f.a;
                    acc = f.c;
                    return true;
                }
                return false;
            };
            int c0 = -1;
            unsigned nz = 255, acc0 = 255;
            if (!matchTz(k, f0, c0, nz, acc0))
                continue;
            std::array<bool, 3> have{false, false, false};
            std::array<unsigned, 3> accReg{255, 255, 255};
            std::array<std::size_t, 3> atIdx{0, 0, 0};
            have[c0] = true;
            accReg[c0] = acc0;
            atIdx[c0] = k;
            std::size_t lastIdx = k;
            for (std::size_t j = k + 1; j < std::min(k + 12, n); ++j)
            {
                int cj = -1;
                unsigned nzj = 255, accj = 255;
                if (matchTz(j, decodeFma(j), cj, nzj, accj) && nzj == nz && !have[cj])
                {
                    have[cj] = true;
                    accReg[cj] = accj;
                    atIdx[cj] = j;
                    lastIdx = j;
                }
            }
            if (have[0] && have[1] && have[2])
            {
                foundNormalWorld = true;
                for (int c = 0; c < 3; ++c)
                {
                    static const char C[4] = "xyz";
                    scan.before[atIdx[c]].push_back("MOV.F V_NW_ACC." + std::string(1, C[c]) + ", R" +
                                                    std::to_string(accReg[c]) + ".x");
                }
                scan.before[k].push_back("MOV.F V_NW_NZ.x, R" + std::to_string(nz) + ".x");
                auto& out = scan.after[lastIdx];
                out.push_back("MAD.F V_NW_IN.xyz, " + tzAttr + ", V_NW_NZ.x, V_NW_ACC");
                out.push_back("DP3.F V_NW_LEN.x, V_NW_IN, V_NW_IN");
                out.push_back("RSQ.F V_NW_INV.x, V_NW_LEN.x");
                out.push_back("MUL.F V_NW_OUT.xyz, V_NW_INV.x, V_NW_IN");
            }
        }
        // 4b. Direct vertex normal (no normal map): DP3(TangentZ, TangentZ) -> RSQ -> MUL
        if (!foundNormalWorld)
        {
            for (std::size_t k = 0; k + 4 < n && !foundNormalWorld; ++k)
            {
                const auto& i0 = insns[k];
                if ((i0.Opcode() & 0x1ff) != 0x020 || ((i0.Opcode() >> 9) & 7) != 1)
                    continue;
                const unsigned r0 = i0.SrcA();
                if (r0 >= 255 || r0 != i0.Bits(32, 8) || tzComp[k][r0] < 0)
                    continue;
                std::set<int> seen{tzComp[k][r0]};
                unsigned acc = i0.Dst();
                std::size_t last = k;
                for (std::size_t j = k + 1; j < std::min(k + 10, n); ++j)
                {
                    const auto fj = decodeFma(j);
                    if (fj.ok && !fj.bIsImm && !fj.cIsImm && fj.a == fj.b && fj.a < 255 && fj.c == acc &&
                        tzComp[j][fj.a] >= 0)
                    {
                        seen.insert(tzComp[j][fj.a]);
                        acc = fj.dst;
                        last = j;
                    }
                }
                if (seen.size() == 3)
                {
                    foundNormalWorld = true;
                    auto& out = scan.after[last];
                    out.push_back("DP3.F V_NW_LEN.x, " + tzAttr + ", " + tzAttr);
                    out.push_back("RSQ.F V_NW_INV.x, V_NW_LEN.x");
                    out.push_back("MUL.F V_NW_OUT.xyz, V_NW_INV.x, " + tzAttr);
                }
            }
        }
    }

    // 5. NormalDecal (only when NormalWorld was not already synthesized, e.g. MD_DeferredDecal):
    //    3 scalar FADD d_i, src_i, -0.003921628 within 8 instructions.
    if (!foundNormalWorld)
    {
        for (std::size_t k = 0; k < n; ++k)
        {
            const auto& i0 = insns[k];
            float imm = 0.0f;
            if ((i0.Opcode() & 0x1ff) != 0x021 || !GetImmFloat(i0, imm) || !NearFloat(imm, -0.003921628f, 1e-4f))
                continue;
            std::vector<std::pair<unsigned, unsigned>> comps{{i0.Dst(), i0.SrcA()}};
            for (std::size_t j = k + 1; j < std::min(k + 8, n) && comps.size() < 3; ++j)
            {
                float jimm = 0.0f;
                if ((insns[j].Opcode() & 0x1ff) == 0x021 && GetImmFloat(insns[j], jimm) &&
                    NearFloat(jimm, -0.003921628f, 1e-4f))
                    comps.push_back({insns[j].Dst(), insns[j].SrcA()});
            }
            if (comps.size() == 3)
            {
                auto& out = scan.before[k];
                out.push_back("MOV.F V_NDEC_IN.x, R" + std::to_string(comps[0].second) + ".x");
                out.push_back("MOV.F V_NDEC_IN.y, R" + std::to_string(comps[1].second) + ".x");
                out.push_back("MOV.F V_NDEC_IN.z, R" + std::to_string(comps[2].second) + ".x");
                out.push_back("ADD.F V_NDEC_OUT.xyz, V_NDEC_IN, {-0.003921628}");
                break;
            }
        }
    }

    return scan;
}

class Lifter
{
    const Own::Payload& payload_;
    const Own::NativeProgram& prog_;
    const SlotMap& slots_;
    std::vector<const Own::MovedLayout*> bankMoved_; // index = constant bank (0..31)
    std::vector<std::string> lines_;

    // Tracked uniform register state
    struct UHandle { std::set<unsigned> c10Slots; };
    std::map<unsigned, UHandle> urHandles_;
    std::map<unsigned, UHandle> rHandles_;
    // Tracked IPA perspective inputs: reg -> (attrLoc, comp 0..3)
    std::map<unsigned, std::pair<int, int>> rawIpa_;
    // Tracked 1/w (a[0x7c]) and w = RCP(1/w) registers
    std::set<unsigned> invWRegs_;
    std::set<unsigned> wRegs_;
    // Tracked SHFL.BFLY pairs for DDX/DDY: dstReg -> (srcReg, laneMask 1=DDX 2=DDY)
    std::map<unsigned, std::pair<unsigned, unsigned>> shflMap_;
    // Tracked last FSETP comparison per predicate (for OpacityMask SLT.F32 + KIL synthesis)
    struct PredCompare { bool valid = false; unsigned cmp = 0; std::string lhs, rhs; };
    std::array<PredCompare, 8> predCmp_{};

    static std::string Reg(unsigned r) { return r == 255 ? "{0.0}" : ("R" + std::to_string(r) + ".x"); }
    static std::string UReg(unsigned r) { return r == 63 ? "{0.0}" : ("UR" + std::to_string(r) + ".x"); }
    static std::string Comp(int c)
    {
        static const char C[5] = "xyzw";
        return std::string(1, C[c & 3]);
    }

    void Emit(const std::string& s) { lines_.push_back(s); }

    std::string ApplyMods(std::string expr, bool abs, bool neg) const
    {
        if (abs)
            expr = "|" + expr + "|";
        if (neg)
            expr = "-" + expr;
        return expr;
    }

    // Loads a constant bank operand into a temp register and returns the operand text.
    std::string LoadConst(unsigned bank, unsigned off, bool isInt, bool abs, bool neg, const std::string& tmp)
    {
        if (bank == 0x10)
        {
            // Handle word read from c[0x10][16 * slot]
            const unsigned s2 = off / 16;
            auto itT = slots_.texSlot.find(s2);
            if (itT != slots_.texSlot.end())
            {
                Emit("LDC.U64 " + tmp + ".x, buf14[" + std::to_string(328 + 8 * itT->second) + "]");
                return tmp + ".x";
            }
            auto itS = slots_.sampSlot.find(s2);
            if (itS != slots_.sampSlot.end())
            {
                Emit("LDC.U64 " + tmp + ".x, buf14[" + std::to_string(1352 + 8 * itS->second) + "]");
                return tmp + ".x";
            }
            return "{0.0}";
        }
        if (bank == 2)
        {
            // Program's own constant table in trailer
            if (off + 4 <= prog_.trailer.size())
            {
                const std::uint32_t bits = Own::Get32(&prog_.trailer[off]);
                return isInt ? IntLiteral(std::int32_t(bits)) : ApplyMods(FloatLiteral(bits), abs, neg);
            }
            return "{0.0}";
        }
        if (bank < 3 || bank >= 16)
            return "{0.0}";
        const unsigned bufIdx = bank - 3;
        const std::uint32_t mappedOff = ReverseMemberOffset(bankMoved_[bank], off);
        // UE 4.27 DepthOnlyPixelShader.usf branches on `if (View.NumSceneColorMSAASamples > 1)` to pick
        // MSAA AlphaToCoverage vs scalar clip(OpacityMask - MaskClipValue). Specializing to 1 selects
        // the exact non-MSAA clip path so OpacityMask recovery sees the scalar clip anchor outside an IF.
        if (mappedOff == 2176 && bankMoved_[bank] &&
            (std::strcmp(bankMoved_[bank]->name, "View") == 0 ||
             std::strcmp(bankMoved_[bank]->name, "InstancedView") == 0) &&
            payload_.bindings.name.find("DepthOnly") != std::string::npos)
        {
            return isInt ? "{1}" : "{1.0}";
        }
        Emit(std::string(isInt ? "LDC.U32 " : "LDC.F32 ") + tmp + ".x, buf" + std::to_string(bufIdx) + "[" +
             std::to_string(mappedOff) + "]");
        return ApplyMods(tmp + ".x", abs, neg);
    }

    std::string Src0(const Own::Instruction& ins, bool allowMods = true) const
    {
        std::string s = Reg(ins.SrcA());
        if (allowMods && ins.SrcA() != 255)
            s = ApplyMods(s, ins.Bits(73, 1) != 0, ins.Bits(72, 1) != 0);
        return s;
    }

    std::string Src1(const Own::Instruction& ins, unsigned form, bool isFloat, const std::string& tmp,
                     bool allowMods = true)
    {
        const bool neg = allowMods && ins.Bits(63, 1) != 0;
        const bool abs = allowMods && ins.Bits(62, 1) != 0;
        if (form == 1)
        {
            const unsigned r = ins.Bits(32, 8);
            return r == 255 ? "{0.0}" : ApplyMods(Reg(r), abs, neg);
        }
        if (form == 4 || form == 2)
        {
            const std::uint32_t imm = ins.words[1];
            if (!isFloat)
                return IntLiteral(std::int32_t(imm));
            return FloatLiteral(imm);
        }
        if (form == 5 || form == 3)
            return LoadConst(ins.ConstBank(), ins.ConstOffset(), !isFloat, abs, neg, tmp);
        if (form == 6 || form == 7)
        {
            const unsigned ur = ins.Bits(32, 6);
            return ur == 63 ? "{0.0}" : ApplyMods(UReg(ur), abs, neg);
        }
        return "{0.0}";
    }

    std::string Src2Reg(const Own::Instruction& ins, bool allowMods = true) const
    {
        const unsigned r = ins.SrcC();
        return r == 255 ? "{0.0}" : ApplyMods(Reg(r), allowMods && ins.Bits(74, 1) != 0, allowMods && ins.Bits(75, 1) != 0);
    }

    // Returns destination string with optional guard condition (emits MOV.F.CC before if predicated).
    std::string GuardedDst(const Own::Instruction& ins, const std::string& dstName)
    {
        const unsigned g = ins.Predicate();
        const bool gn = ins.PredicateNegated();
        if (g == 7)
            return dstName;
        Emit("MOV.F.CC C0.x, P" + std::to_string(g) + ".x");
        return dstName + (gn ? " (EQ.x)" : " (NE.x)");
    }

    void ClearRegTracking(unsigned r)
    {
        if (r >= 255)
            return;
        rawIpa_.erase(r);
        invWRegs_.erase(r);
        wRegs_.erase(r);
        rHandles_.erase(r);
        shflMap_.erase(r);
    }

    // Emits handle setup into H0.x from a set of c[0x10] slots.
    bool EmitHandleFromSlots(const std::set<unsigned>& c10Slots)
    {
        int tex = -1, samp = -1;
        for (unsigned s2 : c10Slots)
        {
            auto itT = slots_.texSlot.find(s2);
            if (itT != slots_.texSlot.end() && tex < 0)
                tex = int(itT->second);
            auto itS = slots_.sampSlot.find(s2);
            if (itS != slots_.sampSlot.end() && samp < 0)
                samp = int(itS->second);
        }
        if (tex < 0 && samp < 0)
            return false;
        if (tex >= 0 && samp >= 0)
        {
            Emit("LDC.U64 H0.x, buf14[" + std::to_string(328 + 8 * tex) + "]");
            Emit("LDC.U64 H1.x, buf14[" + std::to_string(1352 + 8 * samp) + "]");
            Emit("OR.U64 H0.x, H0, H1");
        }
        else if (tex >= 0)
        {
            Emit("LDC.U64 H0.x, buf14[" + std::to_string(328 + 8 * tex) + "]");
        }
        else
        {
            Emit("LDC.U64 H0.x, buf14[" + std::to_string(1352 + 8 * samp) + "]");
        }
        return true;
    }

    static std::string TexTarget(unsigned dim)
    {
        switch (dim)
        {
        case 0: return "1D";
        case 1: return "2D";
        case 2: return "3D";
        case 3: return "CUBE";
        case 4: return "ARRAY1D";
        case 5: return "ARRAY2D";
        case 7: return "ARRAYCUBE";
        default: return "2D";
        }
    }

    static unsigned CoordCount(unsigned dim)
    {
        switch (dim)
        {
        case 0: return 1;
        case 1: case 4: return 2;
        case 2: case 3: case 5: return 3;
        case 7: return 4;
        default: return 2;
        }
    }

    void EmitFloatCompare(unsigned pd, unsigned cmp, const std::string& a, const std::string& b,
                          unsigned predOp, unsigned accum, bool accumNot, const Own::Instruction& ins)
    {
        if (pd >= 7)
            return;
        // SM86 Cmp: 1=LT, 2=EQ, 3=LE, 4=GT, 5=NE, 6=GE, 9=LTU, 10=EQU, 11=LEU, 12=GTU, 13=NEU, 14=GEU
        const unsigned baseCmp = cmp >= 9 ? cmp - 8 : cmp;
        std::string op;
        switch (baseCmp)
        {
        case 1: op = "SLT.F32"; break;
        case 2: op = "SEQ.F32"; break;
        case 3: op = "SLE.F32"; break;
        case 4: op = "SGT.F32"; break;
        case 5: op = "SNE.F32"; break;
        case 6: op = "SGE.F32"; break;
        default: op = "SNE.F32"; break;
        }
        const std::string res = (accum == 7 && !accumNot) ? ("P" + std::to_string(pd) + ".x") : "TP0.x";
        const std::string gdst = GuardedDst(ins, res);
        Emit(op + " " + gdst + ", " + a + ", " + b);
        if (accum != 7 || accumNot)
        {
            std::string accExpr = accum == 7 ? "{1.0}" : ("P" + std::to_string(accum) + ".x");
            if (accumNot)
            {
                Emit("SEQ.F32 TP1.x, " + accExpr + ", {0.0}");
                accExpr = "TP1.x";
            }
            const std::string pdst = GuardedDst(ins, "P" + std::to_string(pd) + ".x");
            if (predOp == 0) // AND
                Emit("MUL.F " + pdst + ", TP0.x, " + accExpr);
            else if (predOp == 1) // OR
                Emit("MAX.F " + pdst + ", TP0.x, " + accExpr);
            else // XOR
                Emit("SNE.F32 " + pdst + ", TP0.x, " + accExpr);
        }
        predCmp_[pd] = {accum == 7 && !accumNot, baseCmp, a, b};
    }

    void EmitIntCompare(unsigned pd, unsigned cmp, bool isSigned, const std::string& a, const std::string& b,
                        unsigned predOp, unsigned accum, bool accumNot, const Own::Instruction& ins)
    {
        if (pd >= 7)
            return;
        const std::string ty = isSigned ? ".S" : ".U";
        std::string op;
        switch (cmp)
        {
        case 1: op = "SLT" + ty; break;
        case 2: op = "SEQ" + ty; break;
        case 3: op = "SLE" + ty; break;
        case 4: op = "SGT" + ty; break;
        case 5: op = "SNE" + ty; break;
        case 6: op = "SGE" + ty; break;
        default: op = "SNE" + ty; break;
        }
        const std::string res = (accum == 7 && !accumNot) ? ("P" + std::to_string(pd) + ".x") : "TP0.x";
        const std::string gdst = GuardedDst(ins, res);
        Emit(op + " " + gdst + ", " + a + ", " + b);
        // Normalize integer -1 / 0 result to 1.0 / 0.0 for uniform predicate truth
        Emit("SNE.F " + res + ", " + res + ", {0.0}");
        if (accum != 7 || accumNot)
        {
            std::string accExpr = accum == 7 ? "{1.0}" : ("P" + std::to_string(accum) + ".x");
            if (accumNot)
            {
                Emit("SEQ.F32 TP1.x, " + accExpr + ", {0.0}");
                accExpr = "TP1.x";
            }
            const std::string pdst = GuardedDst(ins, "P" + std::to_string(pd) + ".x");
            if (predOp == 0)
                Emit("MUL.F " + pdst + ", TP0.x, " + accExpr);
            else if (predOp == 1)
                Emit("MAX.F " + pdst + ", TP0.x, " + accExpr);
            else
                Emit("SNE.F32 " + pdst + ", TP0.x, " + accExpr);
        }
        predCmp_[pd].valid = false;
    }

    void EmitTex(const Own::Instruction& ins, const std::string& opName, const std::set<unsigned>& hSlots,
                 unsigned dim, unsigned mask, unsigned lodMode, bool isTld)
    {
        if (!EmitHandleFromSlots(hSlots))
            return;
        const unsigned ra = ins.SrcA(), rb = ins.SrcB();
        const unsigned nCoords = CoordCount(dim);
        Emit("MOV.F TC0, {0.0, 0.0, 0.0, 0.0}");
        for (unsigned c = 0; c < nCoords; ++c)
            if (ra + c < 255)
                Emit("MOV.F TC0." + Comp(int(c)) + ", R" + std::to_string(ra + c) + ".x");
        std::string nvOp = opName;
        if (!isTld)
        {
            if (lodMode == 1) // LZ -> TXL with lod 0
            {
                nvOp = "TXL";
                Emit("MOV.F TC0.w, {0.0}");
            }
            else if (lodMode == 2) // LB -> TXB with bias in Rb
            {
                nvOp = "TXB";
                if (rb < 255)
                    Emit("MOV.F TC0.w, R" + std::to_string(rb) + ".x");
            }
            else if (lodMode == 3) // LL -> TXL with lod in Rb
            {
                nvOp = "TXL";
                if (rb < 255)
                    Emit("MOV.F TC0.w, R" + std::to_string(rb) + ".x");
            }
        }
        else
        {
            // TLD: TXF, optional LOD in w
            if (lodMode == 3 && rb < 255)
                Emit("MOV.F TC0.w, R" + std::to_string(rb) + ".x");
            else if (nCoords < 4)
                Emit("MOV.F TC0.w, {0.0}");
        }
        const std::string target = TexTarget(dim);
        Emit(nvOp + ".F TD0, TC0, handle(H0.x), " + target);
        // Unpack enabled mask components into dst0, dst0+1, dst1, dst1+1
        const unsigned d0 = ins.Dst(), d1 = ins.SrcC();
        unsigned outIdx = 0;
        for (unsigned c = 0; c < 4; ++c)
        {
            if (!((mask >> c) & 1u))
                continue;
            const unsigned targetReg = outIdx < 2 ? (d0 < 255 ? d0 + outIdx : 255)
                                                  : (d1 < 255 ? d1 + (outIdx - 2) : 255);
            ++outIdx;
            if (targetReg < 255)
            {
                ClearRegTracking(targetReg);
                Emit("MOV.F " + GuardedDst(ins, "R" + std::to_string(targetReg) + ".x") + ", TD0." + Comp(int(c)));
            }
        }
    }

    void EmitPixelOutputs(const Own::Instruction& ins)
    {
        const auto facts = Own::ReadHeaderFacts(prog_.header);
        for (unsigned rt = 0; rt < 8; ++rt)
        {
            unsigned first = 0;
            const auto regs = Own::PixelOutputRegisters(facts, rt, first);
            if (regs.empty())
                continue;
            unsigned ri = 0;
            for (unsigned c = 0; c < 4; ++c)
            {
                if ((facts.omap_target >> (rt * 4 + c)) & 1u)
                {
                    if (ri < regs.size())
                    {
                        const std::string dst = "result_color" + std::to_string(rt) + "." + Comp(int(c));
                        Emit("MOV.F " + GuardedDst(ins, dst) + ", R" + std::to_string(regs[ri]) + ".x");
                    }
                    ++ri;
                }
            }
        }
        if (facts.writes_depth)
        {
            unsigned reg = 0;
            for (unsigned b = 0; b < 32; ++b)
                if ((facts.omap_target >> b) & 1u)
                    ++reg;
            Emit("MOV.F " + GuardedDst(ins, "result_depth.z") + ", R" + std::to_string(reg) + ".x");
        }
    }

    void EmitGuardedKill(unsigned g, bool gn)
    {
        if (g == 7)
        {
            Emit("KIL TR.x");
            return;
        }
        // Synthesize SLT.F32 before KIL when predicate came from a float compare (for FindMaterialMaskAnchor!)
        const auto& pc = predCmp_[g];
        if (pc.valid)
        {
            if ((!gn && (pc.cmp == 1 || pc.cmp == 3)) || (gn && (pc.cmp == 4 || pc.cmp == 6)))
            {
                Emit("SLT.F32.CC TK0.x, " + pc.lhs + ", " + pc.rhs);
                Emit("KIL NE.x");
                return;
            }
            if ((!gn && (pc.cmp == 4 || pc.cmp == 6)) || (gn && (pc.cmp == 1 || pc.cmp == 3)))
            {
                Emit("SLT.F32.CC TK0.x, " + pc.rhs + ", " + pc.lhs);
                Emit("KIL NE.x");
                return;
            }
        }
        Emit("MOV.F.CC C0.x, P" + std::to_string(g) + ".x");
        Emit(gn ? "KIL EQ.x" : "KIL NE.x");
    }

    void LiftOne(const Own::Instruction& ins, std::size_t idx, const BranchPlan& bp)
    {
        if (bp.skipInsn.count(idx))
            return;
        const unsigned op = ins.Opcode();
        const unsigned form = (op >> 9) & 7;
        const unsigned base = op & 0x1ff;
        const unsigned dst = ins.Dst();
        const bool sat = ins.Bits(77, 1) != 0;
        const std::string satMod = sat ? ".SAT" : "";

        // Self-branch at end of shader
        if (Own::IsSelfBranch(ins))
            return;

        // No-ops / scheduling / convergence markers
        if (op == 0x918 /*NOP*/ || op == 0x91a /*DEPBAR*/ || op == 0x941 /*BSYNC*/ || op == 0x945 /*BSSY*/ ||
            op == 0x942 /*BREAK*/ || op == 0x948 /*WARPSYNC*/)
            return;

        // Branches
        if (op == 0x947)
        {
            auto itKill = bp.killOnBranch.find(idx);
            if (itKill != bp.killOnBranch.end())
            {
                EmitGuardedKill(itKill->second.pred, !itKill->second.killWhenTrue);
                return;
            }
            if (bp.skipElseBra.count(idx))
            {
                Emit("ELSE");
                return;
            }
            auto itIf = bp.ifs.find(idx);
            if (itIf != bp.ifs.end())
            {
                Emit("MOV.F.CC C0.x, P" + std::to_string(itIf->second.pred) + ".x");
                Emit(itIf->second.enterWhenTrue ? "IF NE.x" : "IF EQ.x");
                return;
            }
            if (bp.backwardBranches.count(idx))
                Emit("BRK");
            return;
        }
        if (op == 0x944) { Emit("CAL"); return; }
        if (op == 0x950) { Emit("RET"); return; }

        // EXIT
        if (op == 0x94d)
        {
            if (payload_.bindings.stage == Own::Stage::Pixel)
                EmitPixelOutputs(ins);
            return;
        }

        // KILL
        if (op == 0x95b)
        {
            EmitGuardedKill(ins.Predicate(), ins.PredicateNegated());
            return;
        }

        // IPA (attribute interpolation)
        if (op == 0x326)
        {
            if (dst >= 255)
                return;
            ClearRegTracking(dst);
            const unsigned addr = ins.Bits(64, 8) * 4;
            const unsigned freq = ins.Bits(78, 2);
            if (addr >= 0x70 && addr < 0x80)
            {
                const int comp = int((addr - 0x70) / 4);
                Emit("MOV.F " + GuardedDst(ins, "R" + std::to_string(dst) + ".x") + ", fragment.position." + Comp(comp));
                if (comp == 3)
                    invWRegs_.insert(dst);
                return;
            }
            if (addr >= 0x80 && addr < 0x280)
            {
                const int loc = int((addr - 0x80) / 16);
                const int comp = int(((addr - 0x80) % 16) / 4);
                Emit("MOV.F " + GuardedDst(ins, "R" + std::to_string(dst) + ".x") + ", fragment.attrib[" +
                     std::to_string(loc) + "]." + Comp(comp));
                if (freq == 0)
                    rawIpa_[dst] = {loc, comp};
                return;
            }
            if (addr == 0x3fc)
            {
                Emit("SGT.S " + GuardedDst(ins, "R" + std::to_string(dst) + ".x") + ", fragment.facing.x, {0}");
                return;
            }
            Emit("MOV.F " + GuardedDst(ins, "R" + std::to_string(dst) + ".x") + ", {0.0}");
            return;
        }

        // Uniform datapath: ULDC (0xab9, 0xabb)
        if (op == 0xab9 || op == 0xabb)
        {
            const unsigned ud = ins.Bits(16, 6);
            if (ud >= 63)
                return;
            const unsigned bank = ins.ConstBank(), off = ins.ConstOffset();
            urHandles_.erase(ud);
            if (bank == 0x10)
            {
                urHandles_[ud].c10Slots.insert(off / 16);
                return;
            }
            if (bank >= 3 && bank < 16)
            {
                const std::uint32_t mappedOff = ReverseMemberOffset(bankMoved_[bank], off);
                Emit("LDC.F32 UR" + std::to_string(ud) + ".x, buf" + std::to_string(bank - 3) + "[" +
                     std::to_string(mappedOff) + "]");
            }
            return;
        }

        // ULOP3 (0x292, 0x892)
        if (op == 0x292 || op == 0x892)
        {
            const unsigned ud = ins.Bits(16, 6), ua = ins.Bits(24, 6), ub = ins.Bits(32, 6);
            if (ud >= 63)
                return;
            const unsigned lut = ins.Bits(72, 8);
            // OR of two handle uniform registers (lut == 0xfc or 0xfe)
            if (op == 0x292 && (lut == 0xfc || lut == 0xfe) && (urHandles_.count(ua) || urHandles_.count(ub)))
            {
                UHandle merged;
                if (urHandles_.count(ua))
                    merged.c10Slots.insert(urHandles_[ua].c10Slots.begin(), urHandles_[ua].c10Slots.end());
                if (urHandles_.count(ub))
                    merged.c10Slots.insert(urHandles_[ub].c10Slots.begin(), urHandles_[ub].c10Slots.end());
                urHandles_[ud] = std::move(merged);
                return;
            }
            urHandles_.erase(ud);
            const std::string sa = UReg(ua);
            const std::string sb = (op == 0x892) ? IntLiteral(std::int32_t(ins.words[1])) : UReg(ub);
            if (lut == 0xc0) Emit("AND.U UR" + std::to_string(ud) + ".x, " + sa + ", " + sb);
            else if (lut == 0xfc) Emit("OR.U UR" + std::to_string(ud) + ".x, " + sa + ", " + sb);
            else if (lut == 0x3c) Emit("XOR.U UR" + std::to_string(ud) + ".x, " + sa + ", " + sb);
            return;
        }

        // UMOV (0x882, 0xc82), UIADD3 (0x890), USHF (0x899), VOTE.U (0x886)
        if (op == 0x882 || op == 0xc82)
        {
            const unsigned ud = ins.Bits(16, 6);
            if (ud >= 63) return;
            urHandles_.erase(ud);
            if (op == 0x882)
                Emit("MOV.F UR" + std::to_string(ud) + ".x, " + FloatLiteral(ins.words[1]));
            else
            {
                const unsigned us = ins.Bits(32, 6);
                if (urHandles_.count(us)) urHandles_[ud] = urHandles_[us];
                Emit("MOV.F UR" + std::to_string(ud) + ".x, " + UReg(us));
            }
            return;
        }
        if (op == 0x890) // UIADD3
        {
            const unsigned ud = ins.Bits(16, 6), ua = ins.Bits(24, 6);
            if (ud >= 63) return;
            urHandles_.erase(ud);
            Emit("ADD.S UR" + std::to_string(ud) + ".x, " + UReg(ua) + ", " + IntLiteral(std::int32_t(ins.words[1])));
            return;
        }
        if (op == 0x899) // USHF (often shifting upper bits of a combined texture handle into UR+1)
        {
            const unsigned ud = ins.Bits(16, 6), uc = ins.Bits(64, 6);
            if (ud >= 63) return;
            if (urHandles_.count(uc))
                urHandles_[ud] = urHandles_[uc];
            return;
        }
        if (op == 0x886) return; // VOTE.U (uniform ballot)

        // Textures: TEX.SCR.U (0xf60), TEX.B (0x361), TLD.C (0xb66), TLD.B (0x367), TLD4 (0x364/0xb63), TXQ (0x370/0xb6f)
        if (op == 0xf60)
        {
            const unsigned ur = ins.Bits(40, 6);
            std::set<unsigned> h;
            if (urHandles_.count(ur)) h = urHandles_[ur].c10Slots;
            EmitTex(ins, "TEX", h, ins.Bits(61, 3), ins.Bits(72, 4), ins.Bits(87, 3), false);
            return;
        }
        if (op == 0x361) // TEX.B (bindless: handle in Rb)
        {
            const unsigned rb = ins.SrcB();
            std::set<unsigned> h;
            if (rHandles_.count(rb)) h = rHandles_[rb].c10Slots;
            EmitTex(ins, "TEX", h, ins.Bits(61, 3), ins.Bits(72, 4), ins.Bits(87, 3), false);
            return;
        }
        if (op == 0xb66) // TLD with constant bank handle c[bank][4 * idx]
        {
            std::set<unsigned> h;
            if (ins.Bits(54, 5) == 0x10)
                h.insert((ins.Bits(40, 14) * 4) / 16);
            EmitTex(ins, "TXF", h, ins.Bits(61, 3), ins.Bits(72, 4), ins.Bits(87, 3), true);
            return;
        }
        if (op == 0x367) // TLD.B
        {
            const unsigned rb = ins.SrcB();
            std::set<unsigned> h;
            if (rHandles_.count(rb)) h = rHandles_[rb].c10Slots;
            EmitTex(ins, "TXF", h, ins.Bits(61, 3), ins.Bits(72, 4), ins.Bits(87, 3), true);
            return;
        }

        // Memory: LDC (0xb82), LDL (0x983), STL (0x387), LDG (0x381, 0x981)
        if (op == 0xb82)
        {
            if (dst >= 255) return;
            ClearRegTracking(dst);
            const unsigned bank = ins.ConstBank(), off = ins.ConstOffset();
            const std::string val = LoadConst(bank, off, false, false, false, "T0");
            Emit("MOV.F " + GuardedDst(ins, "R" + std::to_string(dst) + ".x") + ", " + val);
            return;
        }
        if (op == 0x983) // LDL
        {
            if (dst >= 255) return;
            ClearRegTracking(dst);
            const std::int32_t off = std::int32_t(ins.Bits(40, 24) << 8) >> 8;
            const std::string src = (ins.SrcA() == 255) ? ("L_" + std::to_string(off) + ".x") : "L[R0.x].x";
            Emit("MOV.F " + GuardedDst(ins, "R" + std::to_string(dst) + ".x") + ", " + src);
            return;
        }
        if (op == 0x387) // STL
        {
            const std::int32_t off = std::int32_t(ins.Bits(40, 24) << 8) >> 8;
            const unsigned valReg = ins.Bits(32, 8);
            const std::string loc = (ins.SrcA() == 255) ? ("L_" + std::to_string(off) + ".x") : "L_dyn.x";
            Emit("MOV.F " + GuardedDst(ins, loc) + ", " + Reg(valReg));
            return;
        }
        if (op == 0x381 || op == 0x981) // LDG (e.g. hoisted SkyIrradiance SH prefetch for lighting)
        {
            if (dst < 255)
            {
                ClearRegTracking(dst);
                // Bind to sentinel buffer 15 so unused hoisted lighting prefetches pass, while any pin that actually
                // depends on an LDG value is cleanly refused as an unmodeled engine input by Binder.
                Emit("LDC.F32 " + GuardedDst(ins, "R" + std::to_string(dst) + ".x") + ", buf15[0]");
            }
            return;
        }

        // SHFL (0xf89) and FSWZADD (0x822) -> DDX / DDY
        if (op == 0xf89)
        {
            if (dst >= 255) return;
            ClearRegTracking(dst);
            const unsigned src = ins.SrcA(), lane = ins.Bits(53, 5), mode = ins.Bits(58, 2);
            if (mode == 3 && (lane == 1 || lane == 2) && src < 255)
                shflMap_[dst] = {src, lane};
            Emit("MOV.F " + GuardedDst(ins, "R" + std::to_string(dst) + ".x") + ", " + Reg(src));
            return;
        }
        if (op == 0x822)
        {
            if (dst >= 255) return;
            const unsigned a = ins.SrcA(), b = ins.SrcC();
            auto itA = shflMap_.find(a), itB = shflMap_.find(b);
            ClearRegTracking(dst);
            if (itA != shflMap_.end() && itA->second.first == b)
            {
                const char* dop = itA->second.second == 1 ? "DDX.F " : "DDY.F ";
                Emit(std::string(dop) + GuardedDst(ins, "R" + std::to_string(dst) + ".x") + ", " + Reg(b));
                return;
            }
            if (itB != shflMap_.end() && itB->second.first == a)
            {
                const char* dop = itB->second.second == 1 ? "DDX.F " : "DDY.F ";
                Emit(std::string(dop) + GuardedDst(ins, "R" + std::to_string(dst) + ".x") + ", " + Reg(a));
                return;
            }
            Emit("SUB.F " + GuardedDst(ins, "R" + std::to_string(dst) + ".x") + ", " + Reg(a) + ", " + Reg(b));
            return;
        }

        // MOV (0x002)
        if (base == 0x002 && !ins.Bits(91, 1))
        {
            if (dst >= 255) return;
            // Handle load from c[0x10] into R
            if ((form == 5 || form == 3) && ins.ConstBank() == 0x10)
            {
                ClearRegTracking(dst);
                rHandles_[dst].c10Slots.insert(ins.ConstOffset() / 16);
                return;
            }
            const std::string s = Src1(ins, form, true, "T0", false);
            bool copiedHandle = false;
            if (form == 1 && rHandles_.count(ins.Bits(32, 8)))
            {
                rHandles_[dst] = rHandles_[ins.Bits(32, 8)];
                copiedHandle = true;
            }
            if (!copiedHandle)
                ClearRegTracking(dst);
            Emit("MOV.F " + GuardedDst(ins, "R" + std::to_string(dst) + ".x") + ", " + s);
            return;
        }

        // CS2R (0x805) / S2R (0x919)
        if (op == 0x805 || op == 0x919)
        {
            if (dst >= 255) return;
            ClearRegTracking(dst);
            Emit("MOV.F " + GuardedDst(ins, "R" + std::to_string(dst) + ".x") + ", {0.0}");
            return;
        }

        // MUFU (base == 0x108)
        if (base == 0x108)
        {
            if (dst >= 255) return;
            const unsigned fn = ins.Bits(74, 6);
            const bool isInvW = (fn == 4 && form == 1 && invWRegs_.count(ins.Bits(32, 8)) != 0);
            const std::string s = Src1(ins, form, true, "T0");
            ClearRegTracking(dst);
            if (isInvW)
                wRegs_.insert(dst);
            const std::string gdst = GuardedDst(ins, "R" + std::to_string(dst) + ".x");
            switch (fn)
            {
            case 0: Emit("COS.F " + gdst + ", " + s); break;
            case 1: Emit("SIN.F " + gdst + ", " + s); break;
            case 2: Emit("EX2.F " + gdst + ", " + s); break;
            case 3: Emit("LG2.F " + gdst + ", " + s); break;
            case 4: Emit("RCP.F " + gdst + ", " + s); break;
            case 5: Emit("RSQ.F " + gdst + ", " + s); break;
            case 8:
                Emit("RSQ.F T1.x, " + s);
                Emit("RCP.F " + gdst + ", T1.x");
                break;
            default:
                Emit("MOV.F " + gdst + ", " + s);
                break;
            }
            return;
        }

        // FMUL (base == 0x020)
        if (base == 0x020)
        {
            if (dst >= 255) return;
            // Detect perspective divide completion: FMUL dst, w_reg, raw_ipa_reg -> direct fragment.attrib[loc].comp!
            if (form == 1 && !sat && !ins.Bits(72, 1) && !ins.Bits(73, 1) && !ins.Bits(62, 1) && !ins.Bits(63, 1))
            {
                const unsigned ra = ins.SrcA(), rb = ins.Bits(32, 8);
                auto itA = rawIpa_.find(ra), itB = rawIpa_.find(rb);
                if (wRegs_.count(ra) && itB != rawIpa_.end())
                {
                    const auto attr = itB->second;
                    ClearRegTracking(dst);
                    Emit("MOV.F " + GuardedDst(ins, "R" + std::to_string(dst) + ".x") + ", fragment.attrib[" +
                         std::to_string(attr.first) + "]." + Comp(attr.second));
                    return;
                }
                if (wRegs_.count(rb) && itA != rawIpa_.end())
                {
                    const auto attr = itA->second;
                    ClearRegTracking(dst);
                    Emit("MOV.F " + GuardedDst(ins, "R" + std::to_string(dst) + ".x") + ", fragment.attrib[" +
                         std::to_string(attr.first) + "]." + Comp(attr.second));
                    return;
                }
            }
            const std::string sa = Src0(ins);
            const std::string sb = Src1(ins, form, true, "T0");
            ClearRegTracking(dst);
            Emit("MUL.F" + satMod + " " + GuardedDst(ins, "R" + std::to_string(dst) + ".x") + ", " + sa + ", " + sb);
            return;
        }

        // FADD (base == 0x021)
        if (base == 0x021)
        {
            if (dst >= 255) return;
            const std::string sa = Src0(ins);
            const std::string sb = Src1(ins, form, true, "T0");
            ClearRegTracking(dst);
            // FADD.SAT dst, RZ, x  ->  MOV.F.SAT dst, x
            if (ins.SrcA() == 255)
                Emit("MOV.F" + satMod + " " + GuardedDst(ins, "R" + std::to_string(dst) + ".x") + ", " + sb);
            else
                Emit("ADD.F" + satMod + " " + GuardedDst(ins, "R" + std::to_string(dst) + ".x") + ", " + sa + ", " + sb);
            return;
        }

        // FFMA (base == 0x023)
        if (base == 0x023)
        {
            if (dst >= 255) return;
            const std::string sa = Src0(ins);
            std::string sb, sc;
            if (form == 2 || form == 3 || form == 7)
            {
                sb = Src2Reg(ins);
                sc = Src1(ins, form, true, "T0");
            }
            else
            {
                sb = Src1(ins, form, true, "T0");
                sc = Src2Reg(ins);
            }
            ClearRegTracking(dst);
            Emit("MAD.F" + satMod + " " + GuardedDst(ins, "R" + std::to_string(dst) + ".x") + ", " + sa + ", " + sb +
                 ", " + sc);
            return;
        }

        // FMNMX (base == 0x009)
        if (base == 0x009)
        {
            if (dst >= 255) return;
            const std::string sa = Src0(ins);
            const std::string sb = Src1(ins, form, true, "T0");
            const bool isMax = ins.Bits(90, 1) != 0;
            ClearRegTracking(dst);
            Emit(std::string(isMax ? "MAX.F " : "MIN.F ") + GuardedDst(ins, "R" + std::to_string(dst) + ".x") + ", " +
                 sa + ", " + sb);
            return;
        }

        // FSEL (base == 0x008) / SEL (base == 0x007)
        if (base == 0x008 || base == 0x007)
        {
            if (dst >= 255) return;
            const std::string sa = Src0(ins, base == 0x008);
            const std::string sb = Src1(ins, form, base == 0x008, "T0", base == 0x008);
            const unsigned cp = ins.Bits(87, 3);
            const bool cn = ins.Bits(90, 1) != 0;
            ClearRegTracking(dst);
            if (cp == 7)
            {
                Emit("MOV.F " + GuardedDst(ins, "R" + std::to_string(dst) + ".x") + ", " + (cn ? sb : sa));
                return;
            }
            // dst = (cp != 0 ^ cn) ? sa : sb
            Emit("MOV.F " + GuardedDst(ins, "R" + std::to_string(dst) + ".x") + ", " + sb);
            Emit("MOV.F.CC C0.x, P" + std::to_string(cp) + ".x");
            Emit("MOV.F R" + std::to_string(dst) + ".x " + (cn ? "(EQ.x)" : "(NE.x)") + ", " + sa);
            return;
        }

        // FSET (base == 0x00a)
        if (base == 0x00a)
        {
            if (dst >= 255) return;
            const std::string sa = Src0(ins);
            const std::string sb = Src1(ins, form, true, "T0");
            const unsigned cmp = ins.Bits(76, 4);
            const unsigned baseCmp = cmp >= 9 ? cmp - 8 : cmp;
            const char* sop = baseCmp == 1 ? "SLT.F32" : baseCmp == 2 ? "SEQ.F32" : baseCmp == 3 ? "SLE.F32" :
                              baseCmp == 4 ? "SGT.F32" : baseCmp == 5 ? "SNE.F32" : "SGE.F32";
            ClearRegTracking(dst);
            Emit(std::string(sop) + " " + GuardedDst(ins, "R" + std::to_string(dst) + ".x") + ", " + sa + ", " + sb);
            return;
        }

        // FSETP (base == 0x00b)
        if (base == 0x00b)
        {
            const std::string sa = Src0(ins);
            const std::string sb = Src1(ins, form, true, "T0");
            EmitFloatCompare(ins.Bits(81, 3), ins.Bits(76, 4), sa, sb, ins.Bits(74, 2), ins.Bits(87, 3),
                             ins.Bits(90, 1) != 0, ins);
            return;
        }

        // ISETP (base == 0x00c)
        if (base == 0x00c)
        {
            const std::string sa = Src0(ins, false);
            const std::string sb = Src1(ins, form, false, "T0", false);
            EmitIntCompare(ins.Bits(81, 3), ins.Bits(76, 3), ins.Bits(73, 1) != 0, sa, sb, ins.Bits(74, 2),
                           ins.Bits(87, 3), ins.Bits(90, 1) != 0, ins);
            return;
        }

        // PLOP3 (0x81c)
        if (op == 0x81c)
        {
            const unsigned pd = ins.Bits(81, 3);
            if (pd >= 7) return;
            const unsigned pa = ins.Bits(87, 3), pb = ins.Bits(77, 3), pc = ins.Bits(68, 3);
            const bool na = ins.Bits(90, 1) != 0, nb = ins.Bits(80, 1) != 0, nc = ins.Bits(71, 1) != 0;
            const unsigned lut = ins.Bits(64, 3) | (ins.Bits(72, 5) << 3);
            auto pVal = [&](unsigned p, bool n, const std::string& tmp) -> std::string {
                std::string s = (p == 7) ? "{1.0}" : ("P" + std::to_string(p) + ".x");
                if (n)
                {
                    Emit("SEQ.F32 " + tmp + ".x, " + s + ", {0.0}");
                    return tmp + ".x";
                }
                return s;
            };
            const std::string va = pVal(pa, na, "TP0"), vb = pVal(pb, nb, "TP1"), vc = pVal(pc, nc, "TP2");
            const std::string gdst = GuardedDst(ins, "P" + std::to_string(pd) + ".x");
            if (lut == 0x80 || lut == 0xc0) Emit("MUL.F " + gdst + ", " + va + ", " + vb);
            else if (lut == 0xa8 || lut == 0xfc) Emit("MAX.F " + gdst + ", " + va + ", " + vb);
            else if (lut == 0x28 || lut == 0x3c) Emit("SNE.F32 " + gdst + ", " + va + ", " + vb);
            else Emit("MOV.F " + gdst + ", " + vc);
            predCmp_[pd].valid = false;
            return;
        }

        // IADD3 (base == 0x010)
        if (base == 0x010)
        {
            if (dst >= 255) return;
            const std::string sa = Src0(ins, false);
            const std::string sb = Src1(ins, form, false, "T0", false);
            const std::string sc = (form == 2 || form == 3 || form == 7) ? "{0}" : Src2Reg(ins, false);
            ClearRegTracking(dst);
            if (sc == "{0}" || sc == "{0.0}")
                Emit("ADD.S " + GuardedDst(ins, "R" + std::to_string(dst) + ".x") + ", " + sa + ", " + sb);
            else
            {
                Emit("ADD.S T1.x, " + sa + ", " + sb);
                Emit("ADD.S " + GuardedDst(ins, "R" + std::to_string(dst) + ".x") + ", T1.x, " + sc);
            }
            return;
        }

        // IMAD (base == 0x024)
        if (base == 0x024)
        {
            if (dst >= 255) return;
            // SM86 encodes 32-bit untyped MOV (including float constants/uniforms like View.mip_bias) as
            // IMAD.MOV Rd, RZ, RZ, src.
            const bool isMovForm =
                (ins.SrcA() == 255) &&
                ((form == 2 || form == 3 || form == 7) ? (ins.SrcC() == 255) :
                 (form == 1) ? (ins.Bits(32, 8) == 255) : (form == 4 && ins.words[1] == 0));
            if (isMovForm)
            {
                std::string val;
                if (form == 2)
                {
                    const std::uint32_t bits = ins.words[1];
                    const unsigned exp = (bits >> 23) & 0xffu;
                    val = (exp >= 1 && exp <= 254) ? FloatLiteral(bits) : IntLiteral(std::int32_t(bits));
                }
                else if (form == 3 || form == 7)
                {
                    val = Src1(ins, form, true, "T0", false);
                }
                else
                {
                    val = Src2Reg(ins, false);
                }
                ClearRegTracking(dst);
                Emit("MOV.F " + GuardedDst(ins, "R" + std::to_string(dst) + ".x") + ", " + val);
                return;
            }
            const std::string sa = Src0(ins, false);
            std::string sb, sc;
            if (form == 2 || form == 3 || form == 7)
            {
                sb = Src2Reg(ins, false);
                sc = Src1(ins, form, false, "T0", false);
            }
            else
            {
                sb = Src1(ins, form, false, "T0", false);
                sc = Src2Reg(ins, false);
            }
            ClearRegTracking(dst);
            Emit("MAD.S " + GuardedDst(ins, "R" + std::to_string(dst) + ".x") + ", " + sa + ", " + sb + ", " + sc);
            return;
        }

        // LEA (base == 0x011)
        if (base == 0x011)
        {
            if (dst >= 255) return;
            const std::string sa = Src0(ins, false);
            const std::string sb = Src1(ins, form, false, "T0", false);
            const unsigned sh = ins.Bits(75, 5);
            ClearRegTracking(dst);
            if (sh)
            {
                Emit("SHL.U T1.x, " + sa + ", " + IntLiteral(sh));
                Emit("ADD.U " + GuardedDst(ins, "R" + std::to_string(dst) + ".x") + ", T1.x, " + sb);
            }
            else
                Emit("ADD.U " + GuardedDst(ins, "R" + std::to_string(dst) + ".x") + ", " + sa + ", " + sb);
            return;
        }

        // LOP3 (base == 0x012)
        if (base == 0x012)
        {
            // Check for bindless handle OR: LOP3.LUT.0xfc Rd, Ra, c[0x10][off], RZ
            const unsigned lut = ins.Bits(72, 8);
            if (dst < 255 && (lut == 0xfc || lut == 0xfe))
            {
                if ((form == 5 || form == 3) && ins.ConstBank() == 0x10)
                {
                    UHandle h;
                    if (rHandles_.count(ins.SrcA())) h = rHandles_[ins.SrcA()];
                    h.c10Slots.insert(ins.ConstOffset() / 16);
                    rHandles_[dst] = std::move(h);
                    return;
                }
                if (form == 1 && (rHandles_.count(ins.SrcA()) || rHandles_.count(ins.Bits(32, 8))))
                {
                    UHandle h;
                    if (rHandles_.count(ins.SrcA()))
                        h.c10Slots.insert(rHandles_[ins.SrcA()].c10Slots.begin(), rHandles_[ins.SrcA()].c10Slots.end());
                    if (rHandles_.count(ins.Bits(32, 8)))
                        h.c10Slots.insert(rHandles_[ins.Bits(32, 8)].c10Slots.begin(),
                                          rHandles_[ins.Bits(32, 8)].c10Slots.end());
                    rHandles_[dst] = std::move(h);
                    return;
                }
            }
            if (dst >= 255) return;
            const std::string sa = Src0(ins, false);
            const std::string sb = Src1(ins, form, false, "T0", false);
            ClearRegTracking(dst);
            const std::string gdst = GuardedDst(ins, "R" + std::to_string(dst) + ".x");
            if (lut == 0xc0) Emit("AND.U " + gdst + ", " + sa + ", " + sb);
            else if (lut == 0xfc) Emit("OR.U " + gdst + ", " + sa + ", " + sb);
            else if (lut == 0x3c) Emit("XOR.U " + gdst + ", " + sa + ", " + sb);
            else if (lut == 0x0f) Emit("NOT.U " + gdst + ", " + sa);
            else Emit("MOV.U " + gdst + ", " + sa);
            return;
        }

        // IMNMX (base == 0x017)
        if (base == 0x017)
        {
            if (dst >= 255) return;
            const std::string sa = Src0(ins, false);
            const std::string sb = Src1(ins, form, false, "T0", false);
            const bool isMax = ins.Bits(90, 1) != 0;
            const bool isSigned = ins.Bits(73, 1) != 0;
            ClearRegTracking(dst);
            Emit(std::string(isMax ? "MAX" : "MIN") + (isSigned ? ".S " : ".U ") +
                 GuardedDst(ins, "R" + std::to_string(dst) + ".x") + ", " + sa + ", " + sb);
            return;
        }

        // SHF (base == 0x019)
        if (base == 0x019)
        {
            if (dst >= 255) return;
            const bool right = ins.Bits(76, 1) != 0;
            const unsigned ty = ins.Bits(73, 2);
            const bool isSigned = (ty == 3);
            const std::string shift = Src1(ins, form, false, "T0", false);
            const std::string val = right ? Src2Reg(ins, false) : Src0(ins, false);
            ClearRegTracking(dst);
            Emit(std::string(right ? (isSigned ? "SHR.S " : "SHR.U ") : "SHL.U ") +
                 GuardedDst(ins, "R" + std::to_string(dst) + ".x") + ", " + val + ", " + shift);
            return;
        }

        // F2I (base == 0x105)
        if (base == 0x105)
        {
            if (dst >= 255) return;
            const bool isSigned = ins.Bits(72, 1) != 0;
            const std::string s = Src1(ins, form, true, "T0");
            ClearRegTracking(dst);
            Emit(std::string(isSigned ? "TRUNC.S " : "TRUNC.U ") +
                 GuardedDst(ins, "R" + std::to_string(dst) + ".x") + ", " + s);
            return;
        }

        // I2FP (base == 0x045) / I2F (base == 0x106)
        if (base == 0x045 || base == 0x106)
        {
            if (dst >= 255) return;
            const bool isSigned = ins.Bits(74, 1) != 0;
            const std::string s = Src1(ins, form, false, "T0", false);
            ClearRegTracking(dst);
            Emit(std::string(isSigned ? "I2F.S " : "I2F.U ") + GuardedDst(ins, "R" + std::to_string(dst) + ".x") +
                 ", " + s);
            return;
        }

        // FRND (base == 0x107)
        if (base == 0x107)
        {
            if (dst >= 255) return;
            const unsigned rnd = ins.Bits(78, 2);
            const std::string s = Src1(ins, form, true, "T0");
            ClearRegTracking(dst);
            const char* rop = rnd == 1 ? "FLR.F " : rnd == 2 ? "CEIL.F " : rnd == 3 ? "TRUNC.F " : "ROUND.F ";
            Emit(std::string(rop) + GuardedDst(ins, "R" + std::to_string(dst) + ".x") + ", " + s);
            return;
        }

        // HADD2.F32 (0x230) / PRMT (0x816) / R2P (0x804) / P2R (0x803) / HSETP2 (0x234)
        if (op == 0x230)
        {
            if (dst >= 255) return;
            const std::string sb = Src1(ins, form, true, "T0");
            ClearRegTracking(dst);
            Emit("MOV.F " + GuardedDst(ins, "R" + std::to_string(dst) + ".x") + ", " + sb);
            return;
        }
        if (base == 0x016) // PRMT
        {
            if (dst >= 255) return;
            ClearRegTracking(dst);
            Emit("MOV.U " + GuardedDst(ins, "R" + std::to_string(dst) + ".x") + ", " + Src0(ins, false));
            return;
        }
        if (op == 0x804 || op == 0x803 || op == 0x234)
            return; // R2P / P2R / HSETP2 (used only inside DBuffer decal mask / lighting tails)
    }

public:
    Lifter(const Own::Payload& p, const Own::NativeProgram& prog, const SlotMap& slots)
        : payload_(p), prog_(prog), slots_(slots), bankMoved_(32, nullptr)
    {
        for (std::size_t slot = 0; slot < p.bindings.layout_hashes.size() && slot + 3 < 32; ++slot)
            bankMoved_[slot + 3] = FindLayoutByNewHash(p.bindings.layout_hashes[slot]);
    }

    std::vector<std::string> Run(int tangentZLoc = -1)
    {
        // Emit STORAGE declarations for any storage buffers found in srv
        for (const auto& kv : slots_.storageSlot)
            Emit("STORAGE sbo_buf" + std::to_string(kv.second) + "[] = { program.storage[" +
                 std::to_string(kv.second) + "] }");

        const BranchPlan bp = AnalyzeBranches(prog_.instructions);
        const AnchorScan anchors =
            payload_.bindings.stage == Own::Stage::Pixel ? ScanLitAnchors(prog_.instructions, tangentZLoc) : AnchorScan{};

        for (std::size_t k = 0; k < prog_.instructions.size(); ++k)
        {
            auto itEnd = bp.endifsBefore.find(k);
            if (itEnd != bp.endifsBefore.end())
                for (int e = 0; e < itEnd->second; ++e)
                    Emit("ENDIF");

            auto itBefore = anchors.before.find(k);
            if (itBefore != anchors.before.end())
                for (const auto& line : itBefore->second)
                    Emit(line);

            LiftOne(prog_.instructions[k], k, bp);

            auto itAfter = anchors.after.find(k);
            if (itAfter != anchors.after.end())
                for (const auto& line : itAfter->second)
                    Emit(line);
        }
        auto itFinal = bp.endifsBefore.find(prog_.instructions.size());
        if (itFinal != bp.endifsBefore.end())
            for (int e = 0; e < itFinal->second; ++e)
                Emit("ENDIF");
        if (lines_.empty())
            Emit("MOV.F result_color0, {0.0, 0.0, 0.0, 1.0}");
        return lines_;
    }
};

} // namespace Detail

inline void LiftPixelPayload(const CustomMaterial::Bytes& rawPayload, CustomMaterial::ShaderBindings& outHeader,
                             std::vector<std::string>& outLines)
{
    const Own::Payload payload = Own::ReadPayload(rawPayload);
    if (payload.bindings.stage != Own::Stage::Pixel)
        throw std::runtime_error("sage decompile: expected a pixel payload");
    const Own::NativeProgram prog = Own::ReadNativeProgram(payload.code, payload.bindings.stage);
    const Detail::SlotMap slots = Detail::BuildSlotMap(payload, prog);
    outHeader = Detail::LiftBindings(payload, prog, slots);
    int tangentZLoc = -1;
    for (const auto& v : outHeader.inputs)
    {
        const std::string base = v.name.substr(0, v.name.find("_centroid"));
        if (base == "in_texcoord11")
        {
            tangentZLoc = v.location;
            break;
        }
    }
    Detail::Lifter lifter(payload, prog, slots);
    outLines = lifter.Run(tangentZLoc);
}

} // namespace SageDecompile
} // namespace P4MapKit
