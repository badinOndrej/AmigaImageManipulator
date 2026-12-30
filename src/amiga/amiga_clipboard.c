#include "amiga_app.h"
#include <proto/exec.h>
#include <proto/iffparse.h>
#include <libraries/iffparse.h>
#include <devices/clipboard.h>
#include <stdlib.h>
#include <string.h>

/*
 * AmigaOS clipboard.device IFF-ILBM (Unit 0 / PRIMARY_CLIP) interoperability
 * using standard Kickstart iffparse.library V36+ (OpenClipboard / InitIFFasClip /
 * OpenIFF / ParseIFF / CloseIFF).
 *
 * Using iffparse.library guarantees proper clipboard.device EOF termination,
 * CBD_POST handling, CLIPS: disk spooling, and full compatibility with DPaint,
 * PPaint, ImageFX, MultiView, and WinUAE/FS-UAE/Amiberry clipboard sharing.
 */

#define ID_ILBM MAKE_ID('I','L','B','M')
#define ID_BMHD MAKE_ID('B','M','H','D')
#define ID_CMAP MAKE_ID('C','M','A','P')
#define ID_CAMG MAKE_ID('C','A','M','G')
#define ID_BODY MAKE_ID('B','O','D','Y')

struct Library *IFFParseBase = NULL;

static void put_be32_cb(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)(v & 0xFFU);
}

static uint32_t get_be32_cb(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
}

BOOL amiga_clipboard_write_ilbm(const AimPixel *pixels, int32_t w, int32_t h) {
    if (!pixels || w <= 0 || h <= 0) return FALSE;

    size_t len = 0;
    uint8_t *ilbm = aim_ilbm24_encode_mem(pixels, w, h, &len);
    if (!ilbm || len < 48U) { free(ilbm); return FALSE; }

    /* Extract BMHD (20 bytes at offset 20) and BODY (at offset 48) from aim_ilbm24_encode_mem */
    uint32_t body_len = get_be32_cb(ilbm + 44);
    if (48U + (size_t)body_len > len) { free(ilbm); return FALSE; }

    IFFParseBase = OpenLibrary((STRPTR)"iffparse.library", 36);
    if (!IFFParseBase) { free(ilbm); return FALSE; }

    BOOL ok = FALSE;
    struct ClipboardHandle *ch = OpenClipboard(PRIMARY_CLIP);
    if (ch) {
        struct IFFHandle *iff = AllocIFF();
        if (iff) {
            iff->iff_Stream = (ULONG)ch;
            InitIFFasClip(iff);
            if (OpenIFF(iff, IFFF_WRITE) == 0) {
                if (PushChunk(iff, ID_ILBM, ID_FORM, IFFSIZE_UNKNOWN) == 0) {
                    BOOL chunks_ok = TRUE;
                    if (PushChunk(iff, ID_ILBM, ID_BMHD, 20) == 0) {
                        if (WriteChunkBytes(iff, ilbm + 20, 20) != 20) chunks_ok = FALSE;
                        if (PopChunk(iff) != 0) chunks_ok = FALSE;
                    } else {
                        chunks_ok = FALSE;
                    }
                    if (chunks_ok && PushChunk(iff, ID_ILBM, ID_BODY, (LONG)body_len) == 0) {
                        if (WriteChunkBytes(iff, ilbm + 48, (LONG)body_len) != (LONG)body_len) chunks_ok = FALSE;
                        if (PopChunk(iff) != 0) chunks_ok = FALSE;
                    } else {
                        chunks_ok = FALSE;
                    }
                    if (PopChunk(iff) == 0 && chunks_ok) ok = TRUE;
                }
                CloseIFF(iff);
            }
            FreeIFF(iff);
        }
        CloseClipboard(ch);
    }

    CloseLibrary(IFFParseBase);
    IFFParseBase = NULL;
    free(ilbm);
    return ok;
}

AimPixel *amiga_clipboard_read_ilbm(int32_t *out_w, int32_t *out_h) {
    if (!out_w || !out_h) return NULL;

    IFFParseBase = OpenLibrary((STRPTR)"iffparse.library", 36);
    if (!IFFParseBase) return NULL;

    AimPixel *result = NULL;
    struct ClipboardHandle *ch = OpenClipboard(PRIMARY_CLIP);
    if (ch) {
        struct IFFHandle *iff = AllocIFF();
        if (iff) {
            iff->iff_Stream = (ULONG)ch;
            InitIFFasClip(iff);
            if (OpenIFF(iff, IFFF_READ) == 0) {
                if (PropChunk(iff, ID_ILBM, ID_BMHD) == 0 &&
                    PropChunk(iff, ID_ILBM, ID_CMAP) == 0 &&
                    PropChunk(iff, ID_ILBM, ID_CAMG) == 0 &&
                    StopChunk(iff, ID_ILBM, ID_BODY) == 0 &&
                    ParseIFF(iff, IFFPARSE_SCAN) == 0) {

                    struct StoredProperty *sp_bmhd = FindProp(iff, ID_ILBM, ID_BMHD);
                    struct StoredProperty *sp_cmap = FindProp(iff, ID_ILBM, ID_CMAP);
                    struct StoredProperty *sp_camg = FindProp(iff, ID_ILBM, ID_CAMG);
                    struct ContextNode *cn = CurrentChunk(iff);

                    if (sp_bmhd && sp_bmhd->sp_Data && sp_bmhd->sp_Size >= 20 &&
                        cn && cn->cn_ID == ID_BODY &&
                        cn->cn_Size > 0 && cn->cn_Size <= 16L * 1024L * 1024L) {

                        size_t bmhd_sz = (size_t)sp_bmhd->sp_Size;
                        size_t cmap_sz = (sp_cmap && sp_cmap->sp_Data && sp_cmap->sp_Size > 0 && sp_cmap->sp_Size <= 768)
                                         ? (size_t)sp_cmap->sp_Size : 0U;
                        size_t camg_sz = (sp_camg && sp_camg->sp_Data && sp_camg->sp_Size >= 4) ? 4U : 0U;
                        size_t body_sz = (size_t)cn->cn_Size;

                        size_t total = 12U
                                     + 8U + bmhd_sz + (bmhd_sz & 1U)
                                     + (cmap_sz ? (8U + cmap_sz + (cmap_sz & 1U)) : 0U)
                                     + (camg_sz ? (8U + camg_sz) : 0U)
                                     + 8U + body_sz + (body_sz & 1U);

                        uint8_t *buf = (uint8_t *)calloc(1, total);
                        if (buf) {
                            size_t wp = 0;
                            memcpy(buf + wp, "FORM", 4);
                            put_be32_cb(buf + wp + 4, (uint32_t)(total - 8U));
                            memcpy(buf + wp + 8, "ILBM", 4);
                            wp += 12U;

                            memcpy(buf + wp, "BMHD", 4);
                            put_be32_cb(buf + wp + 4, (uint32_t)bmhd_sz);
                            memcpy(buf + wp + 8, sp_bmhd->sp_Data, bmhd_sz);
                            wp += 8U + bmhd_sz + (bmhd_sz & 1U);

                            if (cmap_sz > 0) {
                                memcpy(buf + wp, "CMAP", 4);
                                put_be32_cb(buf + wp + 4, (uint32_t)cmap_sz);
                                memcpy(buf + wp + 8, sp_cmap->sp_Data, cmap_sz);
                                wp += 8U + cmap_sz + (cmap_sz & 1U);
                            }
                            if (camg_sz > 0) {
                                memcpy(buf + wp, "CAMG", 4);
                                put_be32_cb(buf + wp + 4, 4U);
                                memcpy(buf + wp + 8, sp_camg->sp_Data, 4U);
                                wp += 12U;
                            }

                            memcpy(buf + wp, "BODY", 4);
                            put_be32_cb(buf + wp + 4, (uint32_t)body_sz);
                            LONG got = ReadChunkBytes(iff, buf + wp + 8, (LONG)body_sz);
                            if (got == (LONG)body_sz) {
                                result = aim_ilbm_decode_mem(buf, total, out_w, out_h);
                            }
                            free(buf);
                        }
                    }
                }
                CloseIFF(iff);
            }
            FreeIFF(iff);
        }
        CloseClipboard(ch);
    }

    CloseLibrary(IFFParseBase);
    IFFParseBase = NULL;
    return result;
}
