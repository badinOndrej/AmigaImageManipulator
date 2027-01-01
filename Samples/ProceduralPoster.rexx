/* ProceduralPoster.rexx - Generate a multi-layer retro Amiga synthwave
 * poster completely from scratch via AIM ARexx scripting!
 *
 * Showcases: BATCH ON/OFF, NEW, SETFG/SETBG, GRADIENT, NEWLAYER, CLOUDS,
 *            SETLAYERBLEND, SETLAYEROPACITY, ELLIPSE, SELECTALPHA,
 *            SELECTRECT, CLEARLAYER, POLYGON, LINE, LENSFLARE, TEXT,
 *            DROPSHADOW, VIGNETTE, SETEXPORTOPT, and EXPORT PNG.
 *
 * Usage: RX Samples/ProceduralPoster.rexx [PORTNAME]
 */
OPTIONS RESULTS
PARSE UPPER ARG portname .
IF portname = '' THEN portname = 'AIM.1'

IF ~SHOW('P', portname) THEN DO
    SAY 'Error: AIM ARexx port' portname 'is not open.'
    EXIT 10
END

ADDRESS VALUE portname

SAY 'Generating 480x320 retro Amiga poster via ARexx...'

'BATCH ON'
'NEW 480 320 BLACK'
IF RC ~= 0 THEN DO
    'BATCH OFF'
    SAY 'Error: Could not create new canvas (MDI limit reached?).'
    EXIT 10
END

/* Layer 0: Deep midnight sky gradient */
'RENAMELAYER "Sky Gradient"'
'SETFG #0A0E2A'
'SETBG #3B1254'
'GRADIENT 0 0 0 210 LINEAR FGBG DITHER'

/* Layer 1: Soft nebula clouds blended with SCREEN */
'NEWLAYER "Nebula"'
'SETFG #281048'
'SETBG #D83088'
'CLOUDS 48 4 42 PLASMA'
'SETLAYERBLEND SCREEN'
'SETLAYEROPACITY 65'

/* Layer 2: Retro sliced synthwave sun */
'NEWLAYER "Retro Sun"'
'SETFG #FFE040'
'ELLIPSE 170 48 140 140 FILL'
'SELECTALPHA'
'SETFG #FFE848'
'SETBG #FF2878'
'GRADIENT 240 48 240 188 LINEAR FGBG DITHER'
'SELECTNONE'

/* Cut classic horizontal scanline stripes across lower half of sun */
'SELECTRECT 165 124 150 4'
'SELECTRECT 165 134 150 5 ADD'
'SELECTRECT 165 146 150 6 ADD'
'SELECTRECT 165 160 150 8 ADD'
'SELECTRECT 165 176 150 10 ADD'
'CLEARLAYER'
'SELECTNONE'

/* Layer 3: Silhouette mountain range + horizon floor */
'NEWLAYER "Horizon & Mountains"'
'SETFG #100820'
'RECT 0 198 480 122 FILL'
'SETFG #1A0E38'
'POLYGON 0 200 68 142 135 200 FILL'
'POLYGON 95 200 175 126 248 200 FILL'
'POLYGON 225 200 315 136 400 200 FILL'
'POLYGON 355 200 432 146 480 200 FILL'

/* Neon horizon glow line & perspective grid */
'SETBRUSH 2 255 255 ROUND 20 0'
'SETFG #FF40C0'
'LINE 0 199 479 199'

'SETBRUSH 1 255 255 ROUND 20 0'
'SETFG #38D8FF'
'LINE 0 212 479 212'
'LINE 0 228 479 228'
'LINE 0 248 479 248'
'LINE 0 272 479 272'
'LINE 0 300 479 300'

/* Perspective rays radiating from horizon center (240, 199) */
'LINE 240 199 240 319'
'LINE 212 199 135 319'
'LINE 268 199 345 319'
'LINE 184 199 30 319'
'LINE 296 199 450 319'
'LINE 156 199 0 268'
'LINE 324 199 479 268'

/* Layer 4: Subtle starfield dots & lens flare accent */
'NEWLAYER "Stars & Flare"'
'SETFG #FFFFFF'
'PLOT 42 28'
'PLOT 88 52'
'PLOT 124 22'
'PLOT 356 34'
'PLOT 412 60'
'PLOT 448 26'
'PLOT 30 88'
'PLOT 435 94'
'SETBRUSH 3 160 220 ROUND 25 0'
'DAB 74 36'
'DAB 392 44'
'LENSFLARE 240 199 35 65'
'SETLAYERBLEND SCREEN'
'SETLAYEROPACITY 210'

/* Layer 5: Editable Title + Drop Shadow */
'SETFONT topaz.font 28 CENTER'
'SETFG #FFFFFF'
'TEXT 240 24 "AMIGA IMAGE" 28 CENTER'
'DROPSHADOW 3 3 3.0 210 10 0 30 NEWLAYER'

'SETFG #50F0FF'
'TEXT 240 262 "MANIPULATOR" 20 CENTER'
'DROPSHADOW 2 2 2.5 220 0 10 30 NEWLAYER'

/* Subtle framing vignette on Sky Gradient layer */
'SELECTLAYER 0'
'VIGNETTE 35 65'

'BATCH OFF'

/* Export configured PNG copy to RAM: */
'SETEXPORTOPT PNG_LEVEL BALANCED'
'SETEXPORTOPT PNG_MODE RGBA32'
'EXPORT PNG "RAM:AIM_ProceduralPoster.png"'
IF RC = 0 THEN SAY 'Done! Multi-layer poster open in AIM and exported to RAM:AIM_ProceduralPoster.png'
ELSE SAY 'Poster created in AIM (RAM: PNG export returned RC=' || RC || ')'

EXIT 0
