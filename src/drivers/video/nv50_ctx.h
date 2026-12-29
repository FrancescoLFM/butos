#ifndef DRIVERS_VIDEO_NV50_CTX_H
#define DRIVERS_VIDEO_NV50_CTX_H

#include <include/def.h>

/* Contexts of the graphics engine of NVIDIA cards, see nv50_ctx.c */

#define NV50_CTX_PROGRAM_MAX    512

struct nv50_ctx_card {
    uint32_t chipset;               /* 0x84 to 0xAF */
    uint32_t units;                 /* register 0x1540: the parts of the engine there are */
    int gddr5;                      /* the kind of its memory */
};

/* Being generated: the same walk writes the program or the values */
struct nv50_ctx {
    const struct nv50_ctx_card *device;
    enum {
        NV50_CTX_PROG,
        NV50_CTX_VALS
    } mode;
    uint32_t *ucode;
    void (*write)(uint32_t offset, uint32_t value);

    uint32_t ctxprog_max;
    uint32_t ctxprog_len;
    uint32_t ctxprog_reg;
    int ctxprog_label[32];
    uint32_t ctxvals_pos;
    uint32_t ctxvals_base;
};

/* Writes the program, returns its length (-1 if it is longer than max) and the size in bytes of a context */
int nv50_ctx_program(const struct nv50_ctx_card *card, uint32_t *program, uint32_t max, uint32_t *size);
/* The values of a new context that aren't zero, by offset in it */
void nv50_ctx_values(const struct nv50_ctx_card *card, void (*write)(uint32_t offset, uint32_t value));

#endif
