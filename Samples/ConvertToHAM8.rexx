/* ConvertToHAM8.rexx — Export active AIM document to classic AGA HAM8,
 * 256-color Indexed IFF-ILBM, and PNG in RAM:.
 *
 * Usage: RX Samples/ConvertToHAM8.rexx [PORTNAME]
 */
OPTIONS RESULTS
PARSE UPPER ARG portname .
IF portname = '' THEN portname = 'AIM.1'

IF ~SHOW('P', portname) THEN DO
    SAY 'Error: AIM ARexx port' portname 'is not open.'
    EXIT 10
END

ADDRESS VALUE portname

GETINFO
IF RC ~= 0 THEN DO
    SAY 'Error: No active AIM document.'
    EXIT 5
END
PARSE VAR RESULT cur_w cur_h cur_layers cur_name
IF ~DATATYPE(cur_w, 'W') | cur_w <= 0 THEN DO
    SAY 'Error: Active document has invalid dimensions.'
    EXIT 5
END

SAY 'Converting active document (' || cur_w || 'x' || cur_h || ')...'

EXPORT HAM8 'RAM:aim_export_ham8.iff'
IF RC = 0 THEN SAY '  Saved RAM:aim_export_ham8.iff (AGA HAM8)'
ELSE SAY '  Failed HAM8 export (RC=' || RC || ')'

EXPORT INDEXED 'RAM:aim_export_256c.iff'
IF RC = 0 THEN SAY '  Saved RAM:aim_export_256c.iff (256-color Indexed ILBM)'
ELSE SAY '  Failed Indexed ILBM export (RC=' || RC || ')'

EXPORT PNG 'RAM:aim_export_copy.png'
IF RC = 0 THEN SAY '  Saved RAM:aim_export_copy.png (PNG)'
ELSE SAY '  Failed PNG export (RC=' || RC || ')'

SAY 'ConvertToHAM8 complete.'
EXIT 0
