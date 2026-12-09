// Part of Yabanjin's checks. SPDX-License-Identifier: GPL-2.0-or-later
// The VDP1 check's reference: Ymir's VDP1 (libymir-core, GPL-3.0, linked from a Ymir
// build by build.sh ref; its software renderer on the caller's thread). Nothing of Ymir is copied here.
//
// ymir OUTDIR STATE...   OUTDIR/<name>.ymir per state (state.h's v1o)
//
// A state's registers and VRAM are written through the bus as the CPU would, the draw
// framebuffer set in place, and the list run command by command from its start until its end
// (or until Ymir gives it up as endless).
#include <memory>
#include <ymir/hw/vdp/vdp.hpp>
#include <ymir/sys/bus.hpp>
#include <ymir/core/scheduler.hpp>
#include <ymir/core/configuration.hpp>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "state.h"

using namespace ymir;

unsigned g_wbDiagFrame;   // the local Ymir's diagnostics read these two
void WbPCs(unsigned *mpc, unsigned *mpr, unsigned *spc) { *mpc = *mpr = *spc = 0; }

namespace {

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
        auto *s = static_cast<struct v1s *>(Slurp(argv[i], &n));
        if (n < sizeof(*s) || s->magic != V1S_MAGIC) {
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
        vdp->MapCallbacks({nullptr, [](bool, bool, void *) {}}, {nullptr, [](bool, void *) {}},
                          {nullptr, [](void *) {}}, {nullptr, [](void *) {}}, {nullptr, [](void *) {}});
        auto bus = std::make_unique<sys::SH2Bus>();
        vdp->MapMemory(*bus);
        vdp->SetSoftwareRenderCallback({nullptr, [](uint32 *, uint32, uint32, void *) {}});

        bus->Write<uint16>(0x5D00000, s->tvmr);
        bus->Write<uint16>(0x5D00002, s->fbcr);
        bus->Write<uint16>(0x5D00006, s->ewdr);
        bus->Write<uint16>(0x5D00008, s->ewlr);
        bus->Write<uint16>(0x5D0000A, s->ewrr);
        for (uint32 a = 0; a < 0x80000; a += 2) {
            bus->Write<uint16>(0x5C00000 + a, (s->vram[a] << 8) | s->vram[a + 1]);
        }
        memcpy(vdp->m_state.mem1.FBRAM[vdp->m_state.fbIndex.draw].data(), s->fb, 0x40000);

        {
            auto &ctx = vdp->m_state.state1;
            ctx.localCoordX = s->localx;
            ctx.localCoordY = s->localy;
            ctx.sysClipH = s->sysclipx;
            ctx.sysClipV = s->sysclipy;
            ctx.userClipX0 = s->uclipx0;
            ctx.userClipY0 = s->uclipy0;
            ctx.userClipX1 = s->uclipx1;
            ctx.userClipY1 = s->uclipy1;
        }
        vdp->m_skipEmptyVDP1Table = false;
        vdp->VDP1BeginFrame();
        for (uint32 k = 0; k < 200000 && vdp->m_VDP1CtlState.drawing && !vdp->m_VDP1CtlState.inInfiniteLoop; k++) {
            vdp->VDP1ProcessCommand();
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
        auto *o = static_cast<struct v1o *>(calloc(1, sizeof(struct v1o)));
        o->magic = V1O_MAGIC;
        o->edsr = vdp->m_state.regs1.currFrameEnded ? 2 : 0;
        o->copr = static_cast<uint16>(vdp->m_state.regs1.currCommandAddress >> 3);
        memcpy(o->fb, vdp->m_state.mem1.FBRAM[vdp->m_state.fbIndex.draw].data(), 0x40000);
        fwrite(o, sizeof(*o), 1, f);
        fclose(f);
        free(o);
        free(s);
    }
    return 0;
}
