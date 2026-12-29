#pragma once
#include "iop.hpp"

namespace ps2::iop::block {
enum Op : std::uint8_t {
    kNop = 0,  // also every register operation whose result goes to r0
    kSll, kSrl, kSra, kSllv, kSrlv, kSrav, kJr, kJalr, kSyscall, kBreak, kMfhi, kMthi, kMflo, kMtlo, kMult, kMultu, kDiv, kDivu,
    kAddu, kSubu, kAnd, kOr, kXor, kNor, kSlt, kSltu,
    kRegimm, kJ, kJal, kBeq, kBne, kBlez, kBgtz, kAddiu, kSlti, kSltiu, kAndi, kOri, kXori, kLui, kCop0,
    kLb, kLh, kLwl, kLw, kLbu, kLhu, kLwr, kSb, kSh, kSwl, kSw, kSwr, kHle, kBad,
};

struct Decoded {
    std::uint32_t word;
    std::uint8_t op, rs, rt, rd;
};
static_assert(sizeof(Decoded) == 8);



inline Decoded decode(std::uint32_t w) {
    const auto rs = static_cast<std::uint8_t>((w >> 21) & 31u), rt = static_cast<std::uint8_t>((w >> 16) & 31u),
               rd = static_cast<std::uint8_t>((w >> 11) & 31u);
    auto op = kBad;
    switch (w >> 26) {
    case 0x00: {
        static constexpr Op kSpecial[64] = {
            kSll, kBad, kSrl, kSra, kSllv, kBad, kSrlv, kSrav, kJr, kJalr, kBad, kBad, kSyscall, kBreak, kBad, kNop,
            kMfhi, kMthi, kMflo, kMtlo, kBad, kBad, kBad, kBad, kMult, kMultu, kDiv, kDivu, kBad, kBad, kBad, kBad,
            kAddu, kAddu, kSubu, kSubu, kAnd, kOr, kXor, kNor, kBad, kBad, kSlt, kSltu, kBad, kBad, kBad, kBad,
            kBad, kBad, kBad, kBad, kBad, kBad, kBad, kBad, kBad, kBad, kBad, kBad, kBad, kBad, kBad, kBad};
        op = kSpecial[w & 63u];
        const bool to_rd = (op >= kSll && op <= kSrav) || op == kMfhi || op == kMflo || (op >= kAddu && op <= kSltu);
        if (to_rd && rd == 0) op = kNop;
        break;
    }
    case 0x01: op = kRegimm; break;
    case 0x02: op = kJ; break;
    case 0x03: op = kJal; break;
    case 0x04: op = kBeq; break;
    case 0x05: op = kBne; break;
    case 0x06: op = kBlez; break;
    case 0x07: op = kBgtz; break;
    case 0x08: case 0x09: op = rt ? kAddiu : kNop; break;
    case 0x0A: op = rt ? kSlti : kNop; break;
    case 0x0B: op = rt ? kSltiu : kNop; break;
    case 0x0C: op = rt ? kAndi : kNop; break;
    case 0x0D: op = rt ? kOri : kNop; break;
    case 0x0E: op = rt ? kXori : kNop; break;
    case 0x0F: op = rt ? kLui : kNop; break;
    case 0x10: op = kCop0; break;
    case 0x20: op = kLb; break;
    case 0x21: op = kLh; break;
    case 0x22: op = kLwl; break;
    case 0x23: op = kLw; break;
    case 0x24: op = kLbu; break;
    case 0x25: op = kLhu; break;
    case 0x26: op = kLwr; break;
    case 0x28: op = kSb; break;
    case 0x29: op = kSh; break;
    case 0x2A: op = kSwl; break;
    case 0x2B: op = kSw; break;
    case 0x2E: op = kSwr; break;
    case 0x2F: op = kNop; break;
    case kHleOpcode: op = kHle; break;
    default: break;
    }
    return Decoded{w, static_cast<std::uint8_t>(op), rs, rt, rd};
}
inline constexpr unsigned kMaxBlock = 64;
inline bool in_block(std::uint8_t op) { return op != kSyscall && op != kBreak && op != kCop0 && op != kHle && op != kBad; }
inline bool ends_block(std::uint8_t op) { return (op >= kJr && op <= kJalr) || (op >= kRegimm && op <= kBgtz); }
}
