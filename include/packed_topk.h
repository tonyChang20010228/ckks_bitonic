// include/packed_topk.h
// Slot-packed oblivious Bitonic top-K (header-only, OpenFHE CKKS). Used by DataCloud::performPackedFilter
// and exp/packed_stage.cpp; plaintext reference of the same network: exp/sim_topk_filter.py.
//
// Layout for n positions (a power of two) and `slots` slots per ciphertext:
//   D    : distance in [0,1] of position j in slot b*n+j for EVERY block b (period n; padding = 1)
//   Y[i] : one-hot labels, per = slots/n classes per ciphertext; class c of position j is in
//          slot (c % per)*n + j of Y[c / per] (a partly filled last ciphertext repeats its classes)
// One stage is one batch of independent compare-exchanges: g = 0.5 + 0.5*P(z) with z = tau*(partner - self),
// X' = X + (partner - X)*g, applied to D and every Y[i] with the same g.
#pragma once
#include "bitonic_fixed.h"

#include <algorithm>
#include <cstdlib>
#include <stdexcept>
#include <utility>
#include <vector>

namespace topk {
using namespace lbcrypto;
using onehot::CT;
using Pairs = std::vector<std::pair<uint32_t, uint32_t>>;  // (position receiving the min, ... the max)
using Poly = std::vector<std::vector<double>>;             // composite odd sign polynomial

// Sort kout-blocks (alternating directions), then merge them pairwise keeping the kout smallest.
// Afterwards positions 0..kout-1 hold the kout smallest, ascending. Same as network() in sim_topk_filter.py.
inline std::vector<Pairs> Network(uint32_t n, uint32_t kout) {
    std::vector<Pairs> st;
    for (uint32_t block = 2; block <= kout; block *= 2)
        for (uint32_t j = block / 2; j >= 1; j /= 2) {
            Pairs p;
            for (uint32_t lo = 0; lo < n; ++lo)
                if (!(lo & j)) p.push_back((lo & block) == 0 ? std::make_pair(lo, lo + j) : std::make_pair(lo + j, lo));
            st.push_back(p);
        }
    for (uint32_t step = kout; step < n; step *= 2) {
        Pairs first;
        for (uint32_t s = 0; s < n; s += 2 * step)
            for (uint32_t o = 0; o < kout; ++o) first.push_back({s + o, s + o + step});
        st.push_back(first);
        for (uint32_t j = kout / 2; j >= 1; j /= 2) {
            Pairs p;
            for (uint32_t s = 0; s < n; s += 2 * step) {
                const bool asc = ((s / (2 * step)) % 2) == 0;
                for (uint32_t o = 0; o < kout; ++o)
                    if (!(o & j)) p.push_back(asc ? std::make_pair(s + o, s + o + j) : std::make_pair(s + o + j, s + o));
            }
            st.push_back(p);
        }
    }
    return st;
}

// levels one stage consumes: partner mask + sign polynomial + the final product
inline uint32_t StageLevels(const Poly& poly) {
    uint32_t l = 2;
    for (const auto& s : poly) l += bitonicfx::PolyDepth(s.size());
    return l;
}

inline uint32_t LabelCiphertexts(uint32_t slots, uint32_t n, uint32_t classes) {
    const uint32_t per = slots / n;
    return (classes + per - 1) / per;
}

// Plaintext slot vector of label ciphertext i; y[c][j] = weight of class c at position j.
inline std::vector<double> LabelSlots(const std::vector<std::vector<double>>& y, uint32_t i, uint32_t slots) {
    const uint32_t classes = y.size(), n = y.at(0).size(), per = slots / n;
    const uint32_t first = i * per, count = std::min(per, classes - first);
    std::vector<double> v(slots);
    for (uint32_t s = 0; s < slots; ++s) v[s] = y[first + (s / n) % count][s % n];
    return v;
}

// One compare-exchange stage on (D, Y).
// keep > 0 (only for a stage whose pairs all lie below `keep`, i.e. the last one): positions >= keep are
// zeroed (up to CKKS noise) in D and Y in the same multiplication depth. Measured with exp/filter_e2e.cpp
// leakcheck; there is no security proof for what the noise itself carries.
inline void Stage(const CryptoContext<DCRTPoly>& cc, const Pairs& pairs, uint32_t n, uint32_t slots, CT& D,
                  std::vector<CT>& Y, const Poly& poly, uint32_t keep = 0) {
    const int32_t off = std::abs((int32_t)pairs.at(0).second - (int32_t)pairs.at(0).first);
    std::vector<double> lo(slots, 0), hi(slots, 0), idle(slots, 1), tlo(slots, 0), thi(slots, 0), tau(slots, 0);
    for (const auto& pr : pairs) {
        if (std::abs((int32_t)pr.second - (int32_t)pr.first) != off) throw std::runtime_error("mixed offsets");
        if (keep && (pr.first >= keep || pr.second >= keep)) throw std::runtime_error("pair outside kept positions");
        for (uint32_t c = 0; c < slots / n; ++c) {
            const uint32_t mn = c * n + pr.first, mx = c * n + pr.second;
            const uint32_t a = std::min(mn, mx), b = std::max(mn, mx);
            lo[a] = 1;
            hi[b] = 1;
            idle[a] = idle[b] = 0;
            tau[mn] = -1;
            tau[mx] = 1;
            tlo[a] = tau[a];
            thi[b] = tau[b];
        }
    }
    std::vector<double> kept(slots, 0);
    if (keep)
        for (uint32_t s = 0; s < slots; ++s) {
            kept[s] = s % n < keep ? 1 : 0;
            idle[s] *= kept[s];
        }
    auto pt = [&](const std::vector<double>& v) { return cc->MakeCKKSPackedPlaintext(v); };
    const Plaintext plo = pt(lo), phi = pt(hi), pidle = pt(idle), ptlo = pt(tlo), pthi = pt(thi), ptau = pt(tau);
    const Plaintext pkept = pt(kept);

    CT upD = cc->EvalRotate(D, off), dnD = cc->EvalRotate(D, -off);
    CT pD = cc->EvalAdd(cc->EvalAdd(cc->EvalMult(upD, plo), cc->EvalMult(dnD, phi)), cc->EvalMult(D, pidle));
    CT z = cc->EvalSub(cc->EvalAdd(cc->EvalMult(upD, ptlo), cc->EvalMult(dnD, pthi)), cc->EvalMult(D, ptau));
    for (size_t s = 0; s + 1 < poly.size(); ++s) z = onehot::OddPoly(cc, z, poly[s], 1.0, 0.0);
    CT g = onehot::OddPoly(cc, z, poly.back(), 0.5, 0.5);
    CT baseD = keep ? cc->EvalMult(D, pkept) : D;
    D = cc->EvalAdd(baseD, cc->EvalMult(cc->EvalSub(pD, baseD), g));
#pragma omp parallel for
    for (int i = 0; i < (int)Y.size(); ++i) {
        CT pY = cc->EvalAdd(cc->EvalAdd(cc->EvalMult(cc->EvalRotate(Y[i], off), plo),
                                        cc->EvalMult(cc->EvalRotate(Y[i], -off), phi)),
                            cc->EvalMult(Y[i], pidle));
        CT base = keep ? cc->EvalMult(Y[i], pkept) : Y[i];
        Y[i] = cc->EvalAdd(base, cc->EvalMult(cc->EvalSub(pY, base), g));
    }
}
}  // namespace topk
