// configMenu.cpp, included where this block was: the menu group of the Project Settings page (FEATURE_FF_CORE)
#ifdef FEATURE_FF_CORE
// The Project Settings page: the settings of project.mtff, opened by the File screen (kOpenProjectSettings) on this one group. The last
// group of the base list, so Config hides it by the count (cConfigEditor::createConfigMenu). Rows: 4 FX Slots, Macro depth, Strum
// volume, Random seed, Reroll seed, Transpose, MIDI learn (a group: mapping, CC in, Learn, target, min, max, delete), Tuning (a group: notes per
// period, period, 1/1 key, 1/1 Hz), MPE out. The per track settings (Scale snap, Stereo pairs, Groove, Track EQ) are on the Track Settings page
// Use our synths: the one time switch to the engines of ours (core/synth/synth_engineset.h), an action row on Tracker+ and Mini only
#ifdef FF_USE_OURS
constexpr uint8_t kEngRows = 1;
#else
constexpr uint8_t kEngRows = 0;
#endif
// 9 rows that were the Config group Project Settings (Pattern divider, Anti-aliasing, Limiter mode, Sends mode, Extra headroom, Snap to zero, Notes scale,
// Root note, Notes layout), then the rows of the page. MIDI learn, Tuning and MPE out stay the last three (projectPageRowValue counts from the end)
constexpr uint8_t kStockProjectRows = 9;
#ifdef FEATURE_SYNTH_OPEN
constexpr uint8_t projectPageRows = 10 + kEngRows + kStockProjectRows;
#else
constexpr uint8_t projectPageRows = 9 + kEngRows + kStockProjectRows;
#endif
cMenuGroup menuProjectPage(menuBase, "Project Settings", projectPageRows);
#endif
