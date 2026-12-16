#include "ConfigManagerImpl.h"
#include "CardLayout.h"
#include "FileSystemImpl.h"
#include "config.h"
#include "polyassert.h"
#include <string.h>

void ConfigManagerImpl::init(FileSystem* fileSystem)
{
    this->fileSystem = fileSystem;
}

bool ConfigManagerImpl::readData(int address, void* data, int size)
{
    assert(fileSystem);

    // <system root>/FF/trackerConfig, else the old /trackerConfig (CardLayout.h). CE's own <root>/trackerConfig is a different struct
    char path[40];
    cardlayout::configPath(fileSystem, path, sizeof path);
    if (!fileSystem->exists(path))
    {
        return false;
    }

    auto openFileInfo = fileSystem->openFile(path);
    auto isOpen = std::get<0>(openFileInfo);
    auto file = std::get<1>(openFileInfo);

    if (isOpen)
    {
        fileSystem->seekFile(address, file);
        fileSystem->readFile(data, size, file);
        fileSystem->closeFile(file);
        return true;
    }

    return false;
}

void ConfigManagerImpl::writeData(int address, void* data, int size)
{
    assert(fileSystem);

    // the file that is read, so a settings file is never split over two places. A first file goes to <system root>/FF when the root exists
    char path[40];
    cardlayout::configPath(fileSystem, path, sizeof path);
    if (!fileSystem->exists(path))
    {
        char* slash = strrchr(path, '/');
        if (slash != path)
        {
            *slash = '\0';
            fileSystem->mkdir(0, path);
            *slash = '/';
        }
    }

    auto openFileInfo = fileSystem->openFile(path, FileSystem::FileOpenMode::kWriteOpen);
    auto isOpen = std::get<0>(openFileInfo);
    auto file = std::get<1>(openFileInfo);

    if (isOpen)
    {
        fileSystem->seekFile(address, file);
        fileSystem->writeFile(data, size, file);
        fileSystem->closeFile(file);
    }
}
