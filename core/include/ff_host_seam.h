#ifndef FF_HOST_SEAM_H_
#define FF_HOST_SEAM_H_

// A preempt point for the host simulator (synth-open/tools/ui_shot): where the simulator may run what an interrupt would run in the middle
// of main loop work, to prove that the interrupt path never re-enters it (midi_isr_race_sim.sh). Nothing on the firmware.
#ifdef UI_SHOT_HOST
extern "C" void uishotPreempt(int point);
#define FF_HOST_PREEMPT(point) uishotPreempt(point)
#else
#define FF_HOST_PREEMPT(point) ((void)0)
#endif

// the points
#define FF_PREEMPT_PATTERN_REFRESH 1   // cPatternEditor::refreshPattern (fPatternEdit.cpp), a redraw of the pattern view
#define FF_PREEMPT_UI_INPUT 2          // Interface::buttonChange, padPressed, padReleased, potChange: UI input, never in the interrupt (MIDI remote)
// Main loop writes to state the audio interrupt reads (review 2.1 round 4, isr_share_sim.sh). Each point sits inside the write, after its first
// store: the simulator fires the interrupt there, or holds it to the unmask when the audio interrupt is masked, as the device does
#define FF_PREEMPT_SEQ_STOP 3          // Sequencer::stop, the MIDI Glide, DJ filter and FX teardown (finding 6)
#define FF_PREEMPT_LEARN_EDIT 4        // the Project Settings MIDI learn rows edit the live list (finding 10)
#define FF_PREEMPT_GROOVE_WRITE 5      // Config > Groove writes a preset table (finding 11)
#define FF_PREEMPT_REFRESH_BIT 6       // playerEngine::setRefreshBit between the read and the write (finding 21)
#define FF_PREEMPT_PATCH_CFG 7         // the Patch FX rebuilds the macro lists of a part (R2-8)
#define FF_PREEMPT_SP_ROUTER 8         // a Synth play pad or key note in the router (R2-13)
#define FF_PREEMPT_MPE_SET 9           // MPE out members change (R2-20)
#define FF_PREEMPT_PARTS_MOVE 10       // fSongParts.cpp insertParts / deleteParts, between the moves of part[], start[] and tsp[] (inside the ListLock)
#define FF_PREEMPT_MTFF_APPLY 11       // projectSidecar.cpp mtffApply, between the groove and the follow chord stores (a project load)

// Interrupts masked (parts::ListLock): the host defers the "interrupt" of a preempt point while the count is not 0, as the CPU does
#ifdef UI_SHOT_HOST
extern "C" void uishotIrqMask(int delta);
#define FF_HOST_IRQ_MASK(delta) uishotIrqMask(delta)
#else
#define FF_HOST_IRQ_MASK(delta) ((void)0)
#endif

#endif // FF_HOST_SEAM_H_
