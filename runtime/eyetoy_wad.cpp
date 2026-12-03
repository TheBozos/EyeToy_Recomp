// WADLINK.IRX's RPC server (service 0x434301), native: the game's files inside DATA.WAD, read from the player's disc.
//
// The game's client (PSFileSystemInit 0x1296a0, PSOpen 0x129310, PSRead 0x128ff0, PSSeek 0x128e60, PSGetFileSize
// 0x128f60, PSClose 0x128dc0; docs/RECOMP_NOTES.md, "WADLINK") binds 0x434301 (client 0x3d8470) and calls function 0
// with a packet at 0x3d84c0 and a 0x4010-byte reply at 0x3cc500:
//   packet +0 u16 its size, +2 u16 0, +4 u32 the command, +8 u32 the first argument, +0xc the rest
//   reply  +8 i32 the result; a read's bytes follow at +0xc
// Commands: 0 open (+8 mode, +0xc the path), 2 close (fd), 4 read (fd, +0xc bytes: at most 0x3fe0), 8 seek (fd, +0xc
// offset, +0x10 whence), 10 the size (fd), 12 the set-up (+8 a word, +0xc the pack's path).
// The pack's index (tools/eyetoy_wad.py has the same reader) is read once from the disc; no IOP code runs.
#include "eyetoy_port.h"
#include "bozo/libs/cd.h"
#include "bozo/libs/guest.h"
#include "bozo/libs/sif.h"
#include "bozo/state.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace eyetoy
{
    namespace
    {
        constexpr uint32_t kService = 0x434301u;
        constexpr uint32_t kMaxRead = 0x3fe0u;

        struct Entry
        {
            uint64_t offset = 0; // from the pack's first byte
            uint32_t size = 0;
        };
        struct Open
        {
            const Entry *entry = nullptr;
            uint32_t position = 0;
        };
        struct Wad
        {
            bool tried = false, ok = false;
            uint32_t lbn = 0, bytes = 0; // DATA.WAD on the disc
            std::map<std::string, Entry> files; // upper case, '/' separated, no leading '/'
            std::map<int32_t, Open> open;
            int32_t next = 1;
        } g_wad;

        bool trace() { static const bool on = std::getenv("EYETOY_TRACE_WAD") != nullptr; return on; }

        std::string normalise(std::string p)
        {
            if (const auto colon = p.find(':'); colon != std::string::npos)
                p = p.substr(colon + 1);
            if (const auto semi = p.find(';'); semi != std::string::npos)
                p = p.substr(0, semi);
            for (char &c : p)
                c = c == '\\' ? '/' : static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            // Disco Stars names its dialogue "..\data\boogiedown\dialogue\\ENGLISH_US\251.MIH": one folder, two separators.
            p.erase(std::unique(p.begin(), p.end(), [](char a, char b) { return a == '/' && b == '/'; }), p.end());
            // The game names its files from its own folder: "..\data\LoadingWorld\loading_icon.etc" is DATA/LOADINGWORLD/...
            for (;;)
            {
                if (!p.empty() && p.front() == '/')
                    p.erase(p.begin());
                else if (p.rfind("./", 0) == 0)
                    p.erase(0, 2);
                else if (p.rfind("../", 0) == 0)
                    p.erase(0, 3);
                else
                    break;
            }
            return p;
        }

        // Bytes of DATA.WAD at `offset`, through the disc's sectors.
        bool readPack(bozo::libs::Libraries &l, uint64_t offset, uint32_t bytes, uint8_t *out)
        {
            auto &disc = l.cd.disc;
            if (!disc.isOpen())
            {
                std::string err;
                if (l.cd.imagePath.empty() || !disc.open(l.cd.imagePath, err))
                    return false;
            }
            std::vector<uint8_t> sector(bozo::libs::kSectorBytes);
            while (bytes)
            {
                const uint32_t lbn = g_wad.lbn + static_cast<uint32_t>(offset / bozo::libs::kSectorBytes);
                const uint32_t in = static_cast<uint32_t>(offset % bozo::libs::kSectorBytes);
                const uint32_t n = std::min(bytes, bozo::libs::kSectorBytes - in);
                if (!disc.read(lbn, 1, sector.data()))
                    return false;
                std::memcpy(out, sector.data() + in, n);
                out += n;
                offset += n;
                bytes -= n;
            }
            return true;
        }

        bool load(bozo::libs::Libraries &l)
        {
            if (g_wad.tried)
                return g_wad.ok;
            g_wad.tried = true;
            auto &disc = l.cd.disc;
            std::string err;
            if (!disc.isOpen() && (l.cd.imagePath.empty() || !disc.open(l.cd.imagePath, err)))
            {
                std::fprintf(stderr, "[eyetoy:wad] no disc image: %s\n", err.c_str());
                return false;
            }
            if (!disc.findFile("DATA.WAD", g_wad.lbn, g_wad.bytes))
            {
                std::fprintf(stderr, "[eyetoy:wad] DATA.WAD is not on the disc\n");
                return false;
            }
            uint32_t namesSize = 0;
            if (!readPack(l, 0, 4, reinterpret_cast<uint8_t *>(&namesSize)) || namesSize > g_wad.bytes)
                return false;
            // The header: the names, the directories, the files; its length is only known as it is read.
            std::vector<uint8_t> h(4 + namesSize + 4);
            if (!readPack(l, 0, static_cast<uint32_t>(h.size()), h.data()))
                return false;
            uint32_t dirCount;
            std::memcpy(&dirCount, h.data() + 4 + namesSize, 4);
            const size_t dirsAt = h.size();
            h.resize(dirsAt + dirCount * 24u + 4);
            if (!readPack(l, 0, static_cast<uint32_t>(h.size()), h.data()))
                return false;
            uint32_t fileCount;
            std::memcpy(&fileCount, h.data() + dirsAt + dirCount * 24u, 4);
            const size_t filesAt = h.size();
            h.resize(filesAt + fileCount * 12u);
            if (!readPack(l, 0, static_cast<uint32_t>(h.size()), h.data()))
                return false;
            const uint64_t base = (h.size() + bozo::libs::kSectorBytes - 1) / bozo::libs::kSectorBytes * bozo::libs::kSectorBytes;
            auto name = [&](int32_t off) {
                const char *s = reinterpret_cast<const char *>(h.data() + 4 + off);
                return std::string(s, strnlen(s, namesSize - off));
            };
            auto dir = [&](int32_t i, int k) { int32_t v; std::memcpy(&v, h.data() + dirsAt + i * 24u + k * 4u, 4); return v; };
            auto file = [&](int32_t i, int k) { uint32_t v; std::memcpy(&v, h.data() + filesAt + i * 12u + k * 4u, 4); return v; };
            // dir: {name, child_count, first_child, next_sibling, file_count, first_file}; dir 0 is the root.
            std::vector<std::pair<int32_t, std::string>> stack{{0, ""}};
            while (!stack.empty())
            {
                auto [d, prefix] = stack.back();
                stack.pop_back();
                const std::string here = d == 0 ? prefix : prefix + name(dir(d, 0)) + "/";
                for (int32_t k = 0; k < dir(d, 4); ++k)
                {
                    const int32_t f = dir(d, 5) + k;
                    if (f < 0 || static_cast<uint32_t>(f) >= fileCount)
                        return false;
                    g_wad.files[normalise(here + name(file(f, 0)))] = Entry{base + file(f, 1), file(f, 2)};
                }
                int32_t child = dir(d, 2);
                for (int32_t k = 0; k < dir(d, 1) && child >= 0 && static_cast<uint32_t>(child) < dirCount; ++k)
                {
                    stack.emplace_back(child, here);
                    child = dir(child, 3);
                }
            }
            std::printf("[eyetoy:wad] DATA.WAD: %zu files (sector %u)\n", g_wad.files.size(), g_wad.lbn);
            g_wad.ok = true;
            return true;
        }

        void serve(bozo::libs::Libraries &l, bozo::libs::Guest &g, const bozo::libs::NativeRpcRequest &r)
        {
            const uint32_t command = g.read32(r.send + 4), a = g.read32(r.send + 8);
            int32_t result = -1;
            std::string what;
            switch (command)
            {
            case 12: // the set-up: the pack's path
                result = load(l) ? 0 : -1;
                what = "init " + g.string(r.send + 0xc, 0x100);
                break;
            case 0: // open
            {
                const std::string path = g.string(r.send + 0xc, 0x100);
                what = "open " + path;
                if (!load(l))
                    break;
                const auto it = g_wad.files.find(normalise(path));
                if (it == g_wad.files.end())
                    break;
                result = g_wad.next++;
                g_wad.open[result] = Open{&it->second, 0};
                break;
            }
            case 2: // close
                what = "close " + std::to_string(a);
                result = g_wad.open.erase(static_cast<int32_t>(a)) ? 0 : -1;
                break;
            case 4: // read
            {
                const uint32_t want = std::min(g.read32(r.send + 0xc), kMaxRead);
                what = "read " + std::to_string(a) + " " + std::to_string(want);
                const auto it = g_wad.open.find(static_cast<int32_t>(a));
                if (it == g_wad.open.end())
                    break;
                Open &o = it->second;
                const uint32_t n = std::min(want, o.entry->size - std::min(o.position, o.entry->size));
                std::vector<uint8_t> data(n);
                if (n && !readPack(l, o.entry->offset + o.position, n, data.data()))
                    break;
                if (n)
                    g.write(r.receive + 0xc, data.data(), n);
                o.position += n;
                result = static_cast<int32_t>(n);
                break;
            }
            case 8: // seek
            {
                const int32_t offset = static_cast<int32_t>(g.read32(r.send + 0xc));
                const uint32_t whence = g.read32(r.send + 0x10);
                what = "seek " + std::to_string(a) + " " + std::to_string(offset) + " " + std::to_string(whence);
                const auto it = g_wad.open.find(static_cast<int32_t>(a));
                if (it == g_wad.open.end() || whence > 2)
                    break;
                Open &o = it->second;
                const int64_t from = whence == 0 ? 0 : whence == 1 ? o.position : o.entry->size;
                const int64_t to = from + offset;
                if (to < 0 || to > o.entry->size)
                    break;
                o.position = static_cast<uint32_t>(to);
                result = static_cast<int32_t>(to);
                break;
            }
            case 10: // the size
            {
                what = "size " + std::to_string(a);
                const auto it = g_wad.open.find(static_cast<int32_t>(a));
                if (it != g_wad.open.end())
                    result = static_cast<int32_t>(it->second.entry->size);
                break;
            }
            default:
                what = "command " + std::to_string(command) + " (not answered)";
                std::fprintf(stderr, "[eyetoy:wad] unknown command %u (packet %u bytes)\n", command, r.sendBytes);
                break;
            }
            g.write32(r.receive + 0, 0);
            g.write32(r.receive + 4, 0);
            g.write32(r.receive + 8, static_cast<uint32_t>(result));
            if (trace())
                std::printf("[eyetoy:wad] %s = %d\n", what.c_str(), result);
        }
    } // namespace

    bool locateWadFile(bozo::libs::Libraries &libraries, const std::string &path, uint32_t &lbn, uint32_t &bytes)
    {
        if (!load(libraries))
            return false;
        const auto it = g_wad.files.find(normalise(path));
        // DATA.WAD's files start on sector boundaries (the data at the header rounded up to 2048, each file padded).
        if (it == g_wad.files.end() || it->second.offset % bozo::libs::kSectorBytes)
            return false;
        lbn = g_wad.lbn + static_cast<uint32_t>(it->second.offset / bozo::libs::kSectorBytes);
        bytes = it->second.size;
        return true;
    }

    bool readWadFile(bozo::libs::Libraries &libraries, const std::string &path, std::vector<uint8_t> &out)
    {
        if (!load(libraries))
            return false;
        const auto it = g_wad.files.find(normalise(path));
        if (it == g_wad.files.end())
            return false;
        out.resize(it->second.size);
        return it->second.size == 0 || readPack(libraries, it->second.offset, it->second.size, out.data());
    }

    // The open files by name (their entries are the index's, read again from the disc after a load).
    void serializeWad(bozo::state::Archive &a)
    {
        using bozo::state::io;
        std::vector<std::pair<int32_t, std::pair<std::string, uint32_t>>> open;
        if (!a.loading())
            for (const auto &[fd, o] : g_wad.open)
                for (const auto &[name, entry] : g_wad.files)
                    if (&entry == o.entry)
                    {
                        open.push_back({fd, {name, o.position}});
                        break;
                    }
        io(a, open);
        io(a, g_wad.next);
        if (a.loading())
        {
            g_wad.open.clear();
            if (!open.empty() && !load(*libraries()))
                throw bozo::state::Error("save state: DATA.WAD is not readable");
            for (const auto &[fd, file] : open)
            {
                const auto it = g_wad.files.find(file.first);
                if (it == g_wad.files.end())
                    throw bozo::state::Error("save state: DATA.WAD has no " + file.first);
                g_wad.open[fd] = Open{&it->second, file.second};
            }
        }
    }

    void installWad(bozo::libs::Libraries &libraries)
    {
        libraries.sif.servers[kService] = serve;
    }
} // namespace eyetoy
