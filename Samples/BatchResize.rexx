/* BatchResize.rexx — Batch-resize all images in a chosen drawer to 320x256 PNGs.
 * Prompts for a source folder via AmigaOS RequestFile (falls back to resizing
 * the currently active AIM document if RequestFile is unavailable).
 * Outputs resized images into RAM:AIM_Batch/ (or RAM:resized_out.png).
 *
 * Usage: RX Samples/BatchResize.rexx [PORTNAME]
 */
OPTIONS RESULTS
PARSE UPPER ARG portname .
IF portname = '' THEN portname = 'AIM.1'

IF ~SHOW('P', portname) THEN DO
    SAY 'Error: AIM ARexx port' portname 'is not open.'
    EXIT 10
END

/* Ask user for a source drawer using standard AmigaOS C:RequestFile */
tmp_dir  = 'T:aim_batch_dir.txt'
tmp_list = 'T:aim_batch_list.txt'
ADDRESS COMMAND 'C:RequestFile DRAWERSONLY TITLE "Select Folder to Batch Resize (320x256)" >' || tmp_dir
req_rc = RC

src_dir = ''
IF req_rc = 0 & OPEN('df', tmp_dir, 'R') THEN DO
    src_dir = STRIP(READLN('df'))
    CALL CLOSE('df')
    src_dir = STRIP(src_dir, 'B', '"')
END
ADDRESS COMMAND 'C:Delete QUIET' tmp_dir

IF src_dir = '' THEN DO
    /* Cancelled or RequestFile not present: resize active document if req_rc > 5 */
    IF req_rc = 5 THEN DO
        SAY 'BatchResize cancelled.'
        EXIT 0
    END
    ADDRESS VALUE portname
    GETINFO
    IF RC ~= 0 THEN DO
        SAY 'No active AIM document.'
        EXIT 5
    END
    PARSE VAR RESULT cur_w cur_h cur_layers cur_name
    SAY 'Resizing active document (' || cur_w || 'x' || cur_h || ') to 320x256...'
    RESIZE 320 256 BICUBIC
    SHARPEN 35
    EXPORT PNG 'RAM:resized_out.png'
    IF RC = 0 THEN SAY 'Done -> RAM:resized_out.png'
    ELSE SAY 'Export failed (RC=' || RC || ')'
    EXIT 0
END

/* Ensure output folder RAM:AIM_Batch exists (no rexxsupport.library needed) */
ADDRESS COMMAND 'C:MakeDir RAM:AIM_Batch >NIL:'

/* List image files in chosen drawer */
ADDRESS COMMAND 'C:List "' || src_dir || '" FILES PAT="#?.(jpg|jpeg|png|tga|bmp|iff|ilbm|tif|tiff|gif|aim)" LFORMAT="%n" >' || tmp_list
IF ~OPEN('lf', tmp_list, 'R') THEN DO
    SAY 'Could not list files in' src_dir
    EXIT 10
END

sep = ''
lastch = RIGHT(src_dir, 1)
IF lastch ~= ':' & lastch ~= '/' THEN sep = '/'

SAY 'Batch resizing images from' src_dir '-> RAM:AIM_Batch/'
count = 0
DO WHILE ~EOF('lf')
    fname = STRIP(READLN('lf'))
    IF fname = '' THEN ITERATE
    inpath = src_dir || sep || fname
    /* Strip extension for clean .png output name */
    dotp = LASTPOS('.', fname)
    IF dotp > 1 THEN base = LEFT(fname, dotp - 1)
    ELSE base = fname
    outpath = 'RAM:AIM_Batch/' || base || '_320x256.png'

    SAY '  Processing:' fname
    ADDRESS VALUE portname
    'OPEN "' || inpath || '"'
    IF RC = 0 THEN DO
        RESIZE 320 256 BICUBIC
        SHARPEN 35
        'EXPORT PNG "' || outpath || '"'
        IF RC = 0 THEN count = count + 1
        ELSE SAY '    Export failed:' outpath
    END
    ELSE SAY '    Skipped (could not load):' fname
END
CALL CLOSE('lf')
ADDRESS COMMAND 'C:Delete QUIET' tmp_list

SAY 'BatchResize finished:' count 'image(s) saved to RAM:AIM_Batch/'
EXIT 0
