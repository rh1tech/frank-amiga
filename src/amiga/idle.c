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
// A test + Bcc back to it (cmpi / btst #n / tst, on abs.w, abs.l or (d16,An))
// reads one value and changes nothing.  When the CPU ends two slices in a row
// inside such a loop with the value unchanged, the following slices are not
// run while the value stays the same and no interrupt is pending: re-read each
// slice, the value tells when the loop would have left.  What may change it -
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
    uint32_t t, b;          // the loop: its test at t, its Bcc at b (kind 1: its first and last PC)
    uint32_t addr, val;
    uint8_t  size;          // 1, 2, 4 bytes
    uint8_t  seen;          // slice ends found in it with the value unchanged
    uint8_t  kind;          // 0: test + Bcc; 1: a pointer reloaded each pass (ptr_loop_at)
    uint32_t paddr, pval;   // kind 1: the pointer's longword and its value
} lp;
static uint32_t rej_pc = 1;  // the last PC that is no loop (odd: none)
static uint32_t dbra_pc = 1;  // a dbra Dn,* being skipped (odd: none), and its Dn
static uint8_t  dbra_reg;
static uint16_t probe_line = 0xFFFF;   // the line a new loop was last looked for on

static inline uint16_t op16(uint32_t a) { return (uint16_t)m68k_read_memory_16(a); }

// The test at t: its length and the address it reads; false if not one of ours.
static bool test_at(uint32_t t, uint32_t *len, uint32_t *addr, uint8_t *size) {
    const uint16_t op = op16(t);
    uint32_t l = 2;
    uint8_t sz;
    if ((op & 0xFF00) == 0x0C00 && (op & 0xC0) != 0xC0) {           // CMPI.s #imm,<ea>
        sz = (uint8_t)(1u << ((op >> 6) & 3));
        l += sz == 4 ? 4 : 2;
    } else if ((op & 0xFFC0) == 0x0800) {                           // BTST #n,<ea>
        sz = 1;
        l += 2;
    } else if ((op & 0xFF00) == 0x4A00 && (op & 0xC0) != 0xC0) {    // TST.s <ea>
        sz = (uint8_t)(1u << ((op >> 6) & 3));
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
static bool bcc_back(uint32_t b, uint32_t t) {
    const uint16_t op = op16(b);
    if ((op & 0xF000) != 0x6000 || ((op >> 8) & 0xF) < 2) return false;
    const int d = (int8_t)(op & 0xFF);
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
    lp.kind = 1; lp.t = L; lp.b = L + 16; lp.paddr = pa; lp.pval = pv;
    lp.addr = a; lp.size = 2; lp.val = v; lp.seen = 1;
    return true;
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

    // A test + Bcc loop, at its test or at its branch (kind 1: anywhere in it).
    if (lp.seen && (lp.kind ? pc >= lp.t && pc <= lp.b : pc == lp.t || pc == lp.b)) {
        uint32_t v, pv;
        if (mem_peek(lp.addr, lp.size, &v) && v == lp.val &&
            (!lp.kind || (mem_peek(lp.paddr, 4, &pv) && pv == lp.pval))) {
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
    if (!test_at(t, &len, &addr, &size) || !bcc_back(t + len, t) || (pc != t && pc != t + len) ||
        !mem_peek(addr, size, &lp.val)) {
        rej_pc = pc;
        return false;
    }
    lp.kind = 0; lp.t = t; lp.b = t + len; lp.addr = addr; lp.size = size; lp.seen = 1;
    return false;
}

// Snapshots and resets: start over.
void idle_reset(void) { lp.seen = 0; rej_pc = dbra_pc = 1; probe_line = 0xFFFF; }
