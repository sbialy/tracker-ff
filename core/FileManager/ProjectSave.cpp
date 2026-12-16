#ifdef FEATURE_PARTS
#include "parts.h"
#endif
#include "ProjectSave.h"
#include "fileReplace.h"
#include "fx34_io.h"
#include "mtFollowChord.h"
#include "ff_hooks.h"

#include "VoiceStreamManager.h"
#include "fileManager.h"
#include "fileManagerDefs.h"
#include "fileTransfer.h"

#if FILEMANAGER_HANDLE_SYNTH == 1
#include "Synth.h"
#endif

#include "log.h"

#include <algorithm>
#include <cstring>

#ifdef FEATURE_SYNTH_OPEN
#include "mainLoopScratch.h"
#endif

void ProjectSave::update()
{
    ProjectSaveStep nextStep = operationStep;

    switch (operationStep)
    {
        case ProjectSaveStep::initStep:
        {
            saveProjectInit();
            nextStep = ProjectSaveStep::copyProjectFile;
            break;
        }
        case ProjectSaveStep::copyProjectFile:
        {
            copyProject();
            nextStep = ProjectSaveStep::copyPatternFiles;
            break;
        }
        case ProjectSaveStep::copyPatternFiles:
        {
            if (copyPaterns(currentPattern))
            {
                currentPattern++;
                if (currentPattern > PATTERN_INDEX_MAX)
                {
                    nextStep = ProjectSaveStep::copyInstrumentFiles;
                }
            }
            break;
        }
        case ProjectSaveStep::copyInstrumentFiles:
        {
            if (copyInstruments(currentInstrument, copyStep))
            {
                currentInstrument++;
                copyStep = 0;
                if (currentInstrument >= kSampleInstrumentsCount)
                {
                    nextStep = ProjectSaveStep::finishStep;
                }
                instrumentsSizeCopied += fileTransfer.getBytesComplited();
                fileTransfer.clearBytesComplited();
            }
            break;
        }
        case ProjectSaveStep::finishStep:
        {
            saveProjectFinish();
            break;
        }
        default: operationError(); break;
    }

    operationStep = nextStep;
}

float ProjectSave::getProgress()
{
    float progress = 0;
    switch (operationStep)
    {
        case initStep:
        {
            progress = 0.1;
            break;
        }
        case copyProjectFile:
        {
            progress = 0.1;
            break;
        }
        case copyPatternFiles:
        {
            float patternsProgress = (currentPattern * 0.0004);
            progress = 0.1 + (patternsProgress < 0.1 ? patternsProgress : 0.1);
            break;
        }
        case copyInstrumentFiles:
        {
            float complited = instrumentsSizeCopied + fileTransfer.getBytesComplited();
            float memoryProgress =
              instrumentsSizeTotal > 0 ? ((float)complited / instrumentsSizeTotal * 0.8f) : 0;
            progress = 0.2 + memoryProgress;
            break;
        }
        default: break;
    }

    //     LOGF("Load op: %d, pr: %.2f | Done: %d / %d \n",
    //         operationStep,
    //         progress,
    //		 instrumentsSizeCopied,
    //		 instrumentsSizeTotal);

    return progress < 1.0f ? progress : 1.0f;
}

//=================================================================================================
//=================================================================================================
void ProjectSave::saveProjectInit()
{
    if (!newFileManager.createCurrentProjectFolderTree())
    {
        operationError();
        return;
    }

    char projectSavePath[PATCH_SIZE];
    volatile int pathSize = sizeof(projectSavePath);
    snprintf(projectSavePath,
             pathSize,
             cProjectsPatternsPathFormat,
             newFileManager.getCurrentProjectPath(),
             newFileManager.getCurrentProjectName());
    if (!fileSystem->exists(projectSavePath))
    {
        fileSystem->mkdir(0, projectSavePath);
    }

    snprintf(projectSavePath,
             pathSize,
             cProjectsInstrumentsPathFormat,
             newFileManager.getCurrentProjectPath(),
             newFileManager.getCurrentProjectName());
    clearExistingInstrumentList();
    if (!fileSystem->exists(projectSavePath))
    {
        fileSystem->mkdir(0, projectSavePath);
        isIncrementalSave = false;
    }
    else if (isIncrementalSave)
    {
        if (!listProjectExistingInstruments())
        {
            operationError(); // Astra 02: no inventory of the folder, so no slot may be removed or rewritten as a header only file
            return;
        }
    }
    else
    {
        fileSystem->removeOnlyDirFiles(projectSavePath);
    }

    snprintf(projectSavePath,
             pathSize,
             cProjectsSamplesPathFormat,
             newFileManager.getCurrentProjectPath(),
             newFileManager.getCurrentProjectName());
    if (fileSystem->exists(projectSavePath))
    {
        fileSystem->removeDirWithFiles(projectSavePath);
    }

    instrumentsSizeTotal = calcWorkspaceInstrumentsSize();
    instrumentsSizeCopied = 0;
    currentInstrument = 0;
    currentPattern = 1;
    copyStep = 0;
}

void ProjectSave::copyProject()
{
    char destProjectFilePath[PATCH_SIZE];
    volatile int pathSize = sizeof(destProjectFilePath);

    snprintf(destProjectFilePath,
             pathSize,
             cProjectFileInProjectsFormat,
             newFileManager.getCurrentProjectPath(),
             newFileManager.getCurrentProjectName());

    // the project's own project.mt through <file>.tmp and a rename (fileReplace.h): a failed copy keeps the one the folder had
    const char* const tmp = filereplace::tmpOf(destProjectFilePath);
    uint8_t loadStatus = tmp ? fileTransfer.copyFile(cProjectFileNameInWorkspace, tmp) : uint8_t(fileTransferError);

    if (loadStatus != fileTransferEnd || !filereplace::commitOn(fileSystem, tmp, destProjectFilePath))
    {
        if (tmp) fileSystem->remove(tmp);
        operationError();
    }
}

__attribute__((noinline)) bool ProjectSave::copyPaterns(int& idx)
{
    char srcPatternFilePath[PATCH_SIZE];
    char destPatternFilePath[PATCH_SIZE];
    volatile int pathSize = sizeof(srcPatternFilePath);
    uint8_t loadStatus = fileTransferIdle;

    while (idx <= PATTERN_INDEX_MAX &&
           (loadStatus == fileTransferIdle || loadStatus == fileTransferFileNoExist))
    {

        snprintf(srcPatternFilePath, pathSize, cWorkspacePatternFileFormat, idx);
        snprintf(destPatternFilePath,
                 pathSize,
                 cProjectsPatternFileFormat,
                 newFileManager.getCurrentProjectPath(),
                 newFileManager.getCurrentProjectName(),
                 idx);

        loadStatus = fileTransfer.copyFile(srcPatternFilePath, destPatternFilePath);

        if (loadStatus == fileTransferFileNoExist)
        {
            idx++;
        }
    }

    if (loadStatus == fileTransferEnd)
    {
        fx34io::copyFile(srcPatternFilePath, destPatternFilePath); // FX3 and FX4 of the pattern travel with it (the 4 FX switch)
    }

    if (loadStatus == fileTransferEnd)
    {
        return true;
    }
    else if (loadStatus == fileTransferFileNoExist)
    {
        return true;
    }
    else if (loadStatus >= fileTransferError)
    {
        operationError(); // a pattern the card did not copy: the save fails and says so (R2-11)
        return false;
    }

    return false;
}

__attribute__((noinline)) bool ProjectSave::copyInstruments(int idx, uint8_t& copyState)
{
    FF_SDRAM_NOINIT static char srcInstrFilePath[PATCH_SIZE];   // written by snprintf before each use
    FF_SDRAM_NOINIT static char destInstrFilePath[PATCH_SIZE];   // written by snprintf before each use

    if (copyState == 0)
    {
        volatile int pathSize = sizeof(srcInstrFilePath);
        char existingInstrFilePath[PATCH_SIZE] = { 0 };

        if (isIncrementalSave && existingInstrumentsList != nullptr &&
            existingInstrumentsList[idx] != nullptr)
        {
            snprintf(existingInstrFilePath,
                     pathSize,
                     cProjectsInstrumentFileFormatNew,
                     newFileManager.getCurrentProjectPath(),
                     newFileManager.getCurrentProjectName(),
                     idx + 1,
                     existingInstrumentsList[idx]);

            if (!fileSystem->exists(existingInstrFilePath))
            {
                snprintf(existingInstrFilePath,
                         pathSize,
                         cProjectsInstrumentFileFormatNewAlt,
                         newFileManager.getCurrentProjectPath(),
                         newFileManager.getCurrentProjectName(),
                         idx + 1,
                         existingInstrumentsList[idx]);
            }
        }

        if (isIncrementalSave)
        {
            char oldMtiPath[PATCH_SIZE];
            snprintf(oldMtiPath,
                     pathSize,
                     cProjectsInstrumentFileFormatOld,
                     newFileManager.getCurrentProjectPath(),
                     newFileManager.getCurrentProjectName(),
                     idx + 1);
            if (fileSystem->exists(oldMtiPath))
            {
                fileSystem->remove(oldMtiPath);
            }
        }

        if (mtProject.instrument[idx].isActive == 0)
        {
            if (newFileManager.isInstrumentNoSpace(idx))
            {
                return true; // Astra 01: not loaded for lack of sample memory, not deleted: the project keeps its file
            }
            if (existingInstrFilePath[0] != 0 && fileSystem->exists(existingInstrFilePath))
            {
                fileSystem->remove(existingInstrFilePath);
            }
            return true;
        }

        snprintf(srcInstrFilePath, pathSize, cWorkspaceInstrumentFileFormatNew, idx + 1);
        snprintf(destInstrFilePath,
                 pathSize,
                 cProjectsInstrumentFileFormatNew,
                 newFileManager.getCurrentProjectPath(),
                 newFileManager.getCurrentProjectName(),
                 idx + 1,
                 mtProject.instrument[idx].sample.file_name);

        uint32_t wsFileSize =
          fileSystem->exists(srcInstrFilePath) ? fileSystem->getFileSize(srcInstrFilePath) : 0;

        if (wsFileSize > sizeof(strInstrumentFile))
        {
            if (existingInstrFilePath[0] != 0 &&
                strcmp(existingInstrFilePath, destInstrFilePath) != 0 &&
                fileSystem->exists(existingInstrFilePath))
            {
                fileSystem->remove(existingInstrFilePath);
            }
            copyState = 1;
        }
        else
        {
            bool canUpdateHeaderInPlace = false;
            strInstrumentFile existingHeader;

            if (isIncrementalSave && existingInstrFilePath[0] != 0 &&
                fileSystem->exists(existingInstrFilePath) &&
                fileSystem->getFileSize(existingInstrFilePath) > sizeof(strInstrumentFile))
            {
                memset(&existingHeader, 0, sizeof(existingHeader));
                uint8_t hdrLoadStatus = fileTransfer.loadFileToMemory(existingInstrFilePath,
                                                                      (uint8_t*)&existingHeader,
                                                                      sizeof(strInstrumentFile),
                                                                      fileWholeOnce);
                if (hdrLoadStatus != fileTransferEnd)
                {
                    operationError(); // Astra 02: an unread header is no proof the file can go, it may hold the only PCM
                    return false;
                }
                if (hdrLoadStatus == fileTransferEnd &&
                    existingHeader.instrumentDataAndHeader.instrHeader.id_file[0] == 'T' &&
                    existingHeader.instrumentDataAndHeader.instrHeader.id_file[1] == 'I' &&
                    existingHeader.instrumentDataAndHeader.instrHeader.size ==
                      sizeof(strInstrument))
                {
                    canUpdateHeaderInPlace = true;
                }
            }

            if (canUpdateHeaderInPlace)
            {
                if (strcmp(existingInstrFilePath, destInstrFilePath) != 0)
                {
                    if (fileSystem->exists(destInstrFilePath))
                    {
                        fileSystem->remove(destInstrFilePath);
                    }
                    fileSystem->rename(existingInstrFilePath, destInstrFilePath);
                }

                strInstrumentFile newHeader;
                memset(&newHeader, 0, sizeof(newHeader));
                bool hasWsHeader = false;
                if (wsFileSize == sizeof(strInstrumentFile))
                {
                    if (fileTransfer.loadFileToMemory(srcInstrFilePath,
                                                      (uint8_t*)&newHeader,
                                                      sizeof(strInstrumentFile),
                                                      fileWholeOnce) == fileTransferEnd)
                    {
                        hasWsHeader = true;
                    }
                }
                if (!hasWsHeader)
                {
                    newFileManager.writeInstrumentToFileStruct(&mtProject.instrument[idx],
                                                               &newHeader);
                }

                if (memcmp(&existingHeader, &newHeader, sizeof(strInstrumentFile)) != 0)
                {
                    uint32_t outFileSize = 0;
                    uint8_t saveStatus = fileTransfer.saveInstrumentStructToInstrumentFile(
                      (uint8_t*)&newHeader,
                      sizeof(strInstrumentFile),
                      destInstrFilePath,
                      &outFileSize);
                    if (saveStatus >= fileTransferError)
                    {
                        operationError();
                        return false;
                    }
                }

                instrumentsSizeCopied += sizeof(strInstrumentFile);
                return true;
            }
            else
            {
                const char* streamPath = mtProject.sampleMemory[idx].isStreamed ? voiceStreamManager.getInstrumentStreamPath(idx) : nullptr;
                if (streamPath && (strcmp(streamPath, destInstrFilePath) == 0 ||
                                   (existingInstrFilePath[0] != 0 && strcmp(streamPath, existingInstrFilePath) == 0)))
                {
                    operationError(); // Astra 02: the file the sample streams from is never removed for a header only copy
                    return false;
                }
                if (existingInstrFilePath[0] != 0 && fileSystem->exists(existingInstrFilePath))
                {
                    fileSystem->remove(existingInstrFilePath);
                }
                if (fileSystem->exists(destInstrFilePath))
                {
                    fileSystem->remove(destInstrFilePath);
                }

                strInstrumentFile newHeader;
                newFileManager.writeInstrumentToFileStruct(&mtProject.instrument[idx], &newHeader);

                uint32_t outFileSize = 0;
                uint8_t saveStatus = fileTransfer.saveInstrumentStructToInstrumentFile(
                  (uint8_t*)&newHeader, sizeof(strInstrumentFile), destInstrFilePath, &outFileSize);
                if (saveStatus != fileTransferEnd)
                {
                    operationError();
                    return false;
                }

                if (wsFileSize < sizeof(strInstrumentFile))
                {
                    fileTransfer.saveInstrumentStructToInstrumentFile(
                      (uint8_t*)&newHeader,
                      sizeof(strInstrumentFile),
                      srcInstrFilePath,
                      &outFileSize);
                }

                instrumentsSizeCopied += sizeof(strInstrumentFile);
                copyState = 2;
            }
        }
    }

    if (copyState == 1)
    {
        uint8_t loadStatus = fileTransfer.copyFile(srcInstrFilePath, destInstrFilePath);

        if (loadStatus == fileTransferEnd)
        {
            return true;
        }
        else if (loadStatus == fileTransferFileNoExist)
        {
            return true;
        }
        else if (loadStatus >= fileTransferError)
        {
            operationError();
        }
        return false;
    }

    if (copyState == 2)
    {
        uint32_t dataSizeBytes = mtProject.instrument[idx].sample.length *
                                 (newFileManager.isInstrumentStereo(idx) ? 4 : 2);

        if (mtProject.sampleMemory[idx].isStreamed)
        {
            const char* streamSrcPath = voiceStreamManager.getInstrumentStreamPath(idx);
            if (streamSrcPath && streamSrcPath[0] != 0 &&
                strcmp(streamSrcPath, destInstrFilePath) != 0 &&
                fileSystem->exists(streamSrcPath))
            {
                auto [srcOpen, srcHandle] =
                  fileSystem->openFile(streamSrcPath, FileSystem::FileOpenMode::kRead);
                bool copied = false; // R2-11: a sample the card did not copy fails the save, the stream stays on its source
                if (srcOpen)
                {
                    auto [dstOpen, dstHandle] =
                      fileSystem->openFile(destInstrFilePath, FileSystem::FileOpenMode::kWriteOpen);
                    if (dstOpen)
                    {
                        fileSystem->seekFile(mtProject.sampleMemory[idx].fileDataOffset, srcHandle);
                        fileSystem->seekFile(sizeof(strInstrumentFile), dstHandle);

#ifdef FEATURE_SYNTH_OPEN
                        // Copy chunk off the stack (mainLoopScratch.h): main loop only, the loop calls nothing
                        // but readFile and writeFile, so no other scratch user can run while it is live.
                        constexpr uint32_t kCopyChunk = 4096;
                        static_assert(kMainLoopScratchSize >= kCopyChunk, "copy chunk must fit the scratch");
                        uint8_t* const copyBuf = g_mainLoopScratch;
#else
                        uint8_t copyBuf[4096];
                        constexpr uint32_t kCopyChunk = sizeof(copyBuf);
#endif
                        uint32_t remaining = dataSizeBytes;
                        while (remaining > 0)
                        {
                            uint32_t toRead = std::min<uint32_t>(remaining, kCopyChunk);
                            int32_t bytesRead = fileSystem->readFile(copyBuf, toRead, srcHandle);
                            if (bytesRead <= 0)
                            {
                                break;
                            }
                            int32_t bytesWritten =
                              fileSystem->writeFile(copyBuf, bytesRead, dstHandle);
                            if (bytesWritten != bytesRead)
                            {
                                break;
                            }
                            remaining -= static_cast<uint32_t>(bytesRead);
                        }
                        copied = remaining == 0;
                        fileSystem->closeFile(dstHandle);
                    }
                    fileSystem->closeFile(srcHandle);
                }
                if (!copied)
                {
                    operationError();
                    return false;
                }
                voiceStreamManager.setupInstrumentStream(idx,
                                                         destInstrFilePath,
                                                         sizeof(strInstrumentFile),
                                                         mtProject.instrument[idx].sample.length,
                                                         newFileManager.isInstrumentStereo(idx));
            }
            instrumentsSizeCopied += dataSizeBytes;
            return true;
        }

        uint8_t* dataSourceAddress = (uint8_t*)mtProject.instrument[idx].sample.address;

        uint8_t saveStatus = fileTransfer.saveSampleRawDataToFile(
          dataSourceAddress, dataSizeBytes, destInstrFilePath, sizeof(strInstrumentFile));

        if (saveStatus == fileTransferEnd)
        {
            return true;
        }
        else if (saveStatus >= fileTransferError)
        {
            operationError();
        }
        return false;
    }

    return false;
}

void ProjectSave::saveProjectFinish()
{
    clearExistingInstrumentList();
    //------------ patterns metadata
    char destFilePath[PATCH_SIZE];
    volatile int pathSize = sizeof(destFilePath);

    snprintf(destFilePath,
             pathSize,
             cProjectsPatternsMetadataFileFormat,
             newFileManager.getCurrentProjectPath(),
             newFileManager.getCurrentProjectName());

    newFileManager.getPatternsMetadata()->copyPatternsMetadata(cWorkspacePatternsMetadataFilePath,
                                                               destFilePath);
    //------------ synth patches

#if FILEMANAGER_HANDLE_SYNTH == 1
    snprintf(destFilePath,
             pathSize,
             cProjectsPathFormat,
             newFileManager.getCurrentProjectPath(),
             newFileManager.getCurrentProjectName());

    if (!ffHookProjectSaveAs(cWorkspacePath, destFilePath)) // the project sidecars follow the project (removed when it has none)
    {
        mtProject.values.projectNotSavedFlag |= 1; // the project folder lacks the current FF settings: as the patches below
        operationError();
        return;
    }
#ifdef FEATURE_SYNTH_OPEN
    if (!newFileManager.getSynth()->copyWorkspacePatches(cWorkspacePath, destFilePath))
    {
        mtProject.values.projectNotSavedFlag |= 1; // the patch files in the project folder are not all current
        operationError();
        return;
    }
#else
    if (!newFileManager.getSynth()->copyWorkspacePatches(cWorkspacePath, destFilePath))
    {
        mtProject.values.projectNotSavedFlag |= 1; // finding 9: a patch the card did not take fails the Tracker+ and Mini save as well
        operationError();
        return;
    }
#endif
#endif

    //-----------------------------------

    mtProject.values.projectNotSavedFlag = 0;

    newFileManager.setStatus(fmSaveEnd);
    newFileManager.setCurrentOperation(fmNoOperation);
}

//=================================================================================================
//=================================================================================================
bool ProjectSave::saveProject(char* projectPathToSave, char* projectNameToSave)
{
    if (newFileManager.getStatus() != fmIdle)
    {
        return false;
    }
    if (newFileManager.getCurrentOperation() != fmNoOperation)
    {
        return false;
    }

    bool hadSavedBackingProject =
      (mtProject.values.projectNotSavedFlag & 2) == 0 &&
      newFileManager.getCurrentProjectName()[0] != 0 &&
      newFileManager.projectExist(newFileManager.getCurrentProjectPath(),
                                  newFileManager.getCurrentProjectName());

    // zmien nazwe otwartego projektu w pamieci i w workspace
    if (projectNameToSave != nullptr && projectPathToSave != nullptr)
    {
        if (projectNameToSave[0] == 0)
        {
            return false;
        }
        if (!projectFolderFits(projectPathToSave, projectNameToSave))
        {
            return false; // nothing written, the open project keeps its name and folder (the Save As page says why)
        }

        isIncrementalSave =
          hadSavedBackingProject &&
          strcmp(projectPathToSave, newFileManager.getCurrentProjectPath()) == 0 &&
          strcmp(projectNameToSave, newFileManager.getCurrentProjectName()) == 0;

        newFileManager.addCurrentProjectToRecentList();

        strncpy(newFileManager.getCurrentProjectPath(), projectPathToSave, PATCH_SIZE);
        strncpy(newFileManager.getCurrentProjectName(), projectNameToSave, PROJECT_NAME_SIZE);
        newFileManager.getCurrentProjectPath()[PATCH_SIZE - 1] = 0;
        newFileManager.getCurrentProjectName()[PROJECT_NAME_SIZE - 1] = 0;
    }
    else if (projectNameToSave == nullptr && projectPathToSave == nullptr)
    {
        if (!projectFolderFits(newFileManager.getCurrentProjectPath(), newFileManager.getCurrentProjectName()))
        {
            return false; // a project opened from a folder too deep for its files (made on a card reader): not written under cut names
        }
        isIncrementalSave = hadSavedBackingProject;
    }
    else
    {
        return false;
    }

    if (newFileManager.getCurrentProjectName()[0] == 0)
    {
        return false;
    }

    newFileManager.setStatus(fmSavingProjectToProjects);
    operationStep = ProjectSaveStep::initStep;

    // force save project file with new name
    newFileManager.setProjectStructChanged();
    if (newFileManager.saveProjectToWorkspace(false))
    {
        newFileManager.setStatus(fmSavingProjectToProjects);
        return true;
    }

    newFileManager.setStatus(fmSavingProjectToProjects);
    newFileManager.setCurrentOperation(fmCopyWorkspaceToProjects);
    return true;
}

//=================================================================================================
//=================================================================================================
__attribute__((noinline)) bool ProjectSave::listProjectExistingInstruments()
{
    clearExistingInstrumentList();

    existingInstrumentsList = new char*[kSampleInstrumentsCount];
    for (int idx = 0; idx < kSampleInstrumentsCount; idx++)
    {
        existingInstrumentsList[idx] = nullptr;
    }

    existingInstrumentsSizeOut = 0;
    char projectInstrumentPath[PATCH_SIZE];
    volatile int pathSize = sizeof(projectInstrumentPath);

    snprintf(projectInstrumentPath,
             pathSize,
             cProjectsInstrumentsPathFormat,
             newFileManager.getCurrentProjectPath(),
             newFileManager.getCurrentProjectName());

    int instrumentsFound = fileSystem->createInstrumentsList(projectInstrumentPath,
                                                             existingInstrumentsList,
                                                             kSampleInstrumentsCount,
                                                             &existingInstrumentsSizeOut);

    if (instrumentsFound == FileSystem::kListError)
    {
        clearExistingInstrumentList();
        return false;
    }
    return true;
}

void ProjectSave::clearExistingInstrumentList()
{
    if (existingInstrumentsList != nullptr)
    {
        for (int idx = 0; idx < kSampleInstrumentsCount; idx++)
        {
            if (existingInstrumentsList[idx] != nullptr)
            {
                delete[] existingInstrumentsList[idx];
                existingInstrumentsList[idx] = nullptr;
            }
        }

        delete[] existingInstrumentsList;
        existingInstrumentsList = nullptr;
    }
}

void ProjectSave::operationError()
{
    clearExistingInstrumentList();
    stopOperationWithError(fmSaveError);
}

__attribute__((noinline)) uint32_t ProjectSave::calcWorkspaceInstrumentsSize()
{
    char currentPatch[PATCH_SIZE];
    int32_t size = 0;

    for (uint8_t i = 0; i < kSampleInstrumentsCount; i++)
    {
        if (mtProject.instrument[i].isActive == 0)
        {
            continue;
        }

        snprintf(currentPatch, PATCH_SIZE, cWorkspaceInstrumentFileFormatNew, i + 1);
        uint32_t wsSize =
          fileSystem->exists(currentPatch) ? fileSystem->getFileSize(currentPatch) : 0;

        if (wsSize > sizeof(strInstrumentFile))
        {
            size += wsSize;
        }
        else if (isIncrementalSave && existingInstrumentsList != nullptr &&
                 existingInstrumentsList[i] != nullptr)
        {
            size += sizeof(strInstrumentFile);
        }
        else
        {
            size += sizeof(strInstrumentFile) + newFileManager.getSampleMemorySize(i, i);
        }
    }

    return size > 0 ? size : 0;
}

//=================================================================================================
//=================================================================================================
