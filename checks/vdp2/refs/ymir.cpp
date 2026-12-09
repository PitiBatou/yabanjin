// Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later
// The VDP2 check's reference: Ymir's VDP2 (libymir-core, GPL-3.0, linked from a Ymir
// build by build.sh ref; its software renderer on the caller's thread). Nothing of Ymir is copied here.
//
// ymir OUTDIR STATE...   OUTDIR/<name>.ymir per state (state.h's v2o, 8 bits a channel)
//
// A state's registers, VRAM and colour RAM are written through the bus as the CPU would (the
// registers first: colour RAM's layout follows RAMCTL; in mode 0 only the first 1,024 words,
// which land in both halves), VDP1's displayed framebuffer is set in place, its frame change
// left manual, and the VDP's own phase event runs three frames, or four to reach the state's
// field: TVMD is latched at a frame's start, and the last frame's picture is kept. A state's
// field is that of its rows (V2S_ODD: rows 1, 3, 5...), Ymir's internal ODD.
#include <memory>
#include <ymir/hw/vdp/vdp.hpp>
#include <ymir/sys/bus.hpp>
#include <ymir/core/scheduler.hpp>
#include <ymir/core/configuration.hpp>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "state.h"

using namespace ymir;

unsigned g_wbDiagFrame;   // the local Ymir's diagnostics read these two
void WbPCs(unsigned *mpc, unsigned *mpr, unsigned *spc) { *mpc = *mpr = *spc = 0; }

namespace {

std::vector<uint32> g_pic;
uint32 g_w, g_h, g_frames;

void FrameComplete(uint32 *fb, uint32 width, uint32 height, void *) {
    g_w = width;
    g_h = height;
    g_pic.assign(fb, fb + width * height);
    g_frames++;
}

void *Slurp(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        perror(path);
        exit(1);
    }
    fseek(f, 0, SEEK_END);
    *n = ftell(f);
    fseek(f, 0, SEEK_SET);
    void *p = malloc(*n);
    if (fread(p, 1, *n, f) != *n) {
        perror(path);
        exit(1);
    }
    fclose(f);
    return p;
}

} // namespace

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "ymir OUTDIR STATE...\n");
        return 2;
    }
    for (int i = 2; i < argc; i++) {
        size_t n;
        auto *s = static_cast<struct v2s *>(Slurp(argv[i], &n));
        if (n < sizeof(*s) || s->magic != V2S_MAGIC) {
            fprintf(stderr, "%s: not a state\n", argv[i]);
            return 1;
        }

        // A VDP of its own per state: nothing is carried from one to the next
        auto sched = std::make_unique<core::Scheduler>();
        auto cfg = std::make_unique<core::Configuration>();
        cfg->swRenderer.threadedVDP1 = false;
        cfg->swRenderer.threadedVDP2 = false;
        cfg->swRenderer.threadedDeinterlacer = false;
        auto vdp = std::make_unique<vdp::VDP>(*sched, *cfg);
        // after the VDP exists: it takes the standard from the change
        if (s->flags & V2S_PAL) {
            cfg->system.videoStandard = core::config::sys::VideoStandard::PAL;
        }
        vdp->MapCallbacks({nullptr, [](bool, bool, void *) {}}, {nullptr, [](bool, void *) {}},
                          {nullptr, [](void *) {}}, {nullptr, [](void *) {}}, {nullptr, [](void *) {}});
        auto bus = std::make_unique<sys::SH2Bus>();
        vdp->MapMemory(*bus);
        vdp->SetSoftwareRenderCallback({nullptr, FrameComplete});

        for (uint32 a = 0; a < V2S_NREG; a++) {
            if (a != 0x004 / 2 && a != 0x008 / 2 && a != 0x00A / 2) {
                bus->Write<uint16>(0x5F80000 + (a << 1), s->regs[a]);
            }
        }
        for (uint32 a = 0; a < 0x80000; a += 2) {
            bus->Write<uint16>(0x5E00000 + a, (s->vram[a] << 8) | s->vram[a + 1]);
        }
        const uint32 ncram = (((s->regs[0x00E / 2] >> 12) & 3) == 0) ? 0x800 : 0x1000;
        for (uint32 a = 0; a < ncram; a += 2) {
            bus->Write<uint16>(0x5F00000 + a, (s->cram[a] << 8) | s->cram[a + 1]);
        }
        // TVMR without its VBlank erase; the frame change manual, so nothing swaps or erases
        bus->Write<uint16>(0x5D00000, s->tvmr & 0x7);
        vdp->m_state.regs1.fbSwapMode = true;
        vdp->m_state.regs1.fbParamsChanged = false;
        memcpy(vdp->m_state.mem1.FBRAM[vdp->m_state.fbIndex.display].data(), s->fb, 0x40000);

        const bool interlaced = ((s->regs[0] >> 6) & 3) >= 2;
        const bool odd = (s->flags & V2S_ODD) != 0;
        g_frames = 0;
        uint32 want = 3;
        bool drawnOdd = false; // the field of the frame being drawn
        for (uint64 guard = 0; g_frames < want; guard++) {
            const uint32 before = g_frames;
            const sint64 r = sched->RemainingCount();
            sched->Advance(r > 0 ? r : 1);
            if (guard > 40000000) {
                fprintf(stderr, "%s: no frame\n", argv[i]);
                return 1;
            }
            if (g_frames != before && g_frames < want) {
                // ODD has already changed for the frame that starts now
                drawnOdd = vdp->m_state.regs2.TVSTAT.ODD;
                // the frame about to be drawn last is the other field: one more
                if (g_frames == want - 1 && interlaced && want == 3 && drawnOdd != odd) {
                    want = 4;
                }
            }
        }

        if (getenv("YMIRFUZZ_DEBUG")) {
            const auto &r1 = vdp->m_state.regs1;
            fprintf(stderr, "tvmr 8bit %d rot %d hdtv %d fbSizeH %u display %u fb same %d frames %u ODD %d\n", r1.tvmr.pixel8Bits,
                    r1.tvmr.fbRotEnable, r1.tvmr.hdtvEnable, r1.tvmr.fbSizeH, (unsigned)vdp->m_state.fbIndex.display,
                    !memcmp(vdp->m_state.mem1.FBRAM[vdp->m_state.fbIndex.display].data(), s->fb, 0x40000), g_frames,
                    (int)vdp->m_state.regs2.TVSTAT.ODD);
        }

        const char *base = strrchr(argv[i], '/');
        base = base ? base + 1 : argv[i];
        char path[1024];
        snprintf(path, sizeof(path), "%s/%.*s.ymir", argv[1],
                 (int)(strrchr(base, '.') ? strrchr(base, '.') - base : (long)strlen(base)), base);
        FILE *f = fopen(path, "wb");
        if (!f) {
            perror(path);
            return 1;
        }
        // Ymir's picture is twice as high in both interlace modes, a field's lines on its rows;
        // single density keeps the field's own lines, as one picture
        const bool dbl = ((s->regs[0] >> 6) & 3) == 3;
        const bool single = ((s->regs[0] >> 6) & 3) == 2;
        struct v2o o = {V2O_MAGIC, g_w, single ? g_h / 2 : g_h, 8};
        fwrite(&o, sizeof(o), 1, f);
        for (uint32 y = 0; y < o.height; y++) {
            const uint32 sy = single ? (y << 1) | static_cast<uint32>(drawnOdd) : y;
            for (uint32 x = 0; x < g_w; x++) {
                // Ymir's pixel has red in its low byte
                const uint32 p = g_pic[sy * g_w + x];
                uint32 q = ((p & 0xFF) << 16) | (p & 0xFF00) | ((p >> 16) & 0xFF);
                if (dbl && (y & 1) != static_cast<uint32>(odd)) {
                    q = 0;
                }
                fwrite(&q, 4, 1, f);
            }
        }
        fclose(f);
        free(s);
    }
    return 0;
}
