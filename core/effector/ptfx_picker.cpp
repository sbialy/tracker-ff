#include "ptfx_picker.h"
#include "Platform.h"
#include "config.h"

#include <cr_section_macros.h>
#include <cstdio>
#include <cstring>
#include <strings.h>

namespace
{
constexpr uint8_t kLines = PtfxPicker::kLines;
constexpr uint8_t kNameMax = PtfxPicker::kNameMax;

struct Item
{
    char raw[kNameMax];
    char shown[kNameMax + 2];
    PtfxPicker::Kind kind;
};

__NOINIT(EXTERNAL_RAM) Item s_items[kLines];
__NOINIT(EXTERNAL_RAM) char* s_shownPtrs[kLines];
__NOINIT(EXTERNAL_RAM) char s_dir[kMaxFilePathLen + 1];
__NOINIT(EXTERNAL_RAM) char s_root[kMaxFilePathLen + 1];
__NOINIT(EXTERNAL_RAM) char s_ext[8];
// scratch of the window search and the walk: static, the UI stack of the original has no room for 4 KB
__NOINIT(EXTERNAL_RAM) Item s_found[kLines];
__NOINIT(EXTERNAL_RAM) Item s_edge;
__NOINIT(EXTERNAL_RAM) char s_walkName[256];
__NOINIT(EXTERNAL_RAM) char s_pathTmp[kMaxFilePathLen + 1];

FileSystem* s_fs = nullptr;
bool s_open = false;
bool s_folders = false;
bool (*s_hide)(const char*) = nullptr;
uint8_t s_count = 0;
uint8_t s_sel = 0;
uint32_t s_total = 0;

// order: parent, folders, files. Inside a rank names compare without case, then with it (two names that differ in case stay apart)
int rank(PtfxPicker::Kind k)
{
    return k == PtfxPicker::Kind::kParent ? 0 : (k == PtfxPicker::Kind::kFolder ? 1 : 2);
}

int compare(PtfxPicker::Kind ka, const char* a, PtfxPicker::Kind kb, const char* b)
{
    int d = rank(ka) - rank(kb);
    if (d != 0)
        return d;
    d = strcasecmp(a, b);
    return d != 0 ? d : strcmp(a, b);
}

bool atRoot()
{
    return strcmp(s_dir, s_root) == 0;
}

bool hasExt(const char* name)
{
    if (s_ext[0] == '\0')
        return true;
    size_t n = strlen(name), e = strlen(s_ext);
    return n > e && strcasecmp(name + n - e, s_ext) == 0;
}

void fillShown(Item& it)
{
    if (it.kind == PtfxPicker::Kind::kParent)
        snprintf(it.shown, sizeof(it.shown), "/..");
    else if (it.kind == PtfxPicker::Kind::kFolder)
        snprintf(it.shown, sizeof(it.shown), "%s/", it.raw);
    else
        snprintf(it.shown, sizeof(it.shown), "%s", it.raw);
}

// one walk of the folder, each listable entry goes to visit(kind, name)
template <class F>
bool walk(F visit)
{
    if (!s_fs)
        return false;
    if (s_folders && !atRoot())
        visit(PtfxPicker::Kind::kParent, "..");
    if (!s_fs->nesDir_open(s_dir))
        return false;
    char* name = s_walkName;
    uint8_t isDir = 0, isHid = 0;
    uint32_t size = 0;
    while (s_fs->nesDir_readItem(name, &isDir, &isHid, &size))
    {
        name[255] = '\0';
        if (isHid || name[0] == '\0' || name[0] == '.' || strlen(name) >= kNameMax)
            continue;
        if (isDir)
        {
            if (s_folders)
                visit(PtfxPicker::Kind::kFolder, name);
            continue;
        }
        if (!hasExt(name) || (s_hide && s_hide(name)))
            continue;
        visit(PtfxPicker::Kind::kFile, name);
    }
    s_fs->nesDir_close();
    return true;
}

// the kLines smallest entries after `after` (nullptr: from the start), or the kLines largest before `before`, in ascending order
bool loadWindow(const Item* edge, bool forward)
{
    Item* found = s_found;
    uint8_t n = 0;
    Item& copyEdge = s_edge;
    if (edge)
        memcpy(&copyEdge, edge, sizeof(copyEdge));

    walk([&](PtfxPicker::Kind kind, const char* name) {
        if (edge)
        {
            int c = compare(kind, name, copyEdge.kind, copyEdge.raw);
            if (forward ? c <= 0 : c >= 0)
                return;
        }
        // keep the best kLines candidates sorted ascending: forward keeps the smallest, backward the largest
        if (n == kLines)
        {
            int c = forward ? compare(kind, name, found[n - 1].kind, found[n - 1].raw)
                            : compare(kind, name, found[0].kind, found[0].raw);
            if (forward ? c >= 0 : c <= 0)
                return;
        }
        uint8_t pos = 0;
        while (pos < n && compare(found[pos].kind, found[pos].raw, kind, name) < 0)
            pos++;
        uint8_t last = (n == kLines) ? n - 1 : n;
        if (n == kLines && !forward)
        {
            // dropping the smallest: shift left, the new entry goes in at pos - 1
            if (pos == 0)
                return;
            for (uint8_t i = 0; i + 1 < pos; i++)
                found[i] = found[i + 1];
            pos--;
            found[pos].kind = kind;
            snprintf(found[pos].raw, sizeof(found[pos].raw), "%s", name);
            return;
        }
        for (uint8_t i = last; i > pos; i--)
            found[i] = found[i - 1];
        found[pos].kind = kind;
        snprintf(found[pos].raw, sizeof(found[pos].raw), "%s", name);
        if (n < kLines)
            n++;
    });

    if (n == 0)
        return false; // nothing beyond the edge: the window stays
    for (uint8_t i = 0; i < n; i++)
    {
        memcpy(&s_items[i], &found[i], sizeof(Item));
        fillShown(s_items[i]);
        s_shownPtrs[i] = s_items[i].shown;
    }
    s_count = n;
    return true;
}

void startWindow()
{
    s_count = 0;
    s_sel = 0;
    loadWindow(nullptr, true);
}

bool joinPath(char* out, size_t cap, const char* dir, const char* name)
{
    int n = snprintf(out, cap, "%s%s%s", dir, (dir[0] != '\0' && dir[strlen(dir) - 1] == '/') ? "" : "/", name);
    return n > 0 && static_cast<size_t>(n) < cap;
}
} // namespace

bool PtfxPicker::open(FileSystem* fs, const char* root, const char* dir, const char* ext, bool folders, bool (*hide)(const char*))
{
    s_open = true;
    s_fs = fs;
    s_folders = folders;
    s_hide = hide;
    s_count = 0;
    s_sel = 0;
    s_total = 0;
    snprintf(s_root, sizeof(s_root), "%s", (root && root[0]) ? root : "/");
    snprintf(s_dir, sizeof(s_dir), "%s", (dir && dir[0]) ? dir : s_root);
    // a trailing slash is not part of the folder name (the root stays "/")
    size_t dl = strlen(s_dir);
    while (dl > 1 && s_dir[dl - 1] == '/')
        s_dir[--dl] = '\0';
    dl = strlen(s_root);
    while (dl > 1 && s_root[dl - 1] == '/')
        s_root[--dl] = '\0';
    snprintf(s_ext, sizeof(s_ext), "%s", ext ? ext : "");

    if (!fs || !fs->isSdCardInserted())
        return false;
    bool ok = walk([&](Kind, const char*) { s_total++; });
    startWindow();
    return ok;
}

void PtfxPicker::close()
{
    s_open = false;
    s_count = 0;
    s_total = 0;
    s_fs = nullptr;
}

bool PtfxPicker::isOpen()
{
    return s_open;
}

const char* PtfxPicker::currentDir()
{
    return s_dir;
}

uint32_t PtfxPicker::total()
{
    return s_total;
}

uint8_t PtfxPicker::lines()
{
    return s_count;
}

char** PtfxPicker::names()
{
    return s_shownPtrs;
}

uint8_t PtfxPicker::selected()
{
    return s_sel;
}

PtfxPicker::Kind PtfxPicker::kindOf(uint8_t line)
{
    return line < s_count ? s_items[line].kind : Kind::kFile;
}

const char* PtfxPicker::rawName(uint8_t line)
{
    return line < s_count ? s_items[line].raw : "";
}

void PtfxPicker::move(int32_t delta)
{
    if (s_count == 0 || delta == 0)
        return;
    while (delta > 0)
    {
        if (s_sel + 1 < s_count)
            s_sel++;
        else
        {
            Item edge; // one Item (260 B) on the stack: loadWindow reuses s_edge for its own copy
            memcpy(&edge, &s_items[s_count - 1], sizeof(edge));
            if (!loadWindow(&edge, true))
                break; // the end of the folder
            s_sel = 0;
        }
        delta--;
    }
    while (delta < 0)
    {
        if (s_sel > 0)
            s_sel--;
        else
        {
            Item edge;
            memcpy(&edge, &s_items[0], sizeof(edge));
            if (!loadWindow(&edge, false))
                break; // the start of the folder
            s_sel = s_count - 1;
        }
        delta++;
    }
}

void PtfxPicker::page(int32_t direction)
{
    if (s_count == 0)
        return;
    if (direction > 0)
    {
        s_sel = s_count - 1;
        move(1);
    }
    else
    {
        s_sel = 0;
        move(-1);
    }
}

void PtfxPicker::home()
{
    startWindow();
}

bool PtfxPicker::selectedPath(char* out, size_t cap)
{
    if (s_sel >= s_count || !out || cap == 0)
        return false;
    const Item& it = s_items[s_sel];
    if (it.kind == Kind::kParent)
        return false;
    return joinPath(out, cap, s_dir, it.raw);
}

bool PtfxPicker::up()
{
    if (!s_folders || atRoot())
        return false;
    char* slash = strrchr(s_dir, '/');
    if (!slash)
        return false;
    if (slash == s_dir)
        s_dir[1] = '\0';
    else
        *slash = '\0';
    // never above the root
    if (strncmp(s_dir, s_root, strlen(s_root)) != 0)
        snprintf(s_dir, sizeof(s_dir), "%s", s_root);
    startWindow();
    return true;
}

PtfxPicker::Result PtfxPicker::activate(char* out, size_t cap)
{
    if (s_sel >= s_count)
        return Result::kNone;
    const Item& it = s_items[s_sel];
    if (it.kind == Kind::kParent)
        return up() ? Result::kChanged : Result::kNone;
    if (it.kind == Kind::kFolder)
    {
        if (!joinPath(s_pathTmp, sizeof(s_pathTmp), s_dir, it.raw))
            return Result::kNone;
        memcpy(s_dir, s_pathTmp, sizeof(s_dir));
        startWindow();
        return Result::kChanged;
    }
    return selectedPath(out, cap) ? Result::kFile : Result::kNone;
}
