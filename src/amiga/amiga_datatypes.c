/*
 * amiga_datatypes.c — Safe AmigaOS 3.x datatypes.library picture loader.
 *
 * Follows the strict AmigaOS picture.datatype V43/V44/V45/V47 lifecycle:
 *   1. NewDTObject with DTA_SourceType=DTST_FILE, PMODE_V43, PDTA_Remap=FALSE,
 *      PDTA_UseFriendBitMap=FALSE.
 *   2. Mandatory DTM_PROCLAYOUT before reading BitMapHeader or pixels.
 *   3. Verify PMODE_V43 is actually active (guards against V40/V42 datatypes).
 *   4. Stream row-by-row via PBPAFMT_RGB (universal V43+) or PBPAFMT_RGBA
 *      (V44+ when mskHasAlpha) using a single scanline buffer to conserve RAM.
 */

#include "aim_io.h"

#ifdef __AMIGA__
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/datatypes.h>
#include <intuition/gadgetclass.h>
#include <datatypes/datatypes.h>
#include <datatypes/datatypesclass.h>
#include <datatypes/pictureclass.h>
#include <stdlib.h>
#include <string.h>

extern struct Library *DataTypesBase;

AimPixel *aim_amiga_load_datatype(const char *path, int32_t *out_w, int32_t *out_h) {
    if (!DataTypesBase || !path || !out_w || !out_h) return NULL;

    Object *dto = NewDTObject((APTR)path,
        DTA_SourceType,       DTST_FILE,
        DTA_GroupID,          GID_PICTURE,
        PDTA_DestMode,        PMODE_V43,
        PDTA_Remap,           FALSE,
        PDTA_UseFriendBitMap, FALSE,
        TAG_DONE);
    if (!dto) return NULL;

    /* Mandatory layout pass so picture.datatype & subclass finalize decoding */
    struct gpLayout gpl;
    gpl.MethodID    = DTM_PROCLAYOUT;
    gpl.gpl_GInfo   = NULL;
    gpl.gpl_Initial = 1;
    if (!DoDTMethodA(dto, NULL, NULL, (Msg)&gpl)) {
        DisposeDTObject(dto);
        return NULL;
    }

    struct BitMapHeader *bmhd = NULL;
    ULONG dest_mode = PMODE_V42;
    GetDTAttrs(dto,
        PDTA_BitMapHeader, (ULONG)&bmhd,
        PDTA_DestMode,     (ULONG)&dest_mode,
        TAG_DONE);

    if (!bmhd || dest_mode != PMODE_V43 ||
        bmhd->bmh_Width == 0 || bmhd->bmh_Height == 0 ||
        bmhd->bmh_Width > 4096 || bmhd->bmh_Height > 4096) {
        DisposeDTObject(dto);
        return NULL;
    }

    int32_t w = (int32_t)bmhd->bmh_Width;
    int32_t h = (int32_t)bmhd->bmh_Height;
    AimPixel *pix = (AimPixel *)malloc((size_t)w * (size_t)h * sizeof(AimPixel));
    if (!pix) {
        DisposeDTObject(dto);
        return NULL;
    }

    /* Always use PBPAFMT_RGB (universal across V43/V44/V45/V47 picture.datatype;
     * PBPAFMT_RGBA can crash V43 picture.datatype even when datatypes.library >= 44). */
    uint8_t *row_rgb = (uint8_t *)malloc((size_t)w * 3U);
    if (!row_rgb) {
        free(pix);
        DisposeDTObject(dto);
        return NULL;
    }

    struct pdtBlitPixelArray msg;
    memset(&msg, 0, sizeof(msg));
    msg.MethodID           = PDTM_READPIXELARRAY;
    msg.pbpa_PixelData     = (APTR)row_rgb;
    msg.pbpa_PixelFormat   = PBPAFMT_RGB;
    msg.pbpa_PixelArrayMod = (ULONG)(w * 3);
    msg.pbpa_Left          = 0;
    msg.pbpa_Width         = (ULONG)w;
    msg.pbpa_Height        = 1;

    for (int32_t y = 0; y < h; y++) {
        msg.pbpa_Top = (ULONG)y;
        DoDTMethodA(dto, NULL, NULL, (Msg)&msg);
        AimPixel *dst = pix + (size_t)y * (size_t)w;
        const uint8_t *s = row_rgb;
        for (int32_t x = 0; x < w; x++) {
            dst[x].r = s[0];
            dst[x].g = s[1];
            dst[x].b = s[2];
            dst[x].a = 255;
            s += 3;
        }
    }

    free(row_rgb);
    DisposeDTObject(dto);
    *out_w = w;
    *out_h = h;
    return pix;
}
#endif
