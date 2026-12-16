// The Track Settings overview of the Master button cycle (FEATURE_PLUG_HOST, synth-open/track_ui.cpp): the settings every track carries, 16 rows by
// 8 columns on one page, edited in place. Called from core/interface/masterParams/*.cpp through the FF_MP_TRK_* hooks (fMasterParams_ff.inc).
#pragma once

#include <stdint.h>

void trackUiInitControls();   // end of cMasterParams::initDisplayControls: the grid control, the page starts closed
bool trackUiActive();
bool trackUiWasUp();          // the page was the last Master page when the module was left: cMasterParams::start opens it again
void trackUiOpen(bool keepCursor = false);   // keepCursor: the return from a Master key hold, the row and column stay           // on top of the Master values screen (cMasterParams::switchToMaster ran first)
void trackUiLeave();          // the Master screen takes over again (ffMpPlugLeave)
void trackUiUpdate();         // cMasterParams::update: clears the end status of a sample reload that a Pair link started
void trackUiEncoder(int16_t value);
void trackUiArrow(int dir);   // 0 left, 1 right, 2 up, 3 down
void trackUiDelete();
