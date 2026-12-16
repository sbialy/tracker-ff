#ifdef FEATURE_PARTS
#include "parts.h"
#endif
#include "WorkspaceProjectLoad.h"
#include "fileReplace.h"
#include "mtFollowChord.h"
#include "ff_hooks.h"

#include "fileManager.h"
#include "fileManagerDefs.h"
#include "fx34_io.h"
#include "fileTransfer.h"

#if FILEMANAGER_HANDLE_SYNTH == 1
#include "Synth.h"
#endif

#include "log.h"

#include <cstring>
#include <new>

#include "synth_engineset.h"

#ifdef FEATURE_SYNTH_OPEN
#include "mainLoopScratch.h"
#include <type_traits>
#elif defined(PLATFORM_IMX)
#include "../synth/imx_scratch.h" // the SDRAM scratch of the main loop (Tracker+ and Mini)
#include <memory>
#include <type_traits>
#endif

void WorkspaceProjectLoad::update()
{
    WorkspaceProjectLoadStep nextStep = operationStep;

    switch (operationStep)
    {
        case WorkspaceProjectLoadStep::initStep:
        {
            loadProjectFromWorkspaceInit();
            nextStep = WorkspaceProjectLoadStep::loadProjectFile;
            break;
        }
        case WorkspaceProjectLoadStep::loadProjectFile:
        {
            loadProjectFileFromWorkspace();
            nextStep = WorkspaceProjectLoadStep::loadInstrumentStruct;
            break;
        }
        case WorkspaceProjectLoadStep::loadInstrumentStruct:
        {
            bool result = loadInstrStruct(currentInstrument, currentInstrumentFileDataOffset);
            if (result)
            {
                memoryToLoadDone += sizeof(strInstrumentFile);
                fileTransfer.clearBytesComplited();
                nextStep = WorkspaceProjectLoadStep::loadInstrumentSample;
            }
            else
            {
                if (currentInstrument < kSampleInstrumentsCount - 1)
                {
                    currentInstrument++;
                }
                else
                {
                    nextStep = WorkspaceProjectLoadStep::loadPatternFile;
                }
            }
            break;
        }
        case WorkspaceProjectLoadStep::loadInstrumentSample:
        {
            bool result = newFileManager.loadSampleData(
              currentInstrument, sampleLoadStep, currentInstrumentFileDataOffset, false);
            if (result)
            {
                if (currentInstrument < kSampleInstrumentsCount - 1)
                {
                    currentInstrument++;
                    sampleLoadStep = 0;
                    nextStep = WorkspaceProjectLoadStep::loadInstrumentStruct;
                }
                else
                {
                    nextStep = WorkspaceProjectLoadStep::loadPatternFile;
                }

                memoryToLoadDone += fileTransfer.getBytesComplited();
                fileTransfer.clearBytesComplited();
            }
            break;
        }
        case WorkspaceProjectLoadStep::loadPatternFile:
        {
            newFileManager.loadPatternFromWorkspace(mtProject.values.actualPattern);
            nextStep = WorkspaceProjectLoadStep::finishStep;
            break;
        }
        case WorkspaceProjectLoadStep::finishStep:
        {
            loadProjectFromWorkspaceFinish();
            break;
        }
        default: stopOperationWithError(fmLoadError); break;
    }

    operationStep = nextStep;
}

float WorkspaceProjectLoad::getProgress()
{
    float progress = 0;
    float complited = memoryToLoadDone;

    switch (operationStep)
    {
        case initStep:
        {
            progress = 0.05;
            break;
        }
        case loadProjectFile:
        {
            progress = 0.1;
            break;
        }
        case loadInstrumentSample:
        {
            complited += fileTransfer.getBytesComplited();
            [[fallthrough]];
        }
        case loadInstrumentStruct:
        {
            float memoryProgress =
              memoryToLoadTotal > 0 ? (complited / (float)memoryToLoadTotal * 0.9f) : 0;
            progress = 0.1 + memoryProgress;
            break;
        }
        default: break;
    }

    // LOGF("Load op: %d, pr: %.2f | Done: %0f / %d \n",
    //     operationStep,
    //     progress,
    //     complited,
    //     memoryToLoadTotal);

    return progress < 1.0f ? progress : 1.0f;
}

//=================================================================================================
//=================================================================================================
void WorkspaceProjectLoad::loadProjectFromWorkspaceInit()
{
    // tu czysci flagi zmian plikow bo podczas ladowania moga one zostac ustawione
    // jezeli np ladowany jest starsza wersja pliku i struktura jest modyfikwoana
    newFileManager.clearChangeFlags();
    newFileManager.clearInstrumentNoSpaceAll(); // set again below for each slot that does not fit
    fx34io::projectClosing(); // the 4 FX switch of the last project does not carry over: project.mtff turns it on again below
    ffHookProjectClosing(); // so does the macro depth mode: a patch the load adds is no patch of the last project

#if defined(FEATURE_PROJECT_STORE) && !defined(PLATFORM_IMX)
    // project.mtff is read once more here, before any instrument loads: a project with a linked stereo pair loads the right channel of its
    // stereo .pti files too (stereoPairs.h). No file, no key: left only, as before
    newFileManager.setStereoSampleMode(ffProjectPairsPreload(cWorkspacePath) != 0);
#endif

    currentInstrument = 0;
    sampleLoadStep = 0;

    memoryToLoadTotal = calcWorkspaceInstrumentsSize();
    memoryToLoadDone = 0;

    mtProject.used_memory = 0;
}

void WorkspaceProjectLoad::loadProjectFromWorkspaceFinish()
{
    if (newFileManager.getCurrentProjectName()[0] == 0)
    {
        // jezeli projekt jest otwierany bezposrednio z workspace np. na start urzadzenia to
        // pobierz nazwe z pliku projektu
        strcpy(newFileManager.getCurrentProjectName(),
               newFileManager.getProjectNamefromProjectFile());
        strcpy(newFileManager.getCurrentProjectPath(),
               newFileManager.getProjectPathfromProjectFile());
    }

    sequencer.switchRamPatternsNow();
    newFileManager.startAudioEngine();

    newFileManager.getPatternsMetadata()->loadPatternsMetadata();

#if FILEMANAGER_HANDLE_SYNTH == 1
    // updateToSettings() hands the voice count from the project file to the synth as it is,
    // and loadProjectValues() below validates the synth settings only after that.
    for (int part = 0; part < kSynthParts; part++)
    {
        newFileManager.getSynth()->validateSynthPartSettings(part,
                                                             mtProject.values.synthPart[part]);
    }
#ifdef PLATFORM_IMX
    // Engine switch (synth_engineset.h): a part that project.mtff says plays one of our open engines holds the stock number in project.mt
    {
        const uint8_t ours = ffProjectEngOurs(cWorkspacePath);
        for (int part = 0; part < kSynthParts; part++)
        {
            if ((ours >> part) & 1u)
            {
                mtProject.values.synthPart[part].synthType = engineset::toOurs(mtProject.values.synthPart[part].synthType);
            }
        }
    }
#endif
    newFileManager.getSynth()->updateToSettings(mtProject.values, true);
    for (int part = 0; part < kSynthParts; part++)
    {
        if (!newFileManager.getSynth()->loadPatchFromWorkspace(part))
        {
            newFileManager.getSynth()->initSynthPartMacrosValues(part,
                                                                 mtProject.values.synthPart[part]);
        }
    }
#endif

    newFileManager.loadProjectValues();
    followchord::workspaceLoaded(false); // no track follows (project.mtff sets it below, a build without it never follows after a load)
#ifdef FEATURE_PARTS
    parts::projectLoaded(cWorkspacePath); // an empty Parts list: the Song screen plays the playlist, as stock (project.mtff fills it below)
#endif
    ffHookProjectLoaded(cWorkspacePath, false); // every setting of project.mtff and the master insert plugins of plugins.txt (none without one, as stock)

    if (newFileManager.needImportModFileAfterNewProject())
    {
        newFileManager.clearImportModFileAfterNewProject();
        newFileManager.setStatus(fmImportingMod);
        newFileManager.setCurrentOperation(fmImportModFile);
        newFileManager.resetCurrentOperationStep();
    }
    else
    {
        newFileManager.setStatus(fmLoadEnd);
        newFileManager.setCurrentOperation(fmNoOperation);
    }
}

//=================================================================================================
//=================================================================================================
bool WorkspaceProjectLoad::openProjectFromWorkspace()
{
    if (newFileManager.getStatus() != fmIdle)
        return false;
    if (newFileManager.getCurrentOperation() != fmNoOperation)
        return false;

    if (!fileSystem->exists(cWorkspacePath))
        return false;
    if (!filereplace::recoverOn(fileSystem, cProjectFileNameInWorkspace))   // an interrupted replace left the old file at project.mt.bak
        return false;

    newFileManager.clearCurrentProjectName();
    newFileManager.clearCurrentProjectPath();

    operationStep = WorkspaceProjectLoad::initStep;
    newFileManager.setStatus(fmLoadingProjectfromWorkspace);
    newFileManager.setCurrentOperation(fmLoadWorkspaceProject);

    return true;
}

//=================================================================================================
//=================================================================================================
void WorkspaceProjectLoad::loadProjectFileFromWorkspace()
{
#ifdef FEATURE_SYNTH_OPEN
    // The 2.3 KB file image in the main-loop scratch, as ProjectOpen::loadProjectFileFromSd does: no heap, so no null
    // to fault on. Main loop only, loadFileToMemory and loadProjectFileFormFileStruct reach no other scratch user.
    static_assert(std::is_trivially_destructible<strProjectFile>::value &&
                    sizeof(strProjectFile) <= kMainLoopScratchSize,
                  "the project file image must fit the main-loop scratch");
    strProjectFile* fileManagerProjectBuffer = new (g_mainLoopScratch) strProjectFile;
#elif defined(PLATFORM_IMX)
    // Tracker+ and Mini: the 2.3 KB file image in the SDRAM scratch (file region) for this call, not the DTCM heap, where a failed new
    // spins in the malloc guard. loadFileToMemory and loadProjectFileFormFileStruct take no other scratch use. The heap only if the
    // region is held, which no main loop path does here
    static_assert(std::is_trivially_destructible<strProjectFile>::value && sizeof(strProjectFile) <= imxscratch::kFileBytes,
                  "the project file image must fit the file region");
    imxscratch::Lease lease(imxscratch::kFile);
    std::unique_ptr<strProjectFile> heapImage;
    strProjectFile* fileManagerProjectBuffer = nullptr;
    if (lease.get())
    {
        fileManagerProjectBuffer = new (lease.get()) strProjectFile{};
    }
    else
    {
        heapImage.reset(new (std::nothrow) strProjectFile{});
        fileManagerProjectBuffer = heapImage.get();
    }
    if (fileManagerProjectBuffer == nullptr)
    {
        stopOperationWithError(fmLoadError);
        return;
    }
#else
    // operator new is a plain malloc on the MK66 and returns null on a short heap
    strProjectFile* fileManagerProjectBuffer = new (std::nothrow) strProjectFile{};
    if (fileManagerProjectBuffer == nullptr)
    {
        stopOperationWithError(fmLoadError);
        return;
    }
#endif

    uint8_t loadStatus = fileTransfer.loadFileToMemory(cProjectFileNameInWorkspace,
                                                       (uint8_t*)fileManagerProjectBuffer,
                                                       sizeof(strProjectFile),
                                                       fileWholeOnce); // fileDivIntoParts

    if (loadStatus == fileTransferEnd)
    {
        if (!newFileManager.loadProjectFileFormFileStruct(&mtProject, fileManagerProjectBuffer))
        {
            stopOperationWithError(fmLoadError);
        }
        else
        {
            if (newFileManager.getCurrentProjectName()[0] == 0)
            {
                strcpy(newFileManager.getCurrentProjectName(),
                       newFileManager.getProjectNamefromProjectFile());
                strcpy(newFileManager.getCurrentProjectPath(),
                       newFileManager.getProjectPathfromProjectFile());
            }
            memoryToLoadTotal = calcWorkspaceInstrumentsSize();
        }
    }
    else if (loadStatus >= fileTransferError)
    {
        stopOperationWithError(fmLoadError);
    }

#if !defined(FEATURE_SYNTH_OPEN) && !defined(PLATFORM_IMX)
    delete fileManagerProjectBuffer;
#endif
}

//=================================================================================================
//=================================================================================================
// return value: true = success, false = fail
__attribute__((noinline)) bool WorkspaceProjectLoad::loadInstrStruct(int idx, uint32_t& instrumentFileDataOffsetOut)
{
    if (idx >= kSampleInstrumentsCount)
    {
        return false;
    }

    char instrumentToLoad[PATCH_SIZE];
    volatile int pathSize = sizeof(instrumentToLoad);

    snprintf(instrumentToLoad, pathSize, cWorkspaceInstrumentFileFormatNew, idx + 1);

    if (!fileSystem->exists(instrumentToLoad))
    {
        char instrumentToConvert[PATCH_SIZE];
        sprintf(instrumentToConvert, cWorkspaceInstrumentFileFormatOld, idx + 1);

        if (fileSystem->exists(instrumentToConvert))
        {
            fileSystem->rename(instrumentToConvert, instrumentToLoad);
        }
    }

    strInstrumentFile fileManagerInstrumentBuffer;
    uint32_t instrumentFileSize = fileSystem->getFileSize(instrumentToLoad);

    uint8_t loadStatus = fileTransfer.loadFileToMemory(instrumentToLoad,
                                                       (uint8_t*)&fileManagerInstrumentBuffer,
                                                       sizeof(strInstrumentFile),
                                                       fileWholeOnce);

    if (loadStatus == fileTransferEnd)
    {
        if (newFileManager.loadInstrumentFormFileStruct(&mtProject.instrument[idx],
                                                        &fileManagerInstrumentBuffer,
                                                        instrumentFileSize,
                                                        instrumentFileDataOffsetOut))
        {
            newFileManager.removeWavExtensionFromName(mtProject.instrument[idx].sample.file_name);
            mtProject.instrument[idx].isActive = 1;
            return true;
        }
    }

    memset(mtProject.instrument[idx].sample.file_name, 0, SAMPLE_NAME_SIZE);
    mtProject.instrument[idx].isActive = 0;
    return false;
}

//=================================================================================================
//=================================================================================================
__attribute__((noinline)) uint32_t WorkspaceProjectLoad::calcWorkspaceInstrumentsSize()
{
    char currentPatch[PATCH_SIZE];
    volatile int pathSize = sizeof(currentPatch);
    uint32_t size = 0;

    for (uint8_t i = 0; i < kSampleInstrumentsCount; i++)
    {
        snprintf(currentPatch, pathSize, cWorkspaceInstrumentFileFormatNew, i + 1);
        if (fileSystem->exists(currentPatch))
        {
            uint32_t fileSize = fileSystem->getFileSize(currentPatch);
            char backingPath[PATCH_SIZE];
            if (fileSize <= sizeof(strInstrumentFile) &&
                newFileManager.resolveProjectInstrumentPtiPath(i, backingPath, sizeof(backingPath)))
            {
                size += fileSystem->getFileSize(backingPath);
            }
            else
            {
                size += fileSize;
            }
        }
        else
        {
            snprintf(currentPatch, pathSize, cWorkspaceInstrumentFileFormatOld, i + 1);
            if (fileSystem->exists(currentPatch))
            {
                size += sizeof(strInstrumentFile);
            }

            snprintf(currentPatch, pathSize, cWorkspaceSamplesFilesFormat, i + 1);
            size += (2 * newFileManager.getWaveSizeIfValid(currentPatch)); // 2 steps = LOAD > SAVE
        }
    }
    return size;
}
