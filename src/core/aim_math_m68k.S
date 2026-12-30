/*
 * aim_math_m68k.S — Hand-tuned pure Motorola 68020/030/040/060 integer
 * assembly hot loops for AIM (Amiga Image Manipulator).
 *
 * ZERO FPU instructions: safe on stock 68020/68030 machines without FPU.
 * Big-endian AimPixel memory layout: [R, G, B, A] = 0xRRGGBBAA in a 32-bit reg.
 *
 * Exported C-callable functions (m68k-amigaos-gcc cdecl ABI):
 *   void aim_m68k_blend_normal_255_row(AimPixel *dst, const AimPixel *src, int32_t count);
 *   void aim_m68k_checker_row(AimPixel *dst, const AimPixel *src, int32_t count, int32_t x0, int32_t y);
 *   void aim_m68k_blend_multiply_row(AimPixel *dst, const AimPixel *src, int32_t count, uint32_t opacity);
 */

        .text
        .even

        .globl  _aim_m68k_blend_normal_255_row
        .globl  _aim_m68k_blend_normal_op_row
        .globl  _aim_m68k_stamp_dab_row
        .globl  _aim_m68k_checker_row
        .globl  _aim_m68k_blend_multiply_row
        .globl  _aim_m68k_pack_argb32_row
        .globl  _aim_m68k_pack_bgra32_row
        .globl  _aim_m68k_pack_rgb16_row
        .globl  _aim_m68k_pack_rgb16pc_row

/* ============================================================================
 * void aim_m68k_blend_normal_255_row(AimPixel *dst, const AimPixel *src, int32_t count)
 *   4(sp)  = dst
 *   8(sp)  = src
 *   12(sp) = count
 *
 * Bit-exact (0-LSB) match with C int_blend_row(dst, src, NULL, count, NORMAL, 255).
 * ============================================================================ */
_aim_m68k_blend_normal_255_row:
        move.l  12(%sp), %d0
        ble.w   .bn_ret
        movem.l %d2-%d7/%a2, -(%sp)     /* 7 regs = 28 bytes pushed */
        move.l  28+4(%sp), %a0          /* a0 = dst */
        move.l  28+8(%sp), %a1          /* a1 = src */
        move.l  28+12(%sp), %d7         /* d7 = count */
        subq.l  #1, %d7                 /* count - 1 for dbf */
        move.l  #255, %a2               /* a2 = constant 255 */

.bn_loop:
        move.l  (%a1)+, %d0             /* d0 = 0xRRGGBBAA (src) */
        tst.b   %d0                     /* src.a == 0? */
        beq.w   .bn_skip
        cmp.b   #-1, %d0                /* src.a == 255? */
        beq.w   .bn_copy

        move.l  (%a0), %d1              /* d1 = 0xRRGGBBAA (dst) */
        tst.b   %d1                     /* dst.a == 0? */
        beq.w   .bn_copy

        moveq   #0, %d2
        move.b  %d0, %d2                /* d2 = sa (1..254) */
        move.l  %a2, %d3
        sub.w   %d2, %d3                /* d3 = inv_sa = 255 - sa */

        cmp.b   #-1, %d1                /* dst.a == 255? (fast opaque-bg case) */
        bne.w   .bn_semi_dst

        /* --- Opaque destination (da == 255): blend R, G, B in registers --- */
        /* Pack result into d6: R<<24 | G<<16 | B<<8 | 0xFF */
        /* Blue: bytes [15:8] */
        lsr.l   #8, %d0                 /* d0 = 0x00RRGGBB */
        lsr.l   #8, %d1                 /* d1 = 0x00RRGGBB */

        moveq   #0, %d4
        move.b  %d0, %d4                /* sr_b */
        mulu.w  %d2, %d4                /* sb * sa */
        moveq   #0, %d5
        move.b  %d1, %d5                /* db */
        mulu.w  %d3, %d5                /* db * inv_sa */
        add.w   %d5, %d4
        addq.w  #1, %d4
        move.w  %d4, %d5
        lsr.w   #8, %d5
        add.w   %d5, %d4
        lsr.w   #8, %d4                 /* d4.b = out_b */
        lsl.w   #8, %d4
        move.b  #-1, %d4                /* d4.w = 0xBBFF */

        /* Green */
        lsr.l   #8, %d0                 /* d0 = 0x0000RRGG */
        lsr.l   #8, %d1                 /* d1 = 0x0000RRGG */
        moveq   #0, %d5
        move.b  %d0, %d5                /* sg */
        mulu.w  %d2, %d5
        moveq   #0, %d6
        move.b  %d1, %d6                /* dg */
        mulu.w  %d3, %d6
        add.w   %d6, %d5
        addq.w  #1, %d5
        move.w  %d5, %d6
        lsr.w   #8, %d6
        add.w   %d6, %d5
        lsr.w   #8, %d5                 /* d5.b = out_g */

        /* Red */
        lsr.w   #8, %d0                 /* d0.b = sr */
        lsr.w   #8, %d1                 /* d1.b = dr */
        mulu.w  %d2, %d0
        mulu.w  %d3, %d1
        add.w   %d1, %d0
        addq.w  #1, %d0
        move.w  %d0, %d1
        lsr.w   #8, %d1
        add.w   %d1, %d0
        and.w   #0xFF00, %d0            /* d0.w = 0xRR00 */
        or.b    %d5, %d0                /* d0.w = 0xRRGG */
        swap    %d0
        move.w  %d4, %d0                /* d0 = 0xRRGGBBFF */
        move.l  %d0, (%a0)+
        dbf     %d7, .bn_loop
        sub.l   #0x10000, %d7
        bpl.w   .bn_loop
        movem.l (%sp)+, %d2-%d7/%a2
        rts

.bn_copy:
        move.l  %d0, (%a0)+
        dbf     %d7, .bn_loop
        sub.l   #0x10000, %d7
        bpl.w   .bn_loop
        movem.l (%sp)+, %d2-%d7/%a2
        rts

.bn_skip:
        addq.l  #4, %a0
        dbf     %d7, .bn_loop
        sub.l   #0x10000, %d7
        bpl.w   .bn_loop
        movem.l (%sp)+, %d2-%d7/%a2
        rts

        /* --- Semi-transparent destination (1 <= da <= 254, 1 <= sa <= 254) --- */
        /* Zero-division 16-bit reciprocal LUT path (Module 8.2): replaces 3x divu.w! */
.bn_semi_dst:
        /* wd = div255(da * inv_sa); out_a = sa + wd */
        moveq   #0, %d4
        move.b  %d1, %d4                /* d4 = da */
        mulu.w  %d3, %d4                /* da * inv_sa */
        addq.w  #1, %d4
        move.w  %d4, %d5
        lsr.w   #8, %d5
        add.w   %d5, %d4
        lsr.w   #8, %d4                 /* d4.w = wd */
        move.w  %d2, %d3
        add.w   %d4, %d3                /* d3.w = out_a (1..255) */
        beq.s   .bn_skip

        move.l  %d7, -(%sp)             /* Spill loop counter only on rare semi-dst */
        cmp.w   #1, %d3
        beq.w   .bn_semi_a1             /* out_a == 1 -> sa==1, wd==0 -> direct copy */

        lea     _aim_recip16_lut, %a2
        move.w  0(%a2, %d3.w*2), %d7    /* d7.w = rec = aim_recip16_lut[out_a] */
        move.l  #255, %a2               /* restore a2 = 255 */

        /* Blue */
        lsr.l   #8, %d0
        lsr.l   #8, %d1
        moveq   #0, %d5
        move.b  %d0, %d5
        mulu.w  %d2, %d5                /* sb * sa */
        moveq   #0, %d6
        move.b  %d1, %d6
        mulu.w  %d4, %d6                /* db * wd */
        add.w   %d6, %d5                /* d5.w = num (0..65025) */
        mulu.w  %d7, %d5                /* d5.l = num * rec */
        add.l   #32768, %d5
        swap    %d5                     /* d5.w = out_b (0..255) */
        lsl.w   #8, %d5
        cmp.w   #255, %d3
        ble.s   .bn_oa_ok
        move.b  #-1, %d5
        bra.s   .bn_oa_done
.bn_oa_ok:
        move.b  %d3, %d5                /* d5.w = 0xBBAA */
.bn_oa_done:
        move.w  %d5, -(%sp)             /* save 0xBBAA on stack */

        /* Green */
        lsr.l   #8, %d0
        lsr.l   #8, %d1
        moveq   #0, %d5
        move.b  %d0, %d5
        mulu.w  %d2, %d5
        moveq   #0, %d6
        move.b  %d1, %d6
        mulu.w  %d4, %d6
        add.w   %d6, %d5
        mulu.w  %d7, %d5
        add.l   #32768, %d5
        swap    %d5                     /* d5.b = out_g */

        /* Red */
        lsr.w   #8, %d0
        lsr.w   #8, %d1
        mulu.w  %d2, %d0
        mulu.w  %d4, %d1
        add.w   %d1, %d0
        mulu.w  %d7, %d0
        add.l   #32768, %d0
        swap    %d0                     /* d0.b = out_r */
        lsl.w   #8, %d0
        or.b    %d5, %d0                /* d0.w = 0xRRGG */
        swap    %d0
        move.w  (%sp)+, %d0             /* d0 = 0xRRGGBBAA */
        move.l  %d0, (%a0)+

        move.l  (%sp)+, %d7             /* restore loop counter */
        dbf     %d7, .bn_loop
        sub.l   #0x10000, %d7
        bpl.w   .bn_loop
        movem.l (%sp)+, %d2-%d7/%a2
        rts

.bn_semi_a1:
        move.l  %d0, (%a0)+
        move.l  (%sp)+, %d7
        dbf     %d7, .bn_loop
        sub.l   #0x10000, %d7
        bpl.w   .bn_loop
        movem.l (%sp)+, %d2-%d7/%a2
.bn_ret:
        rts


/* ============================================================================
 * void aim_m68k_checker_row(AimPixel *dst, const AimPixel *src, int32_t count,
 *                           int32_t x0, int32_t y)
 *   4(sp)  = dst
 *   8(sp)  = src
 *   12(sp) = count
 *   16(sp) = x0
 *   20(sp) = y
 *
 * Bit-exact (0-LSB) match with C int_composite_checker_row.
 * ============================================================================ */
_aim_m68k_checker_row:
        move.l  12(%sp), %d0
        ble.w   .ck_ret
        movem.l %d2-%d7/%a2-%a3, -(%sp) /* 8 regs = 32 bytes pushed */
        move.l  32+4(%sp), %a0          /* a0 = dst */
        move.l  32+8(%sp), %a1          /* a1 = src */
        move.l  32+12(%sp), %d7         /* d7 = count */
        move.l  32+16(%sp), %d6         /* d6 = x = x0 */
        move.l  32+20(%sp), %d0         /* d0 = y */
        and.l   #8, %d0
        move.l  %d0, %a2                /* a2 = y & 8 */
        move.l  #0xE4E4E4FF, %a3        /* a3 = light checker RGBA (228) */
        subq.l  #1, %d7

.ck_loop:
        move.l  (%a1)+, %d0             /* d0 = 0xRRGGBBAA */
        cmp.b   #-1, %d0                /* alpha == 255? (95% case!) */
        beq.w   .ck_opaque
        tst.b   %d0                     /* alpha == 0? */
        beq.w   .ck_trans

        /* Semi-transparent over checker gray (228=0xE4 or 184=0xB8) */
        move.l  %d6, %d1
        and.l   #8, %d1
        cmp.l   %a2, %d1
        beq.s   .ck_semi_light
        move.w  #0xB8, %d4              /* bg = 184 */
        bra.s   .ck_semi_go
.ck_semi_light:
        move.w  #0xE4, %d4              /* bg = 228 */
.ck_semi_go:
        moveq   #0, %d2
        move.b  %d0, %d2                /* d2 = a (1..254) */
        move.w  #255, %d3
        sub.w   %d2, %d3                /* d3 = inv = 255 - a */
        mulu.w  %d3, %d4                /* d4.l = bg * inv (shared for R,G,B!) */

        /* Blue */
        lsr.l   #8, %d0                 /* 0x00RRGGBB */
        moveq   #0, %d5
        move.b  %d0, %d5
        mulu.w  %d2, %d5
        add.w   %d4, %d5
        addq.w  #1, %d5
        move.w  %d5, %d1
        lsr.w   #8, %d1
        add.w   %d1, %d5
        lsr.w   #8, %d5
        lsl.w   #8, %d5
        move.b  #-1, %d5                /* d5.w = 0xBBFF */

        /* Green */
        lsr.l   #8, %d0                 /* 0x0000RRGG */
        moveq   #0, %d3
        move.b  %d0, %d3
        mulu.w  %d2, %d3
        add.w   %d4, %d3
        addq.w  #1, %d3
        move.w  %d3, %d1
        lsr.w   #8, %d1
        add.w   %d1, %d3
        lsr.w   #8, %d3                 /* d3.b = out_g */

        /* Red */
        lsr.w   #8, %d0                 /* d0.b = sr */
        mulu.w  %d2, %d0
        add.w   %d4, %d0
        addq.w  #1, %d0
        move.w  %d0, %d1
        lsr.w   #8, %d1
        add.w   %d1, %d0
        and.w   #0xFF00, %d0            /* d0.w = 0xRR00 */
        or.b    %d3, %d0                /* d0.w = 0xRRGG */
        swap    %d0
        move.w  %d5, %d0                /* d0 = 0xRRGGBBFF */
        move.l  %d0, (%a0)+
        addq.l  #1, %d6
        dbf     %d7, .ck_loop
        sub.l   #0x10000, %d7
        bpl.w   .ck_loop
        movem.l (%sp)+, %d2-%d7/%a2-%a3
        rts

.ck_opaque:
        move.l  %d0, (%a0)+
        addq.l  #1, %d6
        dbf     %d7, .ck_loop
        sub.l   #0x10000, %d7
        bpl.w   .ck_loop
        movem.l (%sp)+, %d2-%d7/%a2-%a3
        rts

.ck_trans:
        move.l  %d6, %d1
        and.l   #8, %d1
        cmp.l   %a2, %d1
        beq.s   .ck_t_light
        move.l  #0xB8B8B8FF, (%a0)+
        addq.l  #1, %d6
        dbf     %d7, .ck_loop
        sub.l   #0x10000, %d7
        bpl.w   .ck_loop
        movem.l (%sp)+, %d2-%d7/%a2-%a3
        rts
.ck_t_light:
        move.l  %a3, (%a0)+
        addq.l  #1, %d6
        dbf     %d7, .ck_loop
        sub.l   #0x10000, %d7
        bpl.w   .ck_loop
        movem.l (%sp)+, %d2-%d7/%a2-%a3
.ck_ret:
        rts


/* ============================================================================
 * void aim_m68k_blend_multiply_row(AimPixel *dst, const AimPixel *src,
 *                                  int32_t count, uint32_t opacity)
 *   4(sp)  = dst
 *   8(sp)  = src
 *   12(sp) = count
 *   16(sp) = opacity (1..255)
 *
 * Fast 68020 register loop for unmasked Multiply (shadows/shading).
 * Bit-exact (0-LSB) match with C int_blend_row(..., MULTIPLY, opacity).
 * ============================================================================ */
_aim_m68k_blend_multiply_row:
        move.l  12(%sp), %d0
        ble.w   .bm_ret
        move.l  16(%sp), %d1
        beq.w   .bm_ret
        movem.l %d2-%d7/%a2-%a3, -(%sp) /* 8 regs = 32 bytes pushed */
        move.l  32+4(%sp), %a0          /* a0 = dst */
        move.l  32+8(%sp), %a1          /* a1 = src */
        move.l  32+12(%sp), %d7         /* d7 = count */
        move.l  32+16(%sp), %a2         /* a2 = opacity (1..255) */
        subq.l  #1, %d7

.bm_loop:
        move.l  (%a1)+, %d0             /* d0 = src 0xRRGGBBAA */
        moveq   #0, %d2
        move.b  %d0, %d2                /* d2 = sa */
        beq.w   .bm_skip

        move.l  %a2, %d3                /* opacity */
        cmp.w   #255, %d3
        beq.s   .bm_sa_ready
        mulu.w  %d3, %d2
        addq.w  #1, %d2
        move.w  %d2, %d3
        lsr.w   #8, %d3
        add.w   %d3, %d2
        lsr.w   #8, %d2                 /* sa = div255(sa * opacity) */
        beq.w   .bm_skip

.bm_sa_ready:
        move.l  (%a0), %d1              /* d1 = dst 0xRRGGBBAA */
        tst.b   %d1                     /* da == 0? */
        bne.s   .bm_has_dst
        /* dst.a == 0 -> write src rgb with effective sa */
        move.b  %d2, %d0
        move.l  %d0, (%a0)+
        dbf     %d7, .bm_loop
        sub.l   #0x10000, %d7
        bpl.s   .bm_loop
        movem.l (%sp)+, %d2-%d7/%a2-%a3
        rts

.bm_has_dst:
        cmp.b   #-1, %d1                /* da == 255? (fast opaque-bg case) */
        bne.w   .bm_semi_dst

        /* Opaque dst (da == 255): br = div255(dr * sr), then lerp by sa if sa < 255 */
        move.w  #255, %d3
        sub.w   %d2, %d3                /* d3 = inv_sa = 255 - sa */

        /* Blue */
        lsr.l   #8, %d0
        lsr.l   #8, %d1
        moveq   #0, %d4
        move.b  %d0, %d4                /* sb */
        moveq   #0, %d5
        move.b  %d1, %d5                /* db */
        mulu.w  %d5, %d4                /* db * sb */
        addq.w  #1, %d4
        move.w  %d4, %d6
        lsr.w   #8, %d6
        add.w   %d6, %d4
        lsr.w   #8, %d4                 /* d4.w = bb */
        tst.w   %d3                     /* inv_sa == 0 (sa == 255)? */
        beq.s   .bm_b_done
        mulu.w  %d2, %d4                /* bb * sa */
        mulu.w  %d3, %d5                /* db * inv_sa */
        add.w   %d5, %d4
        addq.w  #1, %d4
        move.w  %d4, %d6
        lsr.w   #8, %d6
        add.w   %d6, %d4
        lsr.w   #8, %d4
.bm_b_done:
        lsl.w   #8, %d4
        move.b  #-1, %d4                /* d4.w = 0xBBFF */
        move.l  %d4, %a3                /* save 0xBBFF in a3 */

        /* Green */
        lsr.l   #8, %d0
        lsr.l   #8, %d1
        moveq   #0, %d4
        move.b  %d0, %d4                /* sg */
        moveq   #0, %d5
        move.b  %d1, %d5                /* dg */
        mulu.w  %d5, %d4
        addq.w  #1, %d4
        move.w  %d4, %d6
        lsr.w   #8, %d6
        add.w   %d6, %d4
        lsr.w   #8, %d4                 /* d4.w = bg */
        tst.w   %d3
        beq.s   .bm_g_done
        mulu.w  %d2, %d4
        mulu.w  %d3, %d5
        add.w   %d5, %d4
        addq.w  #1, %d4
        move.w  %d4, %d6
        lsr.w   #8, %d6
        add.w   %d6, %d4
        lsr.w   #8, %d4
.bm_g_done:
        move.w  %d4, %d6                /* d6.b = out_g */

        /* Red */
        lsr.w   #8, %d0                 /* sr */
        lsr.w   #8, %d1                 /* dr */
        move.w  %d1, %d5                /* save dr */
        mulu.w  %d1, %d0                /* dr * sr */
        addq.w  #1, %d0
        move.w  %d0, %d4
        lsr.w   #8, %d4
        add.w   %d4, %d0
        lsr.w   #8, %d0                 /* d0.w = br */
        tst.w   %d3
        beq.s   .bm_r_done
        mulu.w  %d2, %d0
        mulu.w  %d3, %d5
        add.w   %d5, %d0
        addq.w  #1, %d0
        move.w  %d0, %d4
        lsr.w   #8, %d4
        add.w   %d4, %d0
        lsr.w   #8, %d0
.bm_r_done:
        lsl.w   #8, %d0
        or.b    %d6, %d0                /* d0.w = 0xRRGG */
        swap    %d0
        move.w  %a3, %d0                /* d0 = 0xRRGGBBFF */
        move.l  %d0, (%a0)+
        dbf     %d7, .bm_loop
        sub.l   #0x10000, %d7
        bpl.w   .bm_loop
        movem.l (%sp)+, %d2-%d7/%a2-%a3
        rts

.bm_skip:
        addq.l  #4, %a0
        dbf     %d7, .bm_loop
        sub.l   #0x10000, %d7
        bpl.w   .bm_loop
        movem.l (%sp)+, %d2-%d7/%a2-%a3
        rts

        /* Semi-transparent dst (1 <= da <= 254): call C helper for exact Porter-Duff */
.bm_semi_dst:
        /* C prototype: void aim_c_blend_multiply_pixel(AimPixel *dst, uint32_t src_rgba, uint32_t eff_sa) */
        movem.l %a0-%a1, -(%sp)
        move.l  %d2, -(%sp)             /* eff_sa */
        move.l  %d0, -(%sp)             /* src_rgba */
        move.l  %a0, -(%sp)             /* dst ptr */
        jsr     _aim_c_blend_multiply_pixel
        lea     12(%sp), %sp
        movem.l (%sp)+, %a0-%a1
        addq.l  #4, %a0
        dbf     %d7, .bm_loop
        sub.l   #0x10000, %d7
        bpl.w   .bm_loop
        movem.l (%sp)+, %d2-%d7/%a2-%a3
.bm_ret:
        rts


/* ============================================================================
 * Screen-Native RTG Row Packers (Module 8.1)
 *   void aim_m68k_pack_argb32_row(uint8_t *dst, const AimPixel *src, int32_t count)
 *   void aim_m68k_pack_bgra32_row(uint8_t *dst, const AimPixel *src, int32_t count)
 *   void aim_m68k_pack_rgb16_row(uint8_t *dst, const AimPixel *src, int32_t count)
 *   void aim_m68k_pack_rgb16pc_row(uint8_t *dst, const AimPixel *src, int32_t count)
 *
 * Pure 68020+ integer registers, zero FPU opcodes, 0-LSB bit-exact with C.
 * ============================================================================ */

_aim_m68k_pack_argb32_row:
        move.l  12(%sp), %d1
        ble.s   .pa_ret
        move.l  4(%sp), %a0             /* dst */
        move.l  8(%sp), %a1             /* src */
        subq.l  #1, %d1
.pa_loop:
        move.l  (%a1)+, %d0             /* 0xRRGGBBAA */
        ror.l   #8, %d0                 /* 0xAARRGGBB */
        move.l  %d0, (%a0)+
        dbf     %d1, .pa_loop
        sub.l   #0x10000, %d1
        bpl.s   .pa_loop
.pa_ret:
        rts

_aim_m68k_pack_bgra32_row:
        move.l  12(%sp), %d0
        ble.s   .pb_ret
        move.l  %d2, -(%sp)
        move.l  4+4(%sp), %a0           /* dst */
        move.l  4+8(%sp), %a1           /* src */
        move.l  %d0, %d2
        subq.l  #1, %d2
.pb_loop:
        move.l  (%a1)+, %d0             /* 0xRRGGBBAA */
        move.b  %d0, %d1                /* d1.b = AA */
        lsr.l   #8, %d0                 /* 0x00RRGGBB */
        rol.w   #8, %d0                 /* 0x00RRBBGG */
        swap    %d0                     /* 0xBBGG00RR */
        lsl.w   #8, %d0                 /* 0xBBGGRR00 */
        move.b  %d1, %d0                /* 0xBBGGRRAA */
        move.l  %d0, (%a0)+
        dbf     %d2, .pb_loop
        sub.l   #0x10000, %d2
        bpl.s   .pb_loop
        move.l  (%sp)+, %d2
.pb_ret:
        rts

_aim_m68k_pack_rgb16_row:
        move.l  12(%sp), %d0
        ble.s   .p16_ret
        movem.l %d2-%d3, -(%sp)         /* 8 bytes pushed */
        move.l  8+4(%sp), %a0           /* dst */
        move.l  8+8(%sp), %a1           /* src */
        move.l  8+12(%sp), %d3          /* count */
        subq.l  #1, %d3
.p16_loop:
        move.l  (%a1)+, %d0             /* 0xRRGGBBAA */
        lsr.l   #8, %d0                 /* 0x00RRGGBB */
        move.w  %d0, %d1                /* 0xGGBB */
        lsr.w   #3, %d1
        and.w   #0x001F, %d1            /* B5 */
        move.w  %d0, %d2                /* 0xGGBB */
        lsr.w   #5, %d2
        and.w   #0x07E0, %d2            /* G6 << 5 */
        or.w    %d2, %d1
        swap    %d0                     /* 0x00RR */
        lsl.w   #8, %d0
        and.w   #0xF800, %d0            /* R5 << 11 */
        or.w    %d0, %d1                /* RRRRRGGGGGGBBBBB (BE) */
        move.w  %d1, (%a0)+
        dbf     %d3, .p16_loop
        sub.l   #0x10000, %d3
        bpl.s   .p16_loop
        movem.l (%sp)+, %d2-%d3
.p16_ret:
        rts

_aim_m68k_pack_rgb16pc_row:
        move.l  12(%sp), %d0
        ble.s   .p16p_ret
        movem.l %d2-%d3, -(%sp)         /* 8 bytes pushed */
        move.l  8+4(%sp), %a0           /* dst */
        move.l  8+8(%sp), %a1           /* src */
        move.l  8+12(%sp), %d3          /* count */
        subq.l  #1, %d3
.p16p_loop:
        move.l  (%a1)+, %d0             /* 0xRRGGBBAA */
        lsr.l   #8, %d0                 /* 0x00RRGGBB */
        move.w  %d0, %d1                /* 0xGGBB */
        lsr.w   #3, %d1
        and.w   #0x001F, %d1            /* B5 */
        move.w  %d0, %d2                /* 0xGGBB */
        lsr.w   #5, %d2
        and.w   #0x07E0, %d2            /* G6 << 5 */
        or.w    %d2, %d1
        swap    %d0                     /* 0x00RR */
        lsl.w   #8, %d0
        and.w   #0xF800, %d0            /* R5 << 11 */
        or.w    %d0, %d1
        rol.w   #8, %d1                 /* Byte-swap for PC little-endian RGB16PC */
        move.w  %d1, (%a0)+
        dbf     %d3, .p16p_loop
        sub.l   #0x10000, %d3
        bpl.s   .p16p_loop
        movem.l (%sp)+, %d2-%d3
.p16p_ret:
        rts


/* ============================================================================
 * void aim_m68k_blend_normal_op_row(AimPixel *dst, const AimPixel *src,
 *                                   const uint8_t *mask, int32_t count,
 *                                   uint32_t opacity)
 *   4(sp)  = dst
 *   8(sp)  = src
 *   12(sp) = mask (NULL or uint8_t*)
 *   16(sp) = count
 *   20(sp) = opacity (0..255)
 *
 * Pure 68020 zero-division Normal blend with variable opacity & optional mask.
 * ============================================================================ */
_aim_m68k_blend_normal_op_row:
        move.l  16(%sp), %d0
        ble.w   .bno_ret
        move.l  20(%sp), %d1
        beq.w   .bno_ret
        movem.l %d2-%d7/%a2-%a4, -(%sp) /* 9 regs = 36 bytes pushed */
        move.l  36+4(%sp), %a0          /* a0 = dst */
        move.l  36+8(%sp), %a1          /* a1 = src */
        move.l  36+12(%sp), %a3         /* a3 = mask (or NULL) */
        move.l  36+16(%sp), %d7         /* d7 = count */
        move.l  36+20(%sp), %a4         /* a4 = opacity (1..255) */
        move.l  #255, %a2               /* a2 = 255 */
        subq.l  #1, %d7

.bno_loop:
        move.l  (%a1)+, %d0             /* src 0xRRGGBBAA */
        moveq   #0, %d2
        move.b  %d0, %d2                /* d2 = sa */
        move.l  %a3, %d3
        beq.s   .bno_no_mask
        moveq   #0, %d3
        move.b  (%a3)+, %d3             /* m = *mask++ */
        tst.w   %d2
        beq.w   .bno_skip
        tst.w   %d3
        beq.w   .bno_skip
        cmp.w   #255, %d3
        beq.s   .bno_mask_done
        mulu.w  %d3, %d2
        addq.w  #1, %d2
        move.w  %d2, %d3
        lsr.w   #8, %d3
        add.w   %d3, %d2
        lsr.w   #8, %d2
        beq.w   .bno_skip
        bra.s   .bno_mask_done
.bno_no_mask:
        tst.w   %d2
        beq.w   .bno_skip
.bno_mask_done:
        move.l  %a4, %d3                /* opacity */
        cmp.w   #255, %d3
        beq.s   .bno_sa_ok
        mulu.w  %d3, %d2
        addq.w  #1, %d2
        move.w  %d2, %d3
        lsr.w   #8, %d3
        add.w   %d3, %d2
        lsr.w   #8, %d2
        beq.w   .bno_skip
.bno_sa_ok:
        cmp.w   #255, %d2
        beq.w   .bno_copy_opaque

        move.l  (%a0), %d1              /* dst */
        tst.b   %d1                     /* da == 0? */
        beq.w   .bno_copy_sa

        move.l  %a2, %d3
        sub.w   %d2, %d3                /* inv_sa = 255 - sa */
        cmp.b   #-1, %d1                /* da == 255? */
        bne.w   .bno_semi_dst

        /* Opaque destination (da == 255) */
        lsr.l   #8, %d0
        lsr.l   #8, %d1
        moveq   #0, %d4
        move.b  %d0, %d4
        mulu.w  %d2, %d4
        moveq   #0, %d5
        move.b  %d1, %d5
        mulu.w  %d3, %d5
        add.w   %d5, %d4
        addq.w  #1, %d4
        move.w  %d4, %d5
        lsr.w   #8, %d5
        add.w   %d5, %d4
        lsr.w   #8, %d4
        lsl.w   #8, %d4
        move.b  #-1, %d4                /* 0xBBFF */

        lsr.l   #8, %d0
        lsr.l   #8, %d1
        moveq   #0, %d5
        move.b  %d0, %d5
        mulu.w  %d2, %d5
        moveq   #0, %d6
        move.b  %d1, %d6
        mulu.w  %d3, %d6
        add.w   %d6, %d5
        addq.w  #1, %d5
        move.w  %d5, %d6
        lsr.w   #8, %d6
        add.w   %d6, %d5
        lsr.w   #8, %d5                 /* out_g */

        lsr.w   #8, %d0
        lsr.w   #8, %d1
        mulu.w  %d2, %d0
        mulu.w  %d3, %d1
        add.w   %d1, %d0
        addq.w  #1, %d0
        move.w  %d0, %d1
        lsr.w   #8, %d1
        add.w   %d1, %d0
        and.w   #0xFF00, %d0
        or.b    %d5, %d0
        swap    %d0
        move.w  %d4, %d0
        move.l  %d0, (%a0)+
        dbf     %d7, .bno_loop
        sub.l   #0x10000, %d7
        bpl.w   .bno_loop
        movem.l (%sp)+, %d2-%d7/%a2-%a4
        rts

.bno_copy_opaque:
        move.b  #-1, %d0
        move.l  %d0, (%a0)+
        dbf     %d7, .bno_loop
        sub.l   #0x10000, %d7
        bpl.w   .bno_loop
        movem.l (%sp)+, %d2-%d7/%a2-%a4
        rts

.bno_copy_sa:
        move.b  %d2, %d0
        move.l  %d0, (%a0)+
        dbf     %d7, .bno_loop
        sub.l   #0x10000, %d7
        bpl.w   .bno_loop
        movem.l (%sp)+, %d2-%d7/%a2-%a4
        rts

.bno_skip:
        addq.l  #4, %a0
        dbf     %d7, .bno_loop
        sub.l   #0x10000, %d7
        bpl.w   .bno_loop
        movem.l (%sp)+, %d2-%d7/%a2-%a4
        rts

.bno_semi_dst:
        moveq   #0, %d4
        move.b  %d1, %d4                /* da */
        mulu.w  %d3, %d4
        addq.w  #1, %d4
        move.w  %d4, %d5
        lsr.w   #8, %d5
        add.w   %d5, %d4
        lsr.w   #8, %d4                 /* wd */
        move.w  %d2, %d3
        add.w   %d4, %d3                /* out_a */
        beq.s   .bno_skip
        cmp.w   #1, %d3
        beq.s   .bno_copy_sa

        move.l  %d7, -(%sp)
        lea     _aim_recip16_lut, %a2
        move.w  0(%a2, %d3.w*2), %d7
        move.l  #255, %a2

        lsr.l   #8, %d0
        lsr.l   #8, %d1
        moveq   #0, %d5
        move.b  %d0, %d5
        mulu.w  %d2, %d5
        moveq   #0, %d6
        move.b  %d1, %d6
        mulu.w  %d4, %d6
        add.w   %d6, %d5
        mulu.w  %d7, %d5
        add.l   #32768, %d5
        swap    %d5
        lsl.w   #8, %d5
        cmp.w   #255, %d3
        ble.s   .bno_oa_ok
        move.b  #-1, %d5
        bra.s   .bno_oa_done
.bno_oa_ok:
        move.b  %d3, %d5
.bno_oa_done:
        move.w  %d5, -(%sp)

        lsr.l   #8, %d0
        lsr.l   #8, %d1
        moveq   #0, %d5
        move.b  %d0, %d5
        mulu.w  %d2, %d5
        moveq   #0, %d6
        move.b  %d1, %d6
        mulu.w  %d4, %d6
        add.w   %d6, %d5
        mulu.w  %d7, %d5
        add.l   #32768, %d5
        swap    %d5

        lsr.w   #8, %d0
        lsr.w   #8, %d1
        mulu.w  %d2, %d0
        mulu.w  %d4, %d1
        add.w   %d1, %d0
        mulu.w  %d7, %d0
        add.l   #32768, %d0
        swap    %d0
        lsl.w   #8, %d0
        or.b    %d5, %d0
        swap    %d0
        move.w  (%sp)+, %d0
        move.l  %d0, (%a0)+

        move.l  (%sp)+, %d7
        dbf     %d7, .bno_loop
        sub.l   #0x10000, %d7
        bpl.w   .bno_loop
        movem.l (%sp)+, %d2-%d7/%a2-%a4
.bno_ret:
        rts


/* ============================================================================
 * void aim_m68k_stamp_dab_row(AimPixel *dst, const uint8_t *dab,
 *                             int32_t count, uint32_t color_rgba,
 *                             uint32_t eff_op)
 *   4(sp)  = dst
 *   8(sp)  = dab
 *   12(sp) = count
 *   16(sp) = color_rgba (0xRRGGBBFF)
 *   20(sp) = eff_op (1..255)
 *
 * Pure 68020 zero-division brush dab stamper (opaque + recip16 semi-dst).
 * ============================================================================ */
_aim_m68k_stamp_dab_row:
        move.l  12(%sp), %d0
        ble.w   .sd_ret
        move.l  20(%sp), %d1
        beq.w   .sd_ret
        movem.l %d2-%d7/%a2-%a4, -(%sp) /* 9 regs = 36 bytes pushed */
        move.l  36+4(%sp), %a0          /* dst */
        move.l  36+8(%sp), %a1          /* dab */
        move.l  36+12(%sp), %d7         /* count */
        move.l  36+16(%sp), %a3         /* color_rgba */
        move.l  36+20(%sp), %a4         /* eff_op */
        move.l  #255, %a2               /* 255 */
        subq.l  #1, %d7

.sd_loop:
        moveq   #0, %d2
        move.b  (%a1)+, %d2             /* mask_a */
        beq.w   .sd_skip
        move.l  %a4, %d3                /* eff_op */
        cmp.w   #255, %d3
        beq.s   .sd_sa_ok
        mulu.w  %d3, %d2
        addq.w  #1, %d2
        move.w  %d2, %d3
        lsr.w   #8, %d3
        add.w   %d3, %d2
        lsr.w   #8, %d2
        beq.w   .sd_skip
.sd_sa_ok:
        move.l  %a3, %d0                /* color_rgba */
        cmp.w   #255, %d2
        beq.w   .sd_copy_opaque

        move.l  (%a0), %d1              /* dst */
        tst.b   %d1                     /* da == 0? */
        beq.w   .sd_copy_sa

        move.l  %a2, %d3
        sub.w   %d2, %d3                /* inv_sa */
        cmp.b   #-1, %d1                /* da == 255? */
        bne.w   .sd_semi_dst

        /* Opaque destination (da == 255) */
        lsr.l   #8, %d0
        lsr.l   #8, %d1
        moveq   #0, %d4
        move.b  %d0, %d4
        mulu.w  %d2, %d4
        moveq   #0, %d5
        move.b  %d1, %d5
        mulu.w  %d3, %d5
        add.w   %d5, %d4
        addq.w  #1, %d4
        move.w  %d4, %d5
        lsr.w   #8, %d5
        add.w   %d5, %d4
        lsr.w   #8, %d4
        lsl.w   #8, %d4
        move.b  #-1, %d4

        lsr.l   #8, %d0
        lsr.l   #8, %d1
        moveq   #0, %d5
        move.b  %d0, %d5
        mulu.w  %d2, %d5
        moveq   #0, %d6
        move.b  %d1, %d6
        mulu.w  %d3, %d6
        add.w   %d6, %d5
        addq.w  #1, %d5
        move.w  %d5, %d6
        lsr.w   #8, %d6
        add.w   %d6, %d5
        lsr.w   #8, %d5

        lsr.w   #8, %d0
        lsr.w   #8, %d1
        mulu.w  %d2, %d0
        mulu.w  %d3, %d1
        add.w   %d1, %d0
        addq.w  #1, %d0
        move.w  %d0, %d1
        lsr.w   #8, %d1
        add.w   %d1, %d0
        and.w   #0xFF00, %d0
        or.b    %d5, %d0
        swap    %d0
        move.w  %d4, %d0
        move.l  %d0, (%a0)+
        dbf     %d7, .sd_loop
        sub.l   #0x10000, %d7
        bpl.w   .sd_loop
        movem.l (%sp)+, %d2-%d7/%a2-%a4
        rts

.sd_copy_opaque:
        move.b  #-1, %d0
        move.l  %d0, (%a0)+
        dbf     %d7, .sd_loop
        sub.l   #0x10000, %d7
        bpl.w   .sd_loop
        movem.l (%sp)+, %d2-%d7/%a2-%a4
        rts

.sd_copy_sa:
        move.b  %d2, %d0
        move.l  %d0, (%a0)+
        dbf     %d7, .sd_loop
        sub.l   #0x10000, %d7
        bpl.w   .sd_loop
        movem.l (%sp)+, %d2-%d7/%a2-%a4
        rts

.sd_skip:
        addq.l  #4, %a0
        dbf     %d7, .sd_loop
        sub.l   #0x10000, %d7
        bpl.w   .sd_loop
        movem.l (%sp)+, %d2-%d7/%a2-%a4
        rts

.sd_semi_dst:
        moveq   #0, %d4
        move.b  %d1, %d4
        mulu.w  %d3, %d4
        addq.w  #1, %d4
        move.w  %d4, %d5
        lsr.w   #8, %d5
        add.w   %d5, %d4
        lsr.w   #8, %d4                 /* wd */
        move.w  %d2, %d3
        add.w   %d4, %d3                /* out_a */
        beq.s   .sd_skip
        cmp.w   #1, %d3
        beq.s   .sd_copy_sa

        move.l  %d7, -(%sp)
        lea     _aim_recip16_lut, %a2
        move.w  0(%a2, %d3.w*2), %d7
        move.l  #255, %a2

        lsr.l   #8, %d0
        lsr.l   #8, %d1
        moveq   #0, %d5
        move.b  %d0, %d5
        mulu.w  %d2, %d5
        moveq   #0, %d6
        move.b  %d1, %d6
        mulu.w  %d4, %d6
        add.w   %d6, %d5
        mulu.w  %d7, %d5
        add.l   #32768, %d5
        swap    %d5
        lsl.w   #8, %d5
        cmp.w   #255, %d3
        ble.s   .sd_oa_ok
        move.b  #-1, %d5
        bra.s   .sd_oa_done
.sd_oa_ok:
        move.b  %d3, %d5
.sd_oa_done:
        move.w  %d5, -(%sp)

        lsr.l   #8, %d0
        lsr.l   #8, %d1
        moveq   #0, %d5
        move.b  %d0, %d5
        mulu.w  %d2, %d5
        moveq   #0, %d6
        move.b  %d1, %d6
        mulu.w  %d4, %d6
        add.w   %d6, %d5
        mulu.w  %d7, %d5
        add.l   #32768, %d5
        swap    %d5

        lsr.w   #8, %d0
        lsr.w   #8, %d1
        mulu.w  %d2, %d0
        mulu.w  %d4, %d1
        add.w   %d1, %d0
        mulu.w  %d7, %d0
        add.l   #32768, %d0
        swap    %d0
        lsl.w   #8, %d0
        or.b    %d5, %d0
        swap    %d0
        move.w  (%sp)+, %d0
        move.l  %d0, (%a0)+

        move.l  (%sp)+, %d7
        dbf     %d7, .sd_loop
        sub.l   #0x10000, %d7
        bpl.w   .sd_loop
        movem.l (%sp)+, %d2-%d7/%a2-%a4
.sd_ret:
        rts
