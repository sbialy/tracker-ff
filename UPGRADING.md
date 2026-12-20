# Upgrading to tracker-ff 2.1.1

This guide is for the original Polyend Tracker (MK66) when you come from tracker-ff 2.0 (any 2.0 build) or 1.4.0. "From 2.0 to 2.1.0" comes first and the Tracker+ and the Tracker Mini are covered at the end of it and at the end of "From 1.4.0 to 2.1.0". The sections after "Before you start" describe the steps for 1.4.0, they are the same for 2.1.0. If you come from 1.3.x, 1.2.0 or 1.1.0, read "From 1.3.0 or 1.3.1" and "From 1.2.0 or 1.1.0" as well. A fresh install needs only the "Flash" section of the README of the repository.

The steps are always the same: back up, unzip the zip onto the card, flash, check. 2.1.0 has new files that the image needs, so use the zip and do not flash the `.ptf` alone.

## Several releases on one card and going back

The card file for MOD and IT import and export, custom themes, the factory self test, Capture and the random names and help texts was tied to one exact firmware image up to 2.0.0. 1.4.0 read it as `Plugins/Ext/modit.plg` and 2.0 (every 2.0 build) as `Plugins/Ext/extras.plg`. A card held the file of one release only, so after a switch the other release lost those functions. 2.1.0 reads `Plugins/Ext/extras-abi3.plg`. The name carries the format version of the file (abi3) and not the release, so every release and every patch release with the same format version reads the same file and a patch release brings no new file. A new format version gets a new name (`extras-abi3.plg`) so it never replaces the file of an older one. The zip carries the file of its own format version and no `extras.plg`, so unzipping it never replaces the file of 2.0 or 1.4.0.

Going up to a newer release:

1. Back up the card as in "Before you start".
2. Unzip the zip of the new release onto the card root and let the computer replace the files that are there. Leave the other files in `Plugins/Ext` alone. The `extras.plg` or `modit.plg` of your old release stays where it is.
3. Flash the new image from Config > Firmware > Firmware update.

Going back to an older release (2.0, 1.4.0 or a newer one you used before):

1. Back up the card.
2. Look in `Plugins/Ext`. The file of the old release is there when you used that release on this card (`extras.plg` for 2.0, `modit.plg` for 1.4.0, `extras-abi3.plg` for 2.1.0 and its patch releases, a beta of 2.1.0 used `extras-abi2.plg`). If it is not, unzip the zip of the old release onto the card root. It brings the file back and leaves the files of the other releases in place.
3. Flash the `.ptf` of the old release from Config > Firmware > Firmware update. Keep it in `/Firmware` for that.

To go back to 2.0 use its own zip and its own file names. The zip is `PolyendTracker_FF_2.0.0.zip` (`TrackerPlus_FF_2.0.0.zip` and `TrackerMini_FF_2.0.0.zip` for the other two trackers), the image inside is `Firmware/PolyendTracker_FF_2.0.0.ptf` and you find the 2.0 download on the GitHub release page with the tag `tracker-ff-v2.0.0-rc.3`, the last 2.0 build. 2.0 reads `Plugins/Ext/extras.plg`, which 2.1.0 leaves where it is. One file shares its name between the releases: ALCO 1.2 of 2.1.0 is `Plugins/Synth/alco.plg` and 2.0 refuses it at the scan, so put the `alco.plg` and `alco.plgi` of the 2.0 zip back before you flash 2.0. A project that uses features new in 2.1.0 opens on 2.0 as far as 2.0 knows them (see "From 2.0 to 2.1.0").

Nothing in the newer files has to be deleted. Each firmware loads only the file with its own name and ignores the rest. A card with the files of three releases is fine and costs at most about 80 KB for each (`extras-abi3.plg` of 2.1.0 is the biggest, it also carries the Liberation Sans font and two themes).

2.1.0 on the original Tracker needs nothing on the card beyond `extras-abi3.plg`, apart from the new synth plugin OXIDE. OXIDE is `Plugins/Synth/oxide.plg` with `oxide.plgi`, and its Tape File row lists only the `.wav` files it finds in `/Waves` (and in `/System/Synths/Samples`). On a card without one the row is not shown at all and OXIDE plays its tape oscillator. So copy the `Plugins/Synth/` folder and the `Waves/` folder of the zip (143 single cycle waves, CC0, they are in the same zip), and the `System/` folder too: `System/Synths/Samples/OXIDE/` holds four tape files (`Bell_C4.wav`, `Pad_C4.wav`, `Pluck_C3.wav` and `Thump_C2.wav`, the sounds of the OXIDE demo, our own render, CC0). Then Tape File lists the 143 waves and after them the four tape files, `None` is the tape oscillator and any other value plays that file. The unzip puts every folder where it belongs.

If the file of the running release is missing, the Tracker plays on without it. MOD and IT import and export, the factory self test and Capture show a popup that names the file to copy. A custom theme falls back to the default theme and new projects are named Untitled. A short notice names the file once after each start, so you do not have to find out by pressing a key. 2.0 and 1.4.0 show their popup only when you press a key that needs the file.

## From 2.1.0 to 2.1.1

2.1.1 is a patch release. Its zip has the same card files as the zip of 2.1.0 apart from one: `Plugins/Ext/extras-abi3.plg` on the original Tracker only differs in the version in its credits text. Back up the card, unzip the zip of your model onto the card root as always, let the computer replace the files that are there and flash `Firmware/PolyendTracker_FF_2.1.1.ptf` (the Tracker+ and the Tracker Mini take `TrackerPlus_FF_2.1.1.ptf` or `TrackerMini_FF_2.1.1.ptf` of their zip) from **Config > Firmware > Firmware update**. **Config > Firmware** then reads `2.1.1 tracker-ff`.

Projects and patches of 2.1.0 open as they are. A synth patch that uses one of the new LFO shapes or Retrig of 2.1.1 keeps its slots on 2.1.0 only on the original Tracker, where they are saved again unchanged but not played. On the Tracker+ and the Mini 2.1.0 reads those slots as Off and drops them at the next save of the patch. The sections below are written for 2.1.0 and apply to 2.1.1 as they are.

## From 2.0 to 2.1.0

The steps are the same as for any release: back up the card, unzip the zip of 2.1.0 onto the card root, flash the image. The zip carries these new and changed card files:

| File | What to do |
|---|---|
| `Plugins/Ext/extras-abi3.plg` | **New and required on the original Tracker.** It replaces `Plugins/Ext/extras.plg` of 2.0 and does the same job (MOD and IT import and export, custom themes, the factory self test, Capture and the names and help texts). 2.1.0 does not read `extras.plg` and 2.0 does not read `extras-abi3.plg`, so leave the old file where it is and going back to 2.0 still works. The Tracker+ and the Tracker Mini need no card file for it. |
| `Firmware/PolyendTracker_FF_2.1.1.ptf` | The image of the original Tracker. The Tracker+ and the Tracker Mini take the `TrackerPlus` or `TrackerMini` image of their zip. Flash it from Config > Firmware > Firmware update as before. Do not flash the `.ptf` alone. |
| `Plugins/Synth/alco.plg` and `alco.plgi` | **Replace.** ALCO 1.2 adds Env Pitch A and B and velocity to the filter cutoff and the algorithm Amount. **It needs firmware 2.1.0 or newer**, 2.0 refuses the file. Copy it with the rest of `Plugins/Synth/` from the zip. A patch made before sounds as it did. |
| `Plugins/Synth/` (JU6 and CS-Type) | **Replace.** JU6 1.2.0 and CS-Type 1.1.0 follow the real note velocity. All new values stay at 0 for a patch made before, which sounds as it did. |
| `Plugins/Synth/oxide.plg` and `oxide.plgi`, `Waves/` and `System/` | **New.** OXIDE is the tape synth of Tracker CE. Its Tape File row lists only the `.wav` files it finds in `/Waves` and in `/System/Synths/Samples`, so copy the `Waves/` folder and the `System/` folder of the zip as well. See "Several releases on one card and going back" for what the files hold. |
| `Plugins/Master/` (OTT) | **New.** One more master insert, OTT, for the Inserts page. |

What behaves differently in 2.1.0 for a user of 2.0:

- Per track settings moved. Scale snap, Stereo pairs (original Tracker) and Groove are no longer rows of Project Settings. They are columns of the new Track Settings page, together with Vol, Swing, Follow, EQ and Duck. The Master key cycles Master, Track Mixer, Global Mixer, Track Settings and the Inserts page now. Your projects keep their values, only the rows moved.
- Sample memory on the Tracker+ and the Tracker Mini is 60.00 MB now (it was 62.29 MB) to make room for the new features.
- Delay and Reverb Mute put the effect to sleep on the Tracker+ and the Tracker Mini too, the way they do on the original Tracker. In 2.0 they silenced the effect but it kept running.
- The FX type of a pattern step sits in a filled box and the title bar shows the value of the FX under the cursor.
- Synth patches of the Polyend Community Edition and OpenTracker 3 open on the engine of this unit.
- The Tuning group of Project Settings has a Reset tuning row at the end, it puts the project back to 12 notes.
- SD card layout: 2.1.0 reads the CE 1.1 layout (the `/System` folder, or `/.system`) as well as the folders of the card root that 2.0 used, so a card shared with CE 1.1 works. A card without `/System` keeps working as before. `/Plugins`, `/Waves` and `/Tunings` stay at the top of the card.
- Program in (Config > MIDI) has a Pattern mode that picks Pattern 1 to 128 with a Program Change. The Synth slot mode is the old On and works as before.

A project that uses the new features of 2.1.0 (Track EQ, EQ banks, table speed modes, more FX in a table row, Repitch BPM, Oscillator Rev and Oscillator Pingpong, the send effect step FX) opens on 2.0 but plays those parts differently or without them, and a project with the two new Oscillator modes plays them as silence on 2.0, so it should not go back. The CHANGELOG item of each feature says what an older firmware does with it.

## From 1.4.0 to 2.1.0

Projects, patches and the plugin format of 1.4.0 work in 2.1.0 as they are, you need no conversion. Everything that 2.0 added comes with it, and so do the changes listed under "From 2.0 to 2.1.0". One card file changes name and the zip brings the new one:

| File | What to do |
|---|---|
| `Plugins/Ext/extras-abi3.plg` | **New and required for MOD and IT.** It replaces `Plugins/Ext/modit.plg` of 1.4.0 and does the same job (MOD import, IT import and MOD/IT export load from it on first use). On the original Tracker it also carries the custom theme loader (`/Themes/*.json`, without the file a custom theme falls back to Original), the factory self test and the take logic of Capture (on by default, without the file button 3 of the pattern editor names `extras-abi3.plg` and nothing is captured). The Tracker+ and the Tracker Mini have these in their image and need no card file. It is named after its format version, so every 2.1.x release reads it, take it from the zip of 2.1.0. 1.4.0 read `modit.plg`. `modit.plg` is no longer read, you can delete it. |
| `PolyendTracker_FF_2.1.1.ptf` | The image. Flash it from Config > Firmware > Firmware update as before. |

Where the text below says `modit.plg`, read `extras-abi3.plg` for 2.1.0. Without `extras-abi3.plg` (or with the file of another release) the MOD and IT import and export keys show a popup that names `extras-abi3.plg` and nothing else changes. See "Several releases on one card and going back" for a card that holds the files of more than one release.

What is new in a project:

- The settings of the new features (Tuning, Stereo pairs, Tables, the New note action, part destinations of Synth Automation) are stored in the project files and the patch files only when they differ from the default. A project that sets none of them is written as 1.4.0 wrote it. A project of 1.4.0 opens in 2.1.0 with every new setting at its default.
- A project that uses these settings plays on firmware 1.4.0 without them. The new chord values play as plain notes there.
- Tuning: copy your `.scl` files to a `Tunings` folder at the top of the card (the zip brings five examples there), then pick one in Project Settings > Tuning > Scale file. The last row of the group, Reset tuning, puts the project back to 12 notes and drops the scale file. A project stores a copy of the scale in `project.mtff`, so it still plays when it is opened on a card without the file. A project that does not use a tuning is stored exactly as before. Firmware 1.4.0 does not know the Tuning lines (`tune.n`, `tune.file`, `tune.cents`, `tune.names` and the others): it ignores them, keeps them when it saves the project and plays the project in 12 notes. In a tuned project Finetune changes meaning (cents, it was a hundredth of a key), so a project made with Finetune values in a tuning other than 12 notes sounds different after the update.
- The MIDI Chord FX table has 77 chords. A synth plugin engine built for an older firmware keeps its own chord list.
- MPE out: the `MPE out` row of Project Settings is stored as `mpe.out` in `project.mtff` only when it is on. Older builds keep the line and play the project with the plain MIDI out.
- One Project Settings page: the nine project rows of the old Config group `Project Settings` (`Pattern divider`, `Anti-aliasing`, `Limiter mode`, `Sends mode`, `Extra headroom`, `Snap to zero`, `Notes scale`, `Root note`, `Notes layout`) are on the File screen now, F7 Project Settings, next to the rows of the page. The Config group has one row left, `Open the page`. `Performance presets` is the last row of Config > General. The rows write the same project fields as before, so a project saved after the same edits is the same file and opens on 1.4.0.
- Per track settings: the rows of Project Settings that set one value per track (Scale snap, Stereo pairs on the original Tracker, Groove and Track EQ) moved to the Track Settings page. The Master key cycles Master, Track Mixer, Global Mixer, Track Settings and the Inserts page. Your projects keep their values, only the rows moved.
- SD card layout: 2.1.0 reads the CE 1.1 layout (the `/System` folder, or `/.system`) as well as the folders of the card root that 1.4.0 used, so a card shared with CE 1.1 works. A card without `/System` keeps working as before. `/Plugins`, `/Waves` and `/Tunings` stay at the top of the card.
- Shift + FX1 and Shift + FX2 select FX3 and FX4 when the 4 FX switch is on. It works from any column and from either bank.
- New note action: the `New note` setting of a synth part and the `Q - NNA` step FX are new. A project that never sets them plays as before. Firmware 1.4.0 shows the step FX as no FX and plays the part setting.
- Capture writes the take with the sequencer running or stopped. On a stereo pair the Mixer shows a left and a right strip under one label.

The Tracker+ and the Tracker Mini run the same source as the original Tracker. They take the project features of the original Tracker that do not need its hardware. What the release adds on the original Tracker (stereo track pairs, USB audio 8+3 and its own USB drive mode) is not part of them. They have stereo recording and editing, USB audio and the USB drive from Polyend's firmware. The contents of `extras-abi3.plg` are linked into their image, so they need no card file for it. Synth Automation there now takes every engine parameter and the macros M1 to M6 as well as the part destinations, and the slots are stored in the patch as on the original Tracker. A project saved by an earlier Tracker+ or Mini build with part destinations opens with the same slots. The `O - Patch` step FX there now switches the macros and the automation of the slot as well as its values, as on the original Tracker (a MIDI Program Change and the Synth play page too). Before, the macros and the automation stayed those of the slot that was open on the Synth screen, so a song that relied on that can sound different. A step in the Model list keeps the patch you edited and brings it back when you return to its engine (`Previous patch restored`). Before, the step loaded the Init patch of each engine on the way. The CHANGELOG lists the details. Their synth parts keep the stock engines, and the image also reads the plugin synth engines from `/Plugins/Synth` on the card and loads one when a part picks it (the `chip.plg` file is not used there, the stock CHIP engine plays). A plugin engine there follows the pitch bend (up to 12 semitones) and the tuning of the project, takes the transpose and the volume of a Table row, runs the Tape FX, reads the wave files of `/Waves` for ALCO, plays the `0 - MIDI Chord` step of JU6 and ALCO at Para as one paraphonic note, takes the pitch bend and the pressure of each note of an MPE controller and has the `New note` setting and the `Q - NNA` step FX. The stock engines of those two keep `Release`, bend 2 semitones for the whole part and do not take the Table volume or the Tape FX. Flash their image the same way (Config > Firmware > Firmware update). Copy the `Tunings/` folder of the zip to the card for the example scales. Their image also reads the master insert plugins from `Plugins/Master` and the synth engines from `Plugins/Synth` (not `chip.plg`), so those folders of the zip work there too. The other card files of the zip, among them `extras-abi3.plg`, are made for the original Tracker.

## Before you start

1. Put the SD card in your computer and copy the whole card to a folder on the computer. At least `Projects/`, `Patches/`, `Plugins/`, `Effects/` and `Workspace/` should be in the copy. A project saved by 1.4.0 opens on 1.3.x (see "Going back to 1.3.x"), but a copy costs nothing.
2. Download `PolyendTracker_FF_2.1.1.zip` from the release page of the tag `tracker-ff-v2.1.1`. Check it with the `SHA256SUMS` asset. The zip is the whole release. The firmware image is inside it as `Firmware/PolyendTracker_FF_2.1.1.ptf`.
3. Unzip it. The folders in it (`Firmware/`, `Plugins/`, `Effects/`) are laid out like the card, so you can unzip straight onto the card root and let the computer replace the files that are there. The documents are under `tracker-ff/`. `tracker-ff/SHA256SUMS` lists every file with its path from the card root. From the card root, `shasum -a 256 -c tracker-ff/SHA256SUMS` checks the copy.

## From 1.3.0 or 1.3.1

Projects, `.patch` files and the plugin format of 1.3.x work in 1.4.0 as they are. You need no conversion.

### Files

| File | What to do |
|---|---|
| `Firmware/PolyendTracker_FF_2.1.1.ptf` | New. The unzip puts it in `/Firmware/`. Leave the `.ptf` of your old version there as your way back (the firmware update menu lists both). |
| `Plugins/Ext/modit.plg` | **New and required for MOD and IT.** MOD import, IT import and MOD/IT export are no longer in the image. They load from this file on first use. The file belongs to the exact image of this release, so always take it from the same zip. Without it or with the file of another release the import and export keys show a short popup and do nothing. |
| `Effects/se_amplifier.ptfx`, `se_overdrive.ptfx`, `se_delay.ptfx`, `se_bitcrusher.ptfx`, `se_chorus.ptfx`, `se_flanger.ptfx`, `se_equalizer.ptfx`, `se_limiter.ptfx`, `se_compressor.ptfx` | **New and required for the nine Sample Editor effects.** Amplifier, Overdrive, Delay, Bitcrusher, Chorus, Flanger, Equalizer, Limiter and Compressor moved out of the image. Without a file the row reads `Missing: <name>` and the effect cannot be applied. They render what the old built in ones rendered. |
| `Plugins/Synth/alco.plg` and `alco.plgi` | New. ALCO, a synth plugin with two oscillators, a sub, 20 algorithms and a wave mode that reads single cycle waves from `/Waves`. |
| `Waves/*.wav` | **New and required for the Tape File row of OXIDE.** The 143 single cycle waves of the zip. OXIDE lists the `.wav` files of `/Waves` (and of `/System/Synths/Samples`) as its Tape File, and a card without any shows no Tape File row. ALCO reads its A File and B File from the same folder. Waves you already have in `/Waves` stay, nothing is deleted. |
| `System/Synths/Samples/OXIDE/*.wav` | New. Four tape files for OXIDE (`Bell_C4`, `Pad_C4`, `Pluck_C3`, `Thump_C2`, 240 KB, our own sound, CC0). The Tape File row lists them after the files of `/Waves`. The folder is CE's sample folder, if the card has one from Polyend's firmware the unzip only adds these files to it. |
| `Plugins/Synth/oxide.plg` and `oxide.plgi` | New. OXIDE, the tape synth of Tracker CE. Take `Waves/` and `System/` with it (rows above). |
| `Plugins/Synth/chip.plg`, `cstype.plg`, `ju6.plg` | Replace the old files. CHIP 1.1.1 and CS-Type 1.0.1 sound the same as before and use less CPU, CHIP also holds 16 voices for the A/B page. JU6 1.1.0 has a Para chord mode and a Strum and needs firmware 1.3.0 or newer. The old files keep working in 1.4.0, but the A/B page needs the new CHIP for 8+8 voices. |
| The other plugins and the `.ptfx` files you had | Unchanged. Copying them over is harmless. |

### Flash

1. Unzip the zip onto the card root as in "Before you start".
2. Put the card in the Tracker. Open **Config > Firmware > Firmware update**, pick `PolyendTracker_FF_2.1.1.ptf` and confirm.
3. Wait until the Tracker restarts by itself. Do not switch it off while it flashes.
4. Open **Config > Firmware**. The version reads `2.1.1 tracker-ff`.

### Flashing the image without the zip

The update works with the `.ptf` alone and the Tracker boots and opens your projects. What you are missing is the card files of the table above:

- The nine Sample Editor effects read `Missing: <name>` until `Effects/se_*.ptfx` are on the card.
- The MOD and IT import and export keys show a popup until `Plugins/Ext/modit.plg` of this release is on the card.
- A part on ALCO shows Missing until `alco.plg` and `alco.plgi` are in `/Plugins/Synth/`.
- OXIDE shows no Tape File row until `/Waves` or `/System/Synths/Samples` holds a `.wav` file, copy the `Waves/` and `System/` folders of the zip.

Copy the files, restart the Tracker and everything comes back. A Missing part keeps its settings and its patch file.

### What to check afterwards

- Open the Sample Editor of a sample and pick Amplifier. It applies the effect. If the row reads `Missing: Amplifier`, the `se_*.ptfx` files are not in `/Effects/`.
- Import a `.mod` or `.it` file. The first import takes a moment while `modit.plg` loads. After that it is quick until the next start.
- Open a project that has a part on a plugin engine. The first time an engine is needed it is copied into the data flash, you see `Loading <name>` and the part plays. The first install can cost a short audio gap in a busy project.
- Open the **File** screen and press F7. The Project Settings page opens (see "What is new in the project").

### New files the Tracker makes

- `project.mtff` next to `project.mt` in a project folder. It holds the settings the `.mt` has no room for (Strum volume, Random seed, Send ducking, the groove, scale snap and follow chord of each track, the Parts list, Macro depth and the 4 FX switch). It is written when you set one of them. It travels with the project through Save, Save As and Open. Do not edit it by hand.
- `pattern_NN.mtx` next to the pattern files, only in a project that has the 4 FX Slots switch on.
- `Workspace.prev` on the card. When you choose Don't save on opening or starting another project, the discarded session is kept there (one generation). Rename it to `Workspace` to restore it.
- `/Features/` holds the settings of the Features page. 1.4.0 adds Play stop lock, MIDI remote, USB drive and the USB audio Mode and FX in 8+3 rows (they are on Config > USB, the files are the same). Reset config clears the folder.

### What is new in the project

- **Project Settings page.** On the File screen, F7 opens it. It holds `4 FX Slots`, `Macro depth`, `Strum volume`, `Random seed`, `Reroll seed` and `Scale snap`. It replaces the F7 Strum ramp and F8 `4 FX not CE` buttons of the File screen and the rows `Random seed`, `Reroll seed` and `Scale snap` that were on the Config screen.
- **Strum volume.** A project from an earlier version has no setting and plays with the ramp off until you turn it on. A new project starts at 100.
- **Macro depth.** The default is Per patch, which loads and plays every patch as before.
- **4 FX Slots.** Off for every project of an earlier version. A project with the switch off writes the files it wrote before. Turning it on gives every pattern step two more FX slots. **A project that uses FX3 and FX4 is silent in those two slots on 1.3.x and on stock CE.** See "Going back to 1.3.x".
- **Parts.** Shift + F8 or a tap of the Song key on the Song screen switches between the Patterns and the Parts view. A project with no Parts plays its song as before. The pattern files are not touched.
- **Snap FX.** A step FX (`N`) that sets the scale snap of its track from that step on. The values are Off, Nearest, Down, Up and Track. Track goes back to the Project Settings value.
- **Step FX that are new.** Chance FX (`K`), Tape (`W` for a Stop, `Z` for a Start), Morph (`o`) and Snap (`N`). The old firmware shows them as unknown FX or plays the note without them.

### What sounds or behaves differently

- **Delay and Reverb Mute.** On Master > Global Mixer page 3 the Mute keys of the Delay and the Reverb put the effect to sleep after the tail has rung out (up to 3 seconds). A muted effect costs almost nothing. With Mute off the audio is bit for bit as before.
- **Number printing.** The values with a decimal point (dB, seconds, tempo, plugin parameters) look the same and come from a smaller routine, which made the image about 4 KB shorter.
- **Master inserts.** Glue and Phaser fit the insert memory together now. Every pair of two different inserts of the release does.
- **Song grid.** The stock Song grid showed a black screen from 8 Parts. The Parts view draws its own table.
- **MIDI remote key map on the Mini.** The Mini has 44 keys, so its MIDI remote (Config > Features) plays the keys on the notes base to base + 43 and the 48 pads on base + 44 to base + 91. Before, the pads started at base + 33. If you made a controller mapping for the Mini, move the pad notes up by 11. The default base note 36 ends at note 127. A higher base note cuts off the last pads, because there are no notes above 127. The original Tracker and the Tracker+ are not changed (33 keys, pads from base + 33). On the Tracker+ and the Mini a key or pad held by a remote note now counts as held like a finger's.

### USB

- **USB audio** has an Audio mode row in Config > USB (Stereo as before or 8+3 mono with 11 inputs on the computer). The USB entry is listed while USB audio or USB drive is on in Config > Features. The mode takes effect at the next start. While the computer records in 8+3 the master Delay and Reverb sleep to save CPU. Your Mute state is not changed.
- **USB drive** (Config > Features > USB drive, off by default, takes effect at the next start) adds a mass storage interface. With it on, Config > USB > Storage shows the SD card on the computer. Back up the card before the first use and eject the drive on the computer before you press Exit.
- With the USB drive off the unit shows up on the computer exactly as before.

## If it does not work

- **A part shows Missing.** The plugin file is not in `/Plugins/Synth/`. Copy it, together with its `.plgi`. File names are up to 23 characters. The plugin library is read at boot only, so a plugin you copy to the card while the Tracker is on shows as Missing until the next restart. A Missing part keeps its settings, its patch file and its stored engine number, so nothing is lost. To use another engine on such a part, pick it in the Model list. The part changes to that engine after the list has rested for 1 s and its old patch is kept as `<P>-b.patch`.
- **The nine Sample Editor effects read Missing.** `Effects/se_*.ptfx` are not on the card.
- **MOD and IT import or export shows a popup.** The extras file of this release is not on the card. Copy the `extras-abi3.plg` named in the popup from the zip of this release into `Plugins/Ext`. The same file carries Config > Font 2 (Liberation Sans) and the Whiteout and Anniversary themes. Without it those choices fall back to Roboto Mono and the default theme. See "Several releases on one card and going back".
- **The Tracker does not list the new file in Firmware update.** The bootloader lists only names that start with `PolyendTrac` and are at most 31 characters long. Do not rename the file.
- **The Tracker does not start.** Put a known good `.ptf` in `/Firmware` with no other `.ptf` there, insert the card, power on and press the recessed reset pinhole on the bottom with a paperclip. The bootloader flashes the file. The README of the repository has the emergency recovery steps too.
- **A plugin crashed the Tracker.** The next start loads no plugin by itself and the Inserts page names the one that crashed. Holding Shift in the first 4 seconds after power on starts without plugins.

## Going back to 1.3.x

1. Back up the card first, at least `Projects/` and `Workspace/`. Some 1.4.0 settings do not survive every save on 1.3.x (see below). The copy lets you go back to them.
2. Use the `PolyendTracker_FF_1.3.x.ptf` you kept in `/Firmware/`. If it is gone, the release page of the tag `tracker-ff-v1.3.1` (or `tracker-ff-v1.3.0`) has it.
3. For the pinhole recovery only one `.ptf` may be in `/Firmware`. For the menu it does not matter.
4. Open **Config > Firmware > Firmware update**, pick the 1.3.x file and confirm.
5. Take `Plugins/Synth/alco.plg` and `alco.plgi` off the card. ALCO is made for 1.4.0 and was not tested on 1.3.x. Take `Effects/se_*.ptfx` off the card too, because 1.3.x has those nine effects built in and may list the files as extra effects. The rest can stay. 1.3.x does not use `Plugins/Ext/modit.plg`, `Workspace.prev` or the Features rows that are new.

What to expect on 1.3.x:

- Projects saved by 1.4.0 open.
- **project.mtff is not read.** The Strum volume, Random seed, Send ducking, groove, scale snap, follow chord, Macro depth and the Parts list are not applied there. The file stays on the card. If you change and save the project on 1.3.x and open it on 1.4.0 again, all of these settings apply again, the per track ones and the Parts list included. The Parts come back by themselves. A Part keeps naming the same pattern numbers, so a pattern you edited on 1.3.x plays as you edited it. If a pattern a Part plays is gone, that track of the Part is left empty and the rest of the Part plays.
- **Save As on 1.3.x drops the 1.4.0 settings.** The copy it makes has no `project.mtff` and no `pattern_NN.mtx` files, so it opens on 1.4.0 without the Parts, the 4 FX switch and FX3/FX4, the Strum volume, seed, ducking, groove, scale snap, follow chord and Macro depth. Use Save on 1.3.x or make the copy on 1.4.0.
- **FX3 and FX4.** A project that uses them is silent in those two slots on 1.3.x. The content sits in the `pattern_NN.mtx` files. A Save As on 1.3.x does not take it along, so do not use Save As on 1.3.x for a project whose FX3 and FX4 steps you want to keep.
- **Parts.** 1.3.x plays the song playlist and keeps the Part lines. The Parts view is not there.
- **Glue and Phaser together.** 1.3.x has less memory for the two master inserts. With Glue in one insert and Phaser in the other the second one does not run on 1.3.x (the Inserts page says NoRoom) and the sound passes it dry. Every other pair of the shipped inserts fits.
- **New step FX.** Chance FX, Tape, Morph and Snap show as unknown FX on 1.3.x or play the note without the FX. The Chance values `1/8` to `8/8` and `P01` to `P16` do not exist there.
- **Patches.** A patch saved by 1.4.0 loads on 1.3.x.
- MOD and IT import, IT export and the nine Sample Editor effects are built into 1.3.x again.

Going back to 1.2.0 or 1.1.0 works the same way with the file of that tag. A patch saved by 1.3.0 or later that carries more than 765 bytes of data the old firmware does not know fails to load on 1.2.0 (normal patches carry 8 to 52 bytes). The 1.3.0 notes of this guide still hold: a CHIP part plays on the built in CHIP of 1.2.0 and the Glue insert depends on `glue.plg`. 1.1.0 does not have the master inserts, so the inserts of a project do not play there. JU6 1.1.0 does not install on 1.2.x firmware, the JU6 slot reads Missing there.

## From 1.2.0 or 1.1.0

Do the steps above and the following. 1.3.0 moved CHIP out of the image and added more, so the card needs more files than it did.

- **CHIP is a plugin.** `Plugins/Synth/chip.plg` and `chip.plgi` are required. Without them every part on CHIP shows `Missing: CHIP` and plays nothing. Copy the whole `Plugins/Synth/` folder of the zip.
- **Engines are plugins.** 1.1.0 had all its engines built in. 1.4.0 has five built in (ACD, FAT, VAP, WTFM and PERC). The other fourteen are plugins in `/Plugins/Synth/`, each a `.plg` with a `.plgi` logo: CHIP, JU6, PHZ, FM4, D-Type, CS-Type, A-Type, T-Type, 8-Type, Hand-Type, B-Type, Arc-Type, PLK and ALCO. Hand-Type and PLK are new since 1.1.0. Engine numbers, project files and `.patch` files are the same as in 1.1.0, so your projects and patches find their engines as soon as the plugin is on the card.
- **Dirt moved to the master inserts.** The five built in Dirt entries of the Saturation list are gone. Dirt is `dirt.plg` in `/Plugins/Master/` now. A project saved with one of the old entries opens with Dirt in insert 1 at the same values, as long as `dirt.plg` is on the card. Copy the whole `Plugins/Master/` folder of the zip. It holds Dirt, Tape, Lo-Fi, Console, Tube, BBD, Phaser and Glue. Two insert slots sit after the Global Mixer on the **Inserts** page. The Master button cycles Master, Track Mixer, Global Mixer, Track Settings and Inserts (Track Settings is new in 2.1.0 and sits before Inserts, Shift + Master opens it directly).
- **Effects.** Copy all `Effects/*.ptfx` over the old ones. Plate Reverb was never in a public release. If a test build left a Plate Reverb `.ptfx` in your `/Effects/`, delete it.
- **Patch FX.** `O - Patch` also applies the macros and the automation of the slot it switches to. In 1.2.0 it kept those of the slot that was open on the Synth screen. A song that relied on that can sound different.
- **Macro depth.** New patches scale a macro amount to the room between the parameter and its end (Scale). A patch from 1.2.0 has no mode stored and keeps the old rule (Add), so it sounds as before.
- **Model list.** Every step onto another engine waits 1 s before the engine is loaded, built in engines included. Scrolling through the list no longer picks each engine on the way.
- **Features page.** Config > Features is new. The synth order file `/Plugins/synth-order.txt` is written the first time you reorder or hide engines in the Model list (Shift + F1).
- **Paraphony and chord capture.** ACD and JU6 have a Chord Mode (Poly or Para). With the cursor on a MIDI Chord cell, hold pads or play MIDI keys together and the Tracker writes the chord into the step. A `~` before the name in the popup marks a near match.
- **Samples and workflow.** Samples load into RAM by default and the Sample Loader has a Mode button for RAM or streaming per sample. A project load ends in the pattern editor. Config > MIDI has eight per track MIDI-in items that start Off.

Your files from 1.1.0 or 1.2.0, the projects, `.patch` files and `Patches/` folders, open as they were. Back them up first anyway.

## Checksums

The release page lists the SHA-256 of the zip in `SHA256SUMS`. The zip also holds `tracker-ff/SHA256SUMS` for every file in it, the image included. Check the zip before you unzip it and run `shasum -a 256 -c tracker-ff/SHA256SUMS` from the card root afterwards, because a bad copy is the most common reason for a failed update.
