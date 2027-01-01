/* WatermarkBatch.rexx - Batch-stamp a semi-transparent text watermark
 * with drop shadow across all images in a chosen drawer and export
 * configured JPEGs to RAM:AIM_Watermarked/.
 *
 * Falls back to watermarking the active AIM document if no folder is chosen.
 *
 * Usage: RX Samples/WatermarkBatch.rexx [PORTNAME]
 */
OPTIONS RESULTS
PARSE UPPER ARG portname .
IF portname = '' THEN portname = 'AIM.1'

IF ~SHOW('P', portname) THEN DO
    SAY 'Error: AIM ARexx port' portname 'is not open.'
    EXIT 10
END

wm_text = 'Created with AIM'

/* Ask user for a source drawer via standard AmigaOS C:RequestFile */
tmp_dir  = 'T:aim_wm_dir.txt'
tmp_list = 'T:aim_wm_list.txt'
ADDRESS COMMAND 'C:RequestFile DRAWERSONLY TITLE "Select Folder to Watermark" >' || tmp_dir
req_rc = RC

src_dir = ''
IF req_rc = 0 & OPEN('df', tmp_dir, 'R') THEN DO
    src_dir = STRIP(READLN('df'))
    CALL CLOSE('df')
    src_dir = STRIP(src_dir, 'B', '"')
END
ADDRESS COMMAND 'C:Delete QUIET' tmp_dir

IF src_dir = '' THEN DO
    IF req_rc = 5 THEN DO
        SAY 'WatermarkBatch cancelled.'
        EXIT 0
    END
    /* Watermark active document directly */
    ADDRESS VALUE portname
    'GETINFO'
    IF RC ~= 0 THEN DO
        SAY 'No active AIM document.'
        EXIT 5
    END
    PARSE VAR RESULT cur_w cur_h cur_layers cur_name
    SAY 'Watermarking active document (' || cur_w || 'x' || cur_h || ')...'
    CALL StampWatermark cur_w, cur_h, wm_text
    'SETEXPORTOPT JPG_QUALITY 88'
    'SETEXPORTOPT JPG_SUB420 1'
    'EXPORT JPEG "RAM:watermarked_out.jpg"'
    IF RC = 0 THEN SAY 'Done -> RAM:watermarked_out.jpg'
    ELSE SAY 'Export failed (RC=' || RC || ')'
    EXIT 0
END

ADDRESS COMMAND 'C:MakeDir RAM:AIM_Watermarked >NIL:'
ADDRESS COMMAND 'C:List "' || src_dir || '" FILES PAT="#?.(jpg|jpeg|png|tga|bmp|iff|ilbm|tif|tiff|gif|aim)" LFORMAT="%n" >' || tmp_list
IF ~OPEN('lf', tmp_list, 'R') THEN DO
    SAY 'Could not list files in' src_dir
    EXIT 10
END

sep = ''
lastch = RIGHT(src_dir, 1)
IF lastch ~= ':' & lastch ~= '/' THEN sep = '/'

SAY 'Batch watermarking images from' src_dir '-> RAM:AIM_Watermarked/'
ADDRESS VALUE portname
'SETEXPORTOPT JPG_QUALITY 88'
'SETEXPORTOPT JPG_SUB420 1'
'SETEXPORTOPT JPG_GRAYSCALE 0'
'SETEXPORTOPT JPG_MATTE #000000'

count = 0
DO WHILE ~EOF('lf')
    fname = STRIP(READLN('lf'))
    IF fname = '' THEN ITERATE
    inpath = src_dir || sep || fname
    dotp = LASTPOS('.', fname)
    IF dotp > 1 THEN base = LEFT(fname, dotp - 1)
    ELSE base = fname
    outpath = 'RAM:AIM_Watermarked/' || base || '_wm.jpg'

    SAY '  Processing:' fname
    ADDRESS VALUE portname
    'BATCH ON'
    'OPEN "' || inpath || '"'
    IF RC = 0 THEN DO
        'GETINFO'
        PARSE VAR RESULT img_w img_h img_layers img_name
        CALL StampWatermark img_w, img_h, wm_text
        'FLATTEN'
        'EXPORT JPEG "' || outpath || '"'
        IF RC = 0 THEN count = count + 1
        ELSE SAY '    Export failed:' outpath
    END
    ELSE SAY '    Skipped (could not load):' fname
    'BATCH OFF'
END
CALL CLOSE('lf')
ADDRESS COMMAND 'C:Delete QUIET' tmp_list

SAY 'WatermarkBatch finished:' count 'image(s) saved to RAM:AIM_Watermarked/'
EXIT 0

/* ---------- Helper: Stamp Bottom-Right Watermark + Drop Shadow ---------- */

StampWatermark: PROCEDURE EXPOSE portname
    PARSE ARG iw, ih, wtxt
    ADDRESS VALUE portname
    fsz = TRUNC(ih / 20)
    IF fsz < 10 THEN fsz = 10
    IF fsz > 36 THEN fsz = 36
    tx = iw - 12
    ty = ih - fsz - 10
    IF tx < 10 THEN tx = 10
    IF ty < 4  THEN ty = 4
    'SETFG #FFFFFF'
    'TEXT ' || tx || ' ' || ty || ' "' || wtxt || '" ' || fsz || ' RIGHT'
    IF RC = 0 THEN DO
        'SETLAYEROPACITY 170'
        'DROPSHADOW 2 2 2.0 180 0 0 0 NEWLAYER'
    END
RETURN
