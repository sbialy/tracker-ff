// SynthEditor.cpp, included once before functSynthDelete (after IE): Delete of the open patch slot, the confirm popup and the two hooks the
// Delete key calls. Without the patch slot builds (FEATURE_SYNTH_OPEN on the original Tracker, FEATURE_SYNTH_PATCHFX on Tracker+ and Mini) the
// hooks compile to nothing.
#if defined(FEATURE_SYNTH_OPEN) || defined(FEATURE_SYNTH_PATCHFX)
// ---- Delete the open patch slot (Delete on the slot selector, the 7th place of the Synth screen, on Tracker+ and Mini too, Shift + Delete from any place as a shortcut).
// The same Cancel / Delete confirm as the Init Patch one (showSynthPatchInitPopup): F7 Cancel, F8 Delete. Slot 0 is the base patch and stays.
__NOINIT(EXTERNAL_RAM) static char synthDeleteLine[48]; // the info popup keeps the pointer (SDRAM, no initializer), room for Slot 15 "<31 characters>"? (43)
static int synthDeletePart;
static int synthDeleteSlot;

static void synthSlotDeleteBack()
{
    IE->ip->unblockAllInputs();
    mtPopups.hideInfoPopup();
    IE->showSynthParamsScreen();
    IE->setSynthParamsScreenFunct();
}

static void synthSlotDeleteConfirm()
{
    const int part = synthDeletePart;
    const int slot = synthDeleteSlot;
    Synth* const synth = IE->getSynth();
    synth->triggerTestNote(part, IE->kSynthPreviewNote1, false);
    synth->triggerTestNote(part, IE->kSynthPreviewNote2, false);
    const int open = synth->getPatchSlot(part);
    const bool ok = synth->deletePatchSlot(part, slot);
    if (ok && open == slot)
    {
        // slot 0 is open now: its macros and values, as after a slot change
        synth->initSynthPartMacrosValues(part, mtProject.values.synthPart[part]);
        engine.refreshSynthInstrumentParams(mtProject.values.synthPart[part], part);
    }
    if (ok)
    {
        newFileManager.setProjectStructChanged(); // the project folder's copy of the file goes with the next save
    }
    synthSlotDeleteBack();
    if (ok)
    {
        snprintf(synthDeleteLine, sizeof(synthDeleteLine), "Slot %d deleted", slot);
        mtPopups.show(0, synthDeleteLine);
    }
    else
    {
        mtPopups.show(0, "Error deleting slot");
    }
}

static void synthSlotDeleteAsk()
{
    const int part = mtProject.values.lastUsedInstrument - SYNTH_INSTRUMENTS_START_IDX;
    if (part < 0 || part >= kSynthInstrumentsCount || synthPartMissing(part))
    {
        return;
    }
    const int slot = IE->getSynth()->getPatchSlot(part);
    if (slot <= 0)
    {
        mtPopups.show(0, "Slot 0 can't be deleted"); // the base patch (stock opens it)
        return;
    }
    synthDeletePart = part;
    synthDeleteSlot = slot;
    const char* name = IE->getSynth()->getSlotName(part, slot);
    snprintf(synthDeleteLine, sizeof(synthDeleteLine), "Slot %d \"%s\"?", slot, name && name[0] ? name : "Unnamed");

    for (uint8_t i = 0; i < 8; i++)
    {
        display.setControlText(IE->label[i], "");
        display.setControlText2(IE->label[i], "");
        display.refreshControl(IE->label[i]);
        display.setControlShow(IE->label[i]);
    }
    display.setControlValue(IE->label[6], 0);
    display.setControlValue(IE->label[7], 0);
    display.setControlText(IE->label[6], "Cancel");
    display.setControlText(IE->label[7], "Delete");
    display.setControlColors(IE->label[6], display.getTheme().highlightedButtonLabelsColors);
    display.setControlColors(IE->label[7], display.getTheme().highlightedButtonLabelsColors);
    display.setRemoveControlStyle(IE->label[6], controlStyleShowBitmap);
    display.setAddControlStyle(IE->label[6], controlStyleBackground);
    display.setAddControlStyle(IE->label[7], controlStyleBackground);
    display.refreshControl(IE->label[6]);
    display.refreshControl(IE->label[7]);
    display.setControlHide(IE->frameControl);
    mtPopups.showInfoPopup("Do you want to delete patch slot:", synthDeleteLine);
    display.setControlValue(IE->bgLabel, 255);
    display.setControlShow(IE->bgLabel);
    display.refreshControl(IE->bgLabel);

    IE->ip->clearButtonsRange(interfaceButton0, interfaceButton7);
    IE->ip->blockAllInputsExcept(interfaceButton6, interfaceButton7);
    IE->ip->setButtonObj(interfaceButton6, buttonPress, synthSlotDeleteBack);
    IE->ip->setButtonObj(interfaceButton7, buttonPress, synthSlotDeleteConfirm);
    display.synchronizeRefresh();
}
#endif

// Tracker+ and Mini: Shift + Delete from any place asks to delete the open slot too (a shortcut, the slot place has plain Delete). True: used
static inline __attribute__((always_inline)) bool ffSeShiftDelete()
{
#if defined(FEATURE_SYNTH_PATCHFX) && !defined(FEATURE_SYNTH_OPEN)
    if (IE->buttons->isButtonPressed(interfaceButtonShift))
    {
        synthSlotDeleteAsk();
        return true;
    }
#endif
    return false;
}

// Delete on the slot selector place (the 7th place of the Synth screen) on the original Tracker, Tracker+ and Mini
static inline __attribute__((always_inline)) void ffSeDeleteSlotPlace()
{
#if defined(FEATURE_SYNTH_OPEN) || defined(FEATURE_SYNTH_PATCHFX)
    synthSlotDeleteAsk();
#endif
}
