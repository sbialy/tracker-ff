#ifndef PTFX_PICKER_H_
#define PTFX_PICKER_H_

#include <stddef.h>
#include <stdint.h>

class FileSystem;

// The file picker of the sample editor effects: Load Effect (.ptfx files of the effects folder) and the file parameters of an
// effect (a .wav for Convolution Reverb and Cross-Mod). A flat, sorted list of one folder, shown a window at a time.
//
// This is the whole interface the sample editor uses. It holds no UI and no card walk of its own beyond the platform's directory
// walker, so another browser (the unified file browser of the IMX builds, when it exists there) can replace the implementation
// behind the same calls. The list has no length limit: a window of kLines entries is all that is kept in RAM, the next and the
// previous window are found by the sort key of the edge entry, one pass over the folder each.
class PtfxPicker
{
  public:
    static constexpr uint8_t kLines = 14;      // entries of one window, the lines of the list control
    static constexpr uint8_t kNameMax = 128;   // a longer name is not listed (a path is 255 characters at most)

    enum class Kind : uint8_t
    {
        kFile,
        kFolder,
        kParent, // "/..", only when folders are on and the folder is below the root
    };

    enum class Result : uint8_t
    {
        kNone,    // nothing selected, or the list is empty
        kFile,    // a file was chosen, its path is in the buffer
        kChanged, // a folder was entered, the window shows the new folder
    };

    // Starts a listing of dir. ext: ".ptfx", ".wav" (a name must end with it, case does not matter), "" lists every file.
    // folders: show the sub folders and a parent entry, up to the root. hide: a name this function accepts is not listed (nullptr: none).
    // false: no card, or the folder cannot be read (the list is then empty).
    static bool open(FileSystem* fs, const char* root, const char* dir, const char* ext, bool folders, bool (*hide)(const char* name));
    static void close();
    static bool isOpen();

    static const char* currentDir();
    static uint32_t total();                  // entries of the folder (files, folders and the parent entry)

    // the window
    static uint8_t lines();                   // entries in the window, 0 when the folder has nothing to list
    static char** names();                    // lines() display strings (a folder reads "name/")
    static uint8_t selected();                // line of the selection
    static Kind kindOf(uint8_t line);
    static const char* rawName(uint8_t line); // the name as on the card

    // moves the selection, a step past the edge of the window loads the next or the previous window
    static void move(int32_t delta);
    static void page(int32_t direction);      // +1 / -1: one window further or back
    static void home();                       // the first entry

    // File: the path of the selected file in out. Folder or parent: enters it. Else nothing happens.
    static Result activate(char* out, size_t cap);
    // path of the selected entry (a file or folder), false when nothing is selected
    static bool selectedPath(char* out, size_t cap);
    // goes up one folder (the parent entry without selecting it), false at the root
    static bool up();
};

// ---- the request interface of the sample editor (Tracker+ and Mini only, no file picker exists on the original)
//
// Everything the sample editor asks of a file browser is in this struct and the two calls below, nothing else. The planned IMX
// GlobalFileBrowser port (build/poly-ce11-filebrowser-imx-plan/REPORT.md) replaces the implementation of ptfxFilePickOpen() and
// needs no change in the callers.
struct PtfxPickRequest
{
    enum class Mode : uint8_t
    {
        kOpenFile, // choose one existing file
        kSaveName, // type a file name (reserved: not offered yet, ptfxFilePickOpen() refuses it)
    };

    Mode mode = Mode::kOpenFile;
    const char* title = "";          // shown in the title bar in front of the folder
    const char* ext = "";            // extension filter, ".wav" (case does not matter), "" lists every file
    const char* rootDir = "/";       // the browser never goes above this folder
    const char* startDir = nullptr;  // folder to start in, nullptr or a folder that is gone: rootDir
    bool folders = true;             // sub folders and a parent entry
    bool (*hide)(const char* name) = nullptr; // a name this accepts is not listed
    uint32_t contextKey = 0;         // handed back unchanged to both callbacks (the effect parameter, or kPickLoadEffect)
    void (*onConfirm)(uint32_t contextKey, const char* path) = nullptr; // a file was chosen, the browser is closed
    void (*onCancel)(uint32_t contextKey) = nullptr;                    // closed without a choice (may be nullptr)
};

static constexpr uint32_t kPickLoadEffect = 0xFFFFu; // contextKey of the Load Effect request, parameter indexes are 0..11

// true: the browser is open and owns the buttons until it calls onConfirm or onCancel. false: nothing opened (no card, no folder)
bool ptfxFilePickOpen(const PtfxPickRequest& request);
bool ptfxFilePickIsOpen();

#endif /* PTFX_PICKER_H_ */
