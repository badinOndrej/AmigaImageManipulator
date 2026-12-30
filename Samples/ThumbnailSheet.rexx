/* ThumbnailSheet.rexx — Build a 2x2 thumbnail contact sheet in AIM.
 * Opens a new 640x480 canvas, imports 4 bundled sample images as layers,
 * scales and arranges them in a 2x2 grid, and exports to RAM:aim_thumbnail_sheet.png.
 *
 * Usage: RX Samples/ThumbnailSheet.rexx [PORTNAME]
 */
OPTIONS RESULTS
PARSE UPPER ARG portname .
IF portname = '' THEN portname = 'AIM.1'

IF ~SHOW('P', portname) THEN DO
    SAY 'Error: AIM ARexx port' portname 'is not open.'
    EXIT 10
END

ADDRESS VALUE portname

SAY 'Creating 640x480 thumbnail contact sheet...'
NEW 640 480 BLACK
IF RC ~= 0 THEN DO
    SAY 'Error: Could not create new canvas (MDI limit reached?).'
    EXIT 10
END

imgs.1 = 'PROGDIR:Samples/aimSampleImage.jpg'
imgs.2 = 'PROGDIR:Samples/aimAhead.jpg'
imgs.3 = 'PROGDIR:Samples/aimForward.jpg'
imgs.4 = 'PROGDIR:Samples/aimSkyHigh.jpg'

pos_x.1 = 12;  pos_y.1 = 12
pos_x.2 = 328; pos_y.2 = 12
pos_x.3 = 12;  pos_y.3 = 248
pos_x.4 = 328; pos_y.4 = 248

loaded = 0
DO i = 1 TO 4
    'IMPORT "' || imgs.i || '"'
    IF RC = 0 THEN DO
        SCALELAYER 300 220
        'MOVELAYER' pos_x.i pos_y.i
        loaded = loaded + 1
        SAY '  Placed slot' i || ':' imgs.i
    END
    ELSE DO
        SAY '  Warning: could not import' imgs.i
    END
END

EXPORT PNG 'RAM:aim_thumbnail_sheet.png'
IF RC = 0 THEN SAY 'Done (' || loaded || '/4 loaded) -> RAM:aim_thumbnail_sheet.png'
ELSE SAY 'Error: Export failed (RC=' || RC || ')'
EXIT 0
