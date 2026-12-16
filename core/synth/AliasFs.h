#pragma once
// Engine id alias on the read side of the patch file systems (design ~/prj/poly/build/poly-engine-id-design-1211/DESIGN.md, PR-4). A .patch from tracker-ce
// (the factory OXIDE presets carry `08 64`) or OpenTracker 3 (D-Type is `08 82 01`) names an engine id that is not ours. This wrapper sits between the
// patch stores and the FileSystemAdapter on every target (OG: our OpenPatchStore, Tracker+ and Mini: the closed library's store, which reads through the
// same FileSystem) and serves such a file with the first field changed to the id of our engine: the logical stream is `08 <new id>` and then the file from
// its old head on (synth-open/engine_alias.h Splice). The file on the card is never touched and a write is never changed: a save of an aliased patch
// writes our id through the store's normal path, so the card changes only when the user saves.
// Why a stream and not a buffer: the closed library reads a patch with sequential reads to a short read of 0 and never seeks or asks for a size
// (plus_synth T-I3, synth-open/tools/plus_synth/alias_guest_test.py), so a head that grows by one byte loses nothing and no 8 KiB copy is needed.
// Header only (no new object in any makefile), about 40 B of state in the object (heap), nothing in SRAM.
#ifdef FEATURE_SYNTH
#include "PolySynth/FileSystem.h"
#include "lib_span_abi.h"
#include "../../synth-open/engine_alias.h"

#include <cstring>
#include <memory>
#include <string>

class AliasFs : public polysynth::FileSystem
{
  public:
    // The engines of this unit now (a plugin engine can come after boot, so the catalog is asked on each file). nullptr: no aliasing at all
    using CatalogFn = enginealias::Catalog (*)();
    // folders: the first path component is the engine folder (Patches/<ENGINE>/<name>.patch), else the file has no hint (Workspace/<p>.patch)
    AliasFs(std::unique_ptr<polysynth::FileSystem> inner, CatalogFn catalog, bool folders) : inner_(std::move(inner)), catalog_(catalog), folders_(folders) {}

    std::vector<std::string_view> listFiles(const std::string& path, std::function<bool(const ::std::string& name)> matcher, tiny_optional<int> maxFiles) override
    {
        return inner_->listFiles(path, std::move(matcher), maxFiles);
    }

    std::optional<FileHandle> open(const std::string& path, OpenOptions options) override
    {
        auto h = inner_->open(path, options);
        if (!h || (static_cast<int>(options) & static_cast<int>(OpenOptions::kWrite)) || active_ || !catalog_ || !isPatch(path))
        {
            return h;
        }
        // nothing is read for a file that the fast path keeps: a head of at most 4 bytes, one seek back
        uint8_t head[enginealias::kHeadMax];
        const int got = inner_->read(*h, mk(head, sizeof head));
        int oldLen = 0;
        const int id = got >= 2 ? enginealias::parseHead(head, got, oldLen) : -1;
        if (id < 0)
        {
            rewind(*h, got);
            return h;
        }
        const enginealias::Catalog cat = catalog_();
        char hintBuf[24];
        const char* hint = folderOf(path, hintBuf, sizeof hintBuf);
        int to = enginealias::resolve(id, hint, -1, cat);
        if (to == enginealias::kNeedCount)
        {
            // the answer depends on the parameter count: one streaming pass (64 B window), then back to the start
            rewind(*h, got);
            int n = countFile(*h);
            if (n < 0)
            {
                inner_->close(*h);
                return inner_->open(path, options);
            }
            const int again = inner_->read(*h, mk(head, sizeof head));
            if (again != got)
            {
                inner_->close(*h);
                return inner_->open(path, options);
            }
            to = enginealias::resolve(id, hint, n, cat);
        }
        uint8_t nh[enginealias::kHeadMax];
        const int nl = to >= 0 && to != id ? enginealias::makeHead(to, nh) : 0;
        if (nl == 0)
        {
            rewind(*h, got);
            return h;
        }
        Src src{ inner_.get(), *h };
        if (!splice_.begin(src, got, oldLen, nh, nl))
        {
            inner_->close(*h);
            return inner_->open(path, options);   // a seek the card refused: the file as it is
        }
        active_ = true;
        activeH_ = *h;
        return h;
    }

    void close(FileHandle file) override
    {
        if (active_ && file == activeH_)
        {
            active_ = false;
        }
        inner_->close(file);
    }
    bool write(FileHandle file, std::span<const uint8_t> data) override { return inner_->write(file, data); }
    int32_t read(FileHandle file, std::span<uint8_t> buf) override
    {
        if (!active_ || file != activeH_)
        {
            return inner_->read(file, buf);
        }
        POLYSYNTH_FROM_LIBSPAN(buf)   // called by the GCC 10.3 lib, lib_span_abi.h
        Src src{ inner_.get(), file };
        return splice_.read(src, buf.data(), int(buf.size()));
    }
    bool seek(FileHandle file, int offset) override
    {
        if (!active_ || file != activeH_)
        {
            return inner_->seek(file, offset);
        }
        Src src{ inner_.get(), file };
        return splice_.seekCur(src, offset);
    }
    void createFolder(const std::string& path) override { inner_->createFolder(path); }
#ifdef FEATURE_SYNTH_OPEN
    Presence presence(const std::string& path) override { return inner_->presence(path); }
    bool replace(const std::string& from, const std::string& to) override { return inner_->replace(from, to); }
    bool remove(const std::string& path) override { return inner_->remove(path); }
#endif

    bool aliasActive() const { return active_; }   // host test: a rewrite is serving the open file

  private:
    // a span the closed library would build (lib_span_abi.h: {size, ptr} in its layout on the IMX images), for a call into the inner file system
    static std::span<uint8_t> mk(uint8_t* p, size_t n)
    {
#if defined(POLYSYNTH_SPAN_SWAP)
        return std::span<uint8_t>(reinterpret_cast<uint8_t*>(n), reinterpret_cast<size_t>(p));
#else
        return std::span<uint8_t>(p, n);
#endif
    }
    struct Src
    {
        polysynth::FileSystem* fs;
        FileHandle h;
        int read(uint8_t* p, int n) { return fs->read(h, mk(p, size_t(n))); }
        bool seekCur(int off) { return fs->seek(h, off); }
    };
    // 64 byte window over the file for the parameter walker, counts what it pulled so the position can go back
    struct Window
    {
        polysynth::FileSystem* fs;
        FileHandle h;
        uint8_t buf[64];
        int pos = 0, len = 0, pulled = 0;
        int read(uint8_t* p, int n)
        {
            int done = 0;
            while (done < n)
            {
                if (pos == len)
                {
                    const int g = fs->read(h, mk(buf, sizeof buf));
                    if (g <= 0) return done ? done : g;
                    pos = 0;
                    len = g;
                    pulled += g;
                }
                const int k = len - pos < n - done ? len - pos : n - done;
                std::memcpy(p + done, buf + pos, size_t(k));
                pos += k;
                done += k;
            }
            return done;
        }
    };
    int countFile(FileHandle h)
    {
        Window w{ inner_.get(), h, {}, 0, 0, 0 };
        const int n = enginealias::countParams(w, 8192);
        // the window may hold bytes past the walker: the position is `pulled`, back to 0 in one relative seek
        return inner_->seek(h, -w.pulled) ? n : -1;
    }
    void rewind(FileHandle h, int got)
    {
        if (got > 0 && !inner_->seek(h, -got))
        {
            // the card refused a seek back by a few bytes: nothing sensible is left to do for this handle, the store sees a short file and refuses it
        }
    }
    static bool isPatch(const std::string& path)
    {
        const size_t n = path.size();
        return n > 6 && std::memcmp(path.data() + n - 6, ".patch", 6) == 0;
    }
    // the engine folder of Patches/<ENGINE>/<name>.patch, nullptr for no folder (or one that does not fit)
    const char* folderOf(const std::string& path, char* out, size_t cap) const
    {
        if (!folders_)
        {
            return nullptr;
        }
        const size_t k = path.find('/');
        if (k == std::string::npos || k == 0 || k >= cap)
        {
            return nullptr;
        }
        std::memcpy(out, path.data(), k);
        out[k] = 0;
        return out;
    }

    std::unique_ptr<polysynth::FileSystem> inner_;
    CatalogFn catalog_;
    bool folders_;
    bool active_ = false;
    FileHandle activeH_ = nullptr;
    enginealias::Splice<Src> splice_;
};
#endif
