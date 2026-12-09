// Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later
// The SH-2 check, a reference: Ymir's SH-2 (libymir-core, GPL-3.0, linked from the Ymir checkout's own
// build), driven one instruction at a time on a bus that holds the check's three windows and
// refuses the rest, as Ymir's own SH-2 tests drive it (tests/ymir-core-tests/src/hw/sh2).
//
// ymir CASES OUT [-only ID]   one result per case; -only prints that case's end state as text
//
// A case is refused (its status says why) when the program reads or writes outside the windows,
// writes over its own code without saying so (SH2C_F_SMC), runs outside its code, or does not
// reach its end address within its step limit.
#include <ymir/hw/sh2/sh2.hpp>

#include "case.h"

using namespace ymir;

namespace {

uint8 g_mem[SH2C_NWIN][0x4000];
unsigned g_bad;
const struct sh2case *g_case;

uint8 *At(uint32 address, uint32 size, bool write = false) {
    const int w = sh2c_window(address);
    if (w < 0 || (address & (size - 1)) || (write && sh2c_code_write(g_case, address))) {
        if (!g_bad) {
            g_bad = S_BADACCESS;
        }
        return nullptr;
    }
    return &g_mem[w][(address & 0x1FFFFFFF) - sh2c_win[w].base];
}

uint8 Read8(uint32 a, void *) {
    const uint8 *p = At(a, 1);
    return p ? p[0] : 0;
}
uint16 Read16(uint32 a, void *) {
    const uint8 *p = At(a, 2);
    return p ? (p[0] << 8) | p[1] : 0;
}
uint32 Read32(uint32 a, void *) {
    const uint8 *p = At(a, 4);
    return p ? (static_cast<uint32>(p[0]) << 24) | (p[1] << 16) | (p[2] << 8) | p[3] : 0;
}
void Write8(uint32 a, uint8 v, void *) {
    if (uint8 *p = At(a, 1, true)) {
        p[0] = v;
    }
}
void Write16(uint32 a, uint16 v, void *) {
    if (uint8 *p = At(a, 2, true)) {
        p[0] = v >> 8;
        p[1] = v;
    }
}
void Write32(uint32 a, uint32 v, void *) {
    if (uint8 *p = At(a, 4, true)) {
        p[0] = v >> 24;
        p[1] = v >> 16;
        p[2] = v >> 8;
        p[3] = v;
    }
}

} // namespace

int main(int argc, char **argv) {
    static uint8 mem[SH2C_NWIN][0x4000];
    struct sh2case c;
    struct sh2res o;
    uint32 count;
    long only = -1;

    if (argc < 3) {
        fprintf(stderr, "ymir CASES OUT [-only ID]\n");
        return 2;
    }
    for (int i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "-only") && i + 1 < argc) {
            only = atol(argv[++i]);
        }
    }
    for (int w = 0; w < SH2C_NWIN; w++) {
        c.mem[w] = mem[w];
    }

    static sys::SH2Bus bus{};
    static sh2::SH2 sh2{bus, true};
    sh2::SH2::Probe &probe = sh2.GetProbe();
    bus.MapBoth(0x000'0000, 0x7FF'FFFF, nullptr, Read8, Read16, Read32, Write8, Write16, Write32);

    FILE *in = sh2c_open(argv[1], &count);
    FILE *out = only < 0 ? sh2r_create(argv[2], count) : nullptr;

    for (uint32 k = 0; k < count && sh2c_next(in, &c); k++) {
        if (only >= 0 && c.id != static_cast<uint32>(only)) {
            continue;
        }
        for (int w = 0; w < SH2C_NWIN; w++) {
            memcpy(g_mem[w], c.mem[w], sh2c_win[w].len);
        }
        g_case = &c;
        g_bad = S_SKIPPED; // the reset reads its vectors, outside the windows
        sh2.Reset(true);
        g_bad = 0;
        for (int i = 0; i < 16; i++) {
            probe.R(i) = c.reg[i];
        }
        probe.SR().u32 = c.reg[C_SR] & 0x3F3;
        probe.GBR() = c.reg[C_GBR];
        probe.VBR() = c.reg[C_VBR];
        probe.MAC().u64 = (static_cast<uint64>(c.reg[C_MACH]) << 32) | c.reg[C_MACL];
        probe.PR() = c.reg[C_PR];
        probe.PC() = c.reg[C_PC];
        probe.RefillPipeline();

        uint32 n;
        for (n = 0; n < c.steps && !g_bad; n++) {
            const uint32 pc = probe.PC();
            if (!probe.IsInDelaySlot()) {
                if (pc == c.end_pc) {
                    break;
                }
            }
            if ((pc & 1) || pc - sh2c_win[0].base >= SH2C_CODE_LEN) {
                g_bad = S_BADPC;
                break;
            }
            sh2.Step<false, false>();
        }

        memset(&o, 0, sizeof(o));
        o.id = c.id;
        o.status = g_bad ? g_bad : (probe.PC() == c.end_pc && !probe.IsInDelaySlot() ? S_OK : S_TIMEOUT);
        o.steps = n;
        for (int i = 0; i < 16; i++) {
            o.reg[i] = probe.R(i);
        }
        o.reg[C_SR] = probe.SR().u32;
        o.reg[C_GBR] = probe.GBR();
        o.reg[C_VBR] = probe.VBR();
        o.reg[C_MACH] = probe.MAC().u64 >> 32;
        o.reg[C_MACL] = static_cast<uint32>(probe.MAC().u64);
        o.reg[C_PR] = probe.PR();
        o.reg[C_PC] = probe.PC();
        for (int w = 0; w < SH2C_NWIN; w++) {
            o.hash[w] = sh2c_hash(g_mem[w], sh2c_win[w].len);
        }
        if (out) {
            fwrite(&o, sizeof(o), 1, out);
        } else {
            sh2r_print("ymir", &o);
            for (int w = 0; w < SH2C_NWIN; w++) {
                for (uint32 i = 0; i < sh2c_win[w].len; i++) {
                    if (g_mem[w][i] != c.mem[w][i]) {
                        printf(" %08X: %02X -> %02X\n", sh2c_win[w].base + i, c.mem[w][i], g_mem[w][i]);
                    }
                }
            }
        }
    }
    if (out) {
        fclose(out);
    }
    return 0;
}
