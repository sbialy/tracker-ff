// gMasterParams.cpp, included where the send ducking page block is: the DJ filter and ModFX page of the limiter screen (columns 0 DJ Filter,
// 1 DJ Res, 2 DJ Type, 3 ModFX Type, 4 ModFX Send.)
void cMasterParams::showMfxFilter()
{
    const int k = djf::g_ctl.knob;
    const int pct = k < djf::kOff ? (djf::kOff - k) * 100 / djf::kOff : (k - djf::kOff) * 100 / 127;
    if (k == djf::kOff)
        snprintf(mfxVal[0], sizeof(mfxVal[0]), "Off");
    else
        snprintf(mfxVal[0], sizeof(mfxVal[0]), "%s %d%%", k < djf::kOff ? "LP" : "HP", pct);
    display.setControlValue(barControl[0], int8_t(k < djf::kOff ? -pct : pct));
    display.refreshControl(barControl[0]);
    display.setControlText2(label[0], mfxVal[0]);
    display.refreshControl(label[0]);
}

void cMasterParams::showMfxRes()
{
    const int pct = (djf::g_ctl.res * 100 + 127) / 255;
    snprintf(mfxVal[1], sizeof(mfxVal[1]), "%d%%", pct);
    display.setControlValue(barControl[1], pct);
    display.refreshControl(barControl[1]);
    display.setControlText2(label[1], mfxVal[1]);
    display.refreshControl(label[1]);
}

void cMasterParams::showMfxDjType()
{
    static const char* const kNames[djf::kTypes] = {"LP:HP", "LP:BS", "BS:HP"};
    const uint8_t t = djf::g_ctl.type < djf::kTypes ? djf::g_ctl.type : 0;
    display.setControlValue(barControl[2], t * 100 / (djf::kTypes - 1));
    display.setControlShow(barControl[2]);
    display.refreshControl(barControl[2]);
    display.setControlText2(label[2], kNames[t]);
    display.refreshControl(label[2]);
}

void cMasterParams::showMfxType()
{
    static const char* const kNames[modfxbase::kTypes] = {"Chorus", "Phaser", "Flanger", "Comb"};
    const uint8_t t = modfxbase::type < modfxbase::kTypes ? modfxbase::type : 0;
    display.setControlValue(barControl[3], t * 100 / (modfxbase::kTypes - 1));
    display.setControlShow(barControl[3]);
    display.refreshControl(barControl[3]);
    display.setControlText2(label[3], kNames[t]);
    display.refreshControl(label[3]);
}

void cMasterParams::showMfxSend()
{
    snprintf(mfxVal[2], sizeof(mfxVal[2]), "%d%%", modfxbase::send);
    display.setControlValue(barControl[4], modfxbase::send);
    display.setControlShow(barControl[4]);
    display.refreshControl(barControl[4]);
    display.setControlText2(label[4], mfxVal[2]);
    display.refreshControl(label[4]);
}
