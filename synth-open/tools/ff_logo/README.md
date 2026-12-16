# ff_logo: the FF suffix baked into the five engine logos (ACD FAT VAP WTFM PERC)

User decision 2026-12-04: variant C, FF as a small suffix after the name, inside the pill (the runtime overlay of a105c04b is gone).
`python3 gen.py OUT` reads the stock logos in core/libs/images (no FF, never changed, so the run is repeatable) and writes the ten L2 headers (same names, sizes and
format as core/libs/images) plus a .txt preview of each. The name block is resampled horizontally only as far as the FF needs (86 to 100 %),
the FF is hand drawn pixel art (5x9 in the 80x29 picker logo, 7x12 in the 108x40 editor logo) and stands on one baseline per size
(row 19 picker, row 26 editor) for every engine, not on the last row of the name block.
The FF logos live in core/libs/images/ff: the original reads them (display.cpp FF_LOGO_H, icons_deflate.py for FW_TRIM), Tracker+ and Mini keep the stock logos for the closed library engines and show the FF ones only through the sidecars. To change the art: edit gen.py, `python3 gen.py ../../../core/libs/images/ff`, `python3 synth-open/tools/icons_deflate.py core/libs/images` (FW_TRIM builds
read icons_z.h, and the ui_shot make does not notice a changed icons_z.h: delete build/ui-shot/obj/core/libs/NewDisplay/display.o first).
Tracker+ and Mini get the same bitmaps as card sidecars from synth-open/plug/build_ours.py (make_plgi.py --from-h).
Report: build/poly-ff-logo-c/REPORT.md.
