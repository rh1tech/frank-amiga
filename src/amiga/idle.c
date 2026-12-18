// Busy-wait loops the CPU need not run (amiga.c's cpu_until, once a slice).
//
// State of the Art's CPU time, by PC (the host bench): over 40% of its
// instructions were loops like these, and a faster CPU (the A1200 load test)
// only spins them more often:
//
//   T: cmpi.w #$236,$45330.l      T: btst #5,$dff01f.l       T: dbra d7,T
//      bcs.s  T                      beq.s T
//
// dbra Dn,* is skipped exactly: as many passes as the slice holds come off Dn
// (10 cycles each; the last, falling through, is left to the CPU), slice after
// slice while the PC stays on it.
//
// A test + Bcc back to it (cmpi / btst #n / tst / cmp <ea>,Dn, on abs.w, abs.l
// or (d16,An)) reads one value and changes nothing.  When the CPU ends two
// slices in a row inside such a loop and the value still takes the branch, the
// following slices are not run while it does and no interrupt is pending:
// re-read each slice, the value tells when the loop would have left.  The
// branch is worked out from the value (still_looping), so a value that moves
// without ending the loop does not start the count again: R-Type II on the
// A1200 spent 36% of its instructions in "cmpi.b #$D7,$dff006 / bne" (VHPOSR's
// line changes every line, a slice or two) and 27% in "cmp.l (8,A6),D0 / beq"
// (a counter its interrupt moves).  What may change it -
// an interrupt handler, the blitter, a disk DMA, the beam - acts between slices
// here anyway, so the loop leaves at most one slice later than it would have.
// Only values with no side effect on read are watched: RAM and ROM, the custom
// registers DMACONR, VPOSR, VHPOSR, JOYxDAT, POTGOR, INTENAR, INTREQR, and the
// CIAs' port registers (never ICR, which a read clears).
#include "amiga_int.h"
#include "m68k.h"
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-variable"     // Musashi's header, not ours
#include "m68kcpu.h"
#pragma GCC diagnostic pop

static struct {
    uint32_t t, b;          // the loop: its test at t, its Bcc at b (T_PTR: its first and last PC)
    uint32_t addr, val;
    uint32_t imm;           // cmpi's immediate, btst's bit, cmp's Dn
    uint8_t  size;          // 1, 2, 4 bytes
    uint8_t  seen;          // slice ends found in it with the branch still taken
    uint8_t  kind;          // T_CMPI, T_BTST, T_TST, T_CMP; T_PTR (ptr_loop_at)
    uint8_t  cc;            // the Bcc's condition (2..15)
    uint32_t paddr, pval;   // T_PTR: the pointer's longword and its value
} lp;
enum { T_CMPI, T_BTST, T_TST, T_CMP, T_PTR };
static uint32_t rej_pc = 1;  // the last PC that is no loop (odd: none)
static uint32_t dbra_pc = 1;  // a dbra Dn,* being skipped (odd: none), and its Dn
static uint8_t  dbra_reg;
static uint16_t probe_line = 0xFFFF;   // the line a new loop was last looked for on

static inline uint16_t op16(uint32_t a) { return (uint16_t)m68k_read_memory_16(a); }

// The test at t: its length and the address it reads; false if not one of ours.
static bool test_at(uint32_t t, uint32_t *len, uint32_t *addr, uint8_t *size, uint8_t *kind, uint32_t *imm) {
    const uint16_t op = op16(t);
    uint32_t l = 2;
    uint8_t sz;
    if ((op & 0xFF00) == 0x0C00 && (op & 0xC0) != 0xC0) {           // CMPI.s #imm,<ea>
        sz = (uint8_t)(1u << ((op >> 6) & 3));
        *kind = T_CMPI;
        *imm = sz == 4 ? (uint32_t)op16(t + 2) << 16 | op16(t + 4) : sz == 2 ? op16(t + 2) : op16(t + 2) & 0xFFu;
        l += sz == 4 ? 4 : 2;
    } else if ((op & 0xFFC0) == 0x0800) {                           // BTST #n,<ea>
        sz = 1;
        *kind = T_BTST;
        *imm = op16(t + 2) & 7u;
        l += 2;
    } else if ((op & 0xFF00) == 0x4A00 && (op & 0xC0) != 0xC0) {    // TST.s <ea>
        sz = (uint8_t)(1u << ((op >> 6) & 3));
        *kind = T_TST;
        *imm = 0;
    } else if ((op & 0xF100) == 0xB000 && (op & 0xC0) != 0xC0) {    // CMP.s <ea>,Dn
        sz = (uint8_t)(1u << ((op >> 6) & 3));
        *kind = T_CMP;
        *imm = (op >> 9) & 7u;
    } else {
        return false;
    }
    const unsigned mode = (op >> 3) & 7, reg = op & 7;
    uint32_t a;
    if (mode == 5) {                                                // (d16,An)
        a = m68ki_cpu.dar[8 + reg] + (uint32_t)(int32_t)(int16_t)op16(t + l);
        l += 2;
    } else if (mode == 7 && reg == 0) {                             // abs.w
        a = (uint32_t)(int32_t)(int16_t)op16(t + l);
        l += 2;
    } else if (mode == 7 && reg == 1) {                             // abs.l
        a = (uint32_t)op16(t + l) << 16 | op16(t + l + 2);
        l += 4;
    } else {
        return false;
    }
    *len = l; *addr = a & 0xFFFFFF; *size = sz;
    return true;
}

// Bcc.s back to t at b (not BRA / BSR, whose loop the test cannot end).
static bool bcc_back(uint32_t b, uint32_t t, uint8_t *cc) {
    const uint16_t op = op16(b);
    if ((op & 0xF000) != 0x6000 || ((op >> 8) & 0xF) < 2) return false;
    const int d = (int8_t)(op & 0xFF);
    *cc = (uint8_t)((op >> 8) & 0xF);
    return d < 0 && b + 2 + (uint32_t)d == t;
}

// frank-amiga: a compiler's wait for a flag behind a pointer (Castlevania
// AGA's VBL wait, all of a frame's spare time on the A1200):
//   L:    movea.l d16(Ax),Ay      lea d16(Ay),Ay      move.w (Ay),Dz
//         tst.w Dz                beq.w L+20          bra.w L
// It passes while the word is not 0, and each pass sets Ay, Dz and the flags
// to the same values: skipped while the pointer and the word stay as they are.
static bool ptr_loop_at(uint32_t L) {
    const uint16_t o0 = op16(L), o1 = op16(L + 4), o2 = op16(L + 8);
    if ((o0 & 0xF1F8) != 0x2068) return false;                       // movea.l d16(Ax),Ay
    const unsigned x = o0 & 7, y = (o0 >> 9) & 7;
    if (o1 != (uint16_t)(0x41E8 | y << 9 | y)) return false;        // lea d16(Ay),Ay
    if ((o2 & 0xF1F8) != 0x3010 || (o2 & 7) != y) return false;      // move.w (Ay),Dz
    const unsigned z = (o2 >> 9) & 7;
    if (op16(L + 10) != (uint16_t)(0x4A40 | z)) return false;        // tst.w Dz
    if (op16(L + 12) != 0x6700 || op16(L + 14) != 0x0006) return false;   // beq.w L+20
    if (op16(L + 16) != 0x6000 || op16(L + 18) != 0xFFEE) return false;   // bra.w L
    const uint32_t pa = (m68ki_cpu.dar[8 + x] + (uint32_t)(int32_t)(int16_t)op16(L + 2)) & 0xFFFFFF;
    uint32_t pv, v;
    if (!mem_peek(pa, 4, &pv)) return false;
    const uint32_t a = (pv + (uint32_t)(int32_t)(int16_t)op16(L + 6)) & 0xFFFFFF;
    if (!mem_peek(a, 2, &v) || v == 0) return false;
    lp.kind = T_PTR; lp.t = L; lp.b = L + 16; lp.paddr = pa; lp.pval = pv;
    lp.addr = a; lp.size = 2; lp.val = v; lp.seen = 1;
    return true;
}

// Would the loop's Bcc be taken on the value v?  The test's flags, then the
// condition.  BTST sets Z alone: on another condition the loop is taken to go
// on while the value is the one it was found with.  In flash (once a slice,
// and only inside a loop already found): 0.4 KB of SRAM it need not take.
__attribute__((noinline)) static bool still_looping(uint32_t v) {
    const uint32_t msb = 1u << (lp.size * 8 - 1), mask = msb | (msb - 1);
    bool n, z, vf = false, c = false;
    if (lp.kind == T_BTST) {
        if (lp.cc != 6 && lp.cc != 7) return v == lp.val;
        z = !((v >> lp.imm) & 1);
        return lp.cc == 7 ? z : !z;
    }
    if (lp.kind == T_TST) {
        n = (v & msb) != 0; z = (v & mask) == 0;
    } else {
        const uint32_t src = (lp.kind == T_CMPI ? lp.imm : v) & mask;                    // dst - src
        const uint32_t dst = (lp.kind == T_CMPI ? v : m68ki_cpu.dar[lp.imm]) & mask;
        const uint32_t res = (dst - src) & mask;
        n = (res & msb) != 0; z = res == 0;
        vf = ((src ^ dst) & (res ^ dst) & msb) != 0;
        c = src > dst;
    }
    switch (lp.cc) {
    case 2:  return !c && !z;       // HI
    case 3:  return c || z;         // LS
    case 4:  return !c;             // CC
    case 5:  return c;              // CS
    case 6:  return !z;             // NE
    case 7:  return z;              // EQ
    case 8:  return !vf;            // VC
    case 9:  return vf;             // VS
    case 10: return !n;             // PL
    case 11: return n;              // MI
    case 12: return n == vf;        // GE
    case 13: return n != vf;        // LT
    case 14: return !z && n == vf;  // GT
    default: return z || n != vf;   // LE
    }
}

// dbra Dn,* at the PC: as many 10-cycle passes as fit, off Dn.
AMIGA_HOT static bool dbra_skip(unsigned reg, uint64_t target) {
    const unsigned mul = A.cpu_mul > 1 ? A.cpu_mul : 1;
    uint *dn = &m68ki_cpu.dar[reg];
    const uint32_t cnt = *dn & 0xFFFF;                              // passes before it falls through
    const uint64_t avail = (target - A.cpu_cyc) * mul / 10;
    const uint32_t k = cnt < avail ? cnt : (uint32_t)avail;
    if (k) {
        *dn = (*dn & 0xFFFF0000u) | ((cnt - k) & 0xFFFF);
        const uint32_t c = k * 10 + A.cpu_rem;
        A.cpu_cyc += c / mul;
        A.cpu_rem = (uint8_t)(c % mul);
        A.idle_cycles += c / mul;
    }
    return A.cpu_cyc >= target;
}

// Cheap on the slices that find nothing: a loop already known is checked every
// slice (a value read, an interrupt test), a new one looked for once a line (an
// opcode read at the PC: PSRAM on the board).
AMIGA_HOT bool idle_skip(uint64_t target) {
    if (A.cpu_cyc >= target) return true;                           // the last instruction ran past it
    const uint32_t pc = m68ki_cpu.pc & 0xFFFFFF;
    if (m68ki_cpu.stopped || m68ki_cpu.t1_flag) return false;
    const unsigned lvl = m68ki_cpu.int_level;
    if (lvl == 0x700 || lvl > m68ki_cpu.int_mask) { lp.seen = 0; dbra_pc = 1; return false; }

    if (pc == dbra_pc) return dbra_skip(dbra_reg, target);

    // A test + Bcc loop, at its test or at its branch (T_PTR: anywhere in it,
    // while the pointer and the word stay as they are).
    if (lp.seen && (lp.kind == T_PTR ? pc >= lp.t && pc <= lp.b : pc == lp.t || pc == lp.b)) {
        uint32_t v, pv;
        if (mem_peek(lp.addr, lp.size, &v) &&
            (lp.kind == T_PTR ? v == lp.val && mem_peek(lp.paddr, 4, &pv) && pv == lp.pval : still_looping(v))) {
            lp.val = v;
            if (lp.seen >= 2) {                                     // still waiting: skip the slice
                A.idle_cycles += (uint32_t)(target - A.cpu_cyc);
                A.cpu_cyc = target;
                return true;
            }
            lp.seen++;
            return false;
        }
        lp.seen = 0;
        return false;
    }
    lp.seen = 0;
    dbra_pc = 1;
    if (pc == rej_pc || A.vpos == probe_line) return false;
    probe_line = A.vpos;

    const uint16_t op = op16(pc);
    {   // which of the pointer loop's instructions the PC would be at: one candidate L
        int k = -1;
        if ((op & 0xF1F8) == 0x2068) k = 0;
        else if ((op & 0xF1F8) == 0x41E8) k = 4;
        else if ((op & 0xF1F8) == 0x3010) k = 8;
        else if ((op & 0xFFF8) == 0x4A40) k = 10;
        else if (op == 0x6700) k = 12;
        else if (op == 0x6000) k = 16;
        if (k >= 0 && ptr_loop_at(pc - (uint32_t)k)) return false;
    }
    if ((op & 0xFFF8) == 0x51C8 && op16(pc + 2) == 0xFFFE) {       // dbra Dn,* (51C8+n FFFE)
        dbra_pc = pc;
        dbra_reg = op & 7;
        return dbra_skip(dbra_reg, target);
    }
    uint32_t t = pc, len, addr;
    uint8_t size;
    if ((op & 0xF000) == 0x6000) {                                  // at the branch: the test before it
        const int d = (int8_t)(op & 0xFF);
        if (d >= 0 || d < -10) { rej_pc = pc; return false; }
        t = pc + 2 + (uint32_t)d;
    }
    uint8_t kind, cc;
    uint32_t imm;
    if (!test_at(t, &len, &addr, &size, &kind, &imm) || !bcc_back(t + len, t, &cc) || (pc != t && pc != t + len) ||
        !mem_peek(addr, size, &lp.val)) {
        rej_pc = pc;
        return false;
    }
    lp.t = t; lp.b = t + len; lp.addr = addr; lp.size = size; lp.kind = kind; lp.imm = imm; lp.cc = cc; lp.seen = 1;
    return false;
}

// Snapshots and resets: start over.
void idle_reset(void) { lp.seen = 0; rej_pc = dbra_pc = 1; probe_line = 0xFFFF; }
