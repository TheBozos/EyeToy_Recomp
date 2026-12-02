// EyeToy: Play's movies (the intro, the hub's), played natively at the game's movie API: Sony's sample movie player
// linked into the game (MovieStart 0x31dba0, MoviePlay 0x31dcf0, MovieQuit 0x31ded0, MovieEnd 0x31dde0). On the console
// its decoder thread takes libmpeg's sceMpegGetPictureRAW8 (raw Y / Cb / Cr macroblocks from the IPU) and converts them
// with VU1 programs of its own (cscVu1*). StartWorld::PlayMovie 0x30e510 and HubWorld::PlayMovie 0x2ed810 both run:
//   MovieStart(name, ...); while (MoviePlay() == 1) { ReadPads(); if (Start or Cross) MovieQuit(); } MovieEnd();
//
// Natively: MovieStart reads the PSS file from DATA.WAD (the game names it "host0:..\data\MovieWorld\movies\X.PSS") and
// takes its MPEG-2 video out of the program stream; each MoviePlay is one field: every second one decodes the next
// picture (FFmpeg's mpeg2video, the PSS's 29.97 pictures a second), which is shown over the screen through BozoEngine's
// renderer, and the field ends (the host's frame: pacing, the watchdog). It answers 1 while pictures remain, 0 at the
// end or after MovieQuit. No IPU, DMA or VU1 is touched. The sound (the PSS's first audio substream: Sony's SShd /
// SSbd header and the SPU's ADPCM, which the player sends to the IOP) is decoded here and mixed into the field's sound
// (mixMovieSound, from the runner's audio callback). EYETOY_MOVIES=skip ends each movie at once (as before), =player runs the game's own player.
#include "eyetoy_port.h"
#include "bozo/ee/dispatcher.h"
#include "bozo/libs/cd.h"
#include "bozo/render/renderer.h"
#include "bozo/render/texture.h"
#include "bozo/runtime.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <string>
#include <vector>

extern "C"
{
#include <libavcodec/avcodec.h>
#include <libavutil/frame.h>
}

namespace eyetoy
{
    namespace
    {
        uint8_t *g_ram = nullptr;

        std::string guestString(uint32_t address)
        {
            std::string s;
            for (uint32_t a = address & 0x1FFFFFFu; a < 0x2000000u && s.size() < 256 && g_ram[a]; ++a)
                s += static_cast<char>(g_ram[a]);
            return s;
        }

        // The video elementary stream of an MPEG program stream (PSS): the payloads of its 0xE0 packets in order; the
        // first audio substream's (private stream 1, 0xBD: a 4-byte header, ff a1 00 NN, then Sony's SShd / SSbd
        // audio) into `audio`.
        std::vector<uint8_t> videoOf(const std::vector<uint8_t> &ps, std::vector<uint8_t> &audio)
        {
            std::vector<uint8_t> es;
            int track = -1;
            size_t i = 0;
            const size_t n = ps.size();
            while (i + 4 <= n)
            {
                if (!(ps[i] == 0 && ps[i + 1] == 0 && ps[i + 2] == 1))
                {
                    ++i;
                    continue;
                }
                const uint8_t id = ps[i + 3];
                if (id == 0xBA) // a pack header: MPEG-2 (14 bytes and its stuffing) or MPEG-1 (12)
                {
                    if (i + 14 > n)
                        break;
                    i += ((ps[i + 4] >> 6) == 1) ? 14 + (ps[i + 13] & 7) : 12;
                    continue;
                }
                if (id == 0xB9) // the end
                    break;
                if (id < 0xBB || i + 6 > n)
                {
                    ++i;
                    continue;
                }
                const size_t len = (size_t(ps[i + 4]) << 8) | ps[i + 5];
                const size_t end = std::min(n, i + 6 + len);
                if (id == 0xBD && i + 9 <= n && (ps[i + 6] & 0xC0) == 0x80)
                {
                    const size_t at = i + 9 + ps[i + 8];
                    if (at + 4 <= end && ps[at] == 0xFF && ps[at + 1] == 0xA1)
                    {
                        if (track < 0)
                            track = ps[at + 3];
                        if (ps[at + 3] == track)
                            audio.insert(audio.end(), ps.begin() + at + 4, ps.begin() + end);
                    }
                }
                if (id >= 0xE0 && id <= 0xEF && i + 9 <= n)
                {
                    size_t at = i + 6;
                    if ((ps[at] & 0xC0) == 0x80) // MPEG-2 PES header: its data length after 3 bytes
                        at += 3 + ps[at + 2];
                    else // MPEG-1: stuffing, STD buffer, PTS / DTS
                    {
                        while (at < end && ps[at] == 0xFF)
                            ++at;
                        if (at < end && (ps[at] & 0xC0) == 0x40)
                            at += 2;
                        if (at < end)
                            at += (ps[at] & 0xF0) == 0x20 ? 5 : (ps[at] & 0xF0) == 0x30 ? 10 : 1;
                    }
                    if (at < end)
                        es.insert(es.end(), ps.begin() + at, ps.begin() + end);
                }
                i = end;
            }
            return es;
        }

        // A movie's file: the game names it "host0:..\data\MovieWorld\movies\X.PSS" (its development path); on the
        // disc it is MOVIES\X.PSS, read from the disc image by its sectors.
        bool readMovie(const std::string &name, std::vector<uint8_t> &out)
        {
            bozo::libs::Libraries *l = libraries();
            if (!l)
                return false;
            std::string leaf = name.substr(name.find_last_of("/\\:") + 1);
            for (char &c : leaf)
                c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            auto &disc = l->cd.disc;
            std::string err;
            if (!disc.isOpen() && (l->cd.imagePath.empty() || !disc.open(l->cd.imagePath, err)))
                return false;
            uint32_t lbn = 0, bytes = 0;
            if (!disc.findFile("MOVIES/" + leaf + ";1", lbn, bytes) && !disc.findFile("\\MOVIES\\" + leaf + ";1", lbn, bytes))
                return false;
            const uint32_t sectors = (bytes + bozo::libs::kSectorBytes - 1) / bozo::libs::kSectorBytes;
            out.resize(size_t(sectors) * bozo::libs::kSectorBytes);
            if (!disc.read(lbn, sectors, out.data()))
                return false;
            out.resize(bytes);
            return true;
        }

        // The SPU's ADPCM (16-byte blocks: shift / filter, flags, then 28 4-bit samples), one channel's history.
        void decodeBlock(const uint8_t *b, int16_t *out, int &h1, int &h2)
        {
            static const int f0[5] = {0, 60, 115, 98, 122}, f1[5] = {0, 0, -52, -55, -60};
            const int shift = b[0] & 0xF, filter = std::min((b[0] >> 4) & 0xF, 4);
            for (int i = 0; i < 28; ++i)
            {
                int nib = (b[2 + i / 2] >> ((i & 1) * 4)) & 0xF;
                if (nib & 8)
                    nib -= 16;
                int sample = (nib << 12) >> shift;
                sample += (h1 * f0[filter] + h2 * f1[filter] + 32) >> 6;
                sample = std::clamp(sample, -32768, 32767);
                h2 = h1;
                h1 = sample;
                out[i] = static_cast<int16_t>(sample);
            }
        }

        // SShd (size 0x18: format, rate, channels, interleave, loop points) and SSbd (size), then the ADPCM: blocks of
        // `interleave` bytes per channel, the channels taking turns. Stereo 48 kHz PCM out (mono doubled).
        std::vector<int16_t> pcmOf(const std::vector<uint8_t> &a)
        {
            std::vector<int16_t> pcm;
            auto u32 = [&](size_t at) { uint32_t v = 0; if (at + 4 <= a.size()) std::memcpy(&v, a.data() + at, 4); return v; };
            if (a.size() < 40 || std::memcmp(a.data(), "SShd", 4) != 0)
                return pcm;
            const uint32_t channels = std::clamp<uint32_t>(u32(16), 1, 2), interleave = std::max<uint32_t>(u32(20) & ~15u, 16);
            size_t at = 8 + u32(4);
            if (at + 8 > a.size() || std::memcmp(a.data() + at, "SSbd", 4) != 0)
                return pcm;
            at += 8;
            int h[2][2] = {};
            int16_t block[28];
            std::vector<int16_t> ch[2];
            while (at + interleave * channels <= a.size())
            {
                for (uint32_t c = 0; c < channels; ++c, at += interleave)
                    for (uint32_t k = 0; k + 16 <= interleave; k += 16)
                    {
                        decodeBlock(a.data() + at + k, block, h[c][0], h[c][1]);
                        ch[c].insert(ch[c].end(), block, block + 28);
                    }
            }
            const size_t frames = channels == 2 ? std::min(ch[0].size(), ch[1].size()) : ch[0].size();
            pcm.resize(frames * 2);
            for (size_t f = 0; f < frames; ++f)
            {
                pcm[f * 2] = ch[0][f];
                pcm[f * 2 + 1] = channels == 2 ? ch[1][f] : ch[0][f];
            }
            return pcm;
        }

        struct Movie
        {
            bool open = false, quit = false;
            std::vector<uint8_t> es;
            size_t fed = 0;
            std::vector<int16_t> pcm; // the sound, stereo
            size_t played = 0;        // its frames sent
            AVCodecParserContext *parser = nullptr;
            AVCodecContext *codec = nullptr;
            AVFrame *frame = nullptr;
            AVPacket *packet = nullptr;
            std::shared_ptr<bozo::render::Texture> picture;
            uint64_t fields = 0, pictures = 0;
            std::string name;

            void close()
            {
                if (parser) av_parser_close(parser);
                if (codec) avcodec_free_context(&codec);
                if (frame) av_frame_free(&frame);
                if (packet) av_packet_free(&packet);
                parser = nullptr;
                es.clear();
                pcm.clear();
                played = 0;
                open = false;
            }
        } g_movie;

        // The decoded picture as RGBA (BT.601, studio range; alpha the GS's 0x80).
        void toRgba(const AVFrame *f)
        {
            auto t = std::make_shared<bozo::render::Texture>();
            t->width = static_cast<uint32_t>(f->width);
            t->height = static_cast<uint32_t>(f->height);
            t->key = 0x4D4F564945ull; // "MOVIE"
            t->version = ++g_movie.pictures;
            t->rgba.resize(size_t(t->width) * t->height);
            for (int y = 0; y < f->height; ++y)
                for (int x = 0; x < f->width; ++x)
                {
                    const int Y = f->data[0][y * f->linesize[0] + x] - 16;
                    const int U = f->data[1][(y >> 1) * f->linesize[1] + (x >> 1)] - 128;
                    const int V = f->data[2][(y >> 1) * f->linesize[2] + (x >> 1)] - 128;
                    const int r = std::clamp((298 * Y + 409 * V + 128) >> 8, 0, 255);
                    const int g = std::clamp((298 * Y - 100 * U - 208 * V + 128) >> 8, 0, 255);
                    const int b = std::clamp((298 * Y + 516 * U + 128) >> 8, 0, 255);
                    t->rgba[size_t(y) * t->width + x] = uint32_t(r) | (uint32_t(g) << 8) | (uint32_t(b) << 16) | 0x80000000u;
                }
            g_movie.picture = t;
        }

        // The next picture decoded; false at the stream's end.
        bool decodeNext()
        {
            Movie &m = g_movie;
            for (;;)
            {
                if (avcodec_receive_frame(m.codec, m.frame) == 0)
                {
                    toRgba(m.frame);
                    return true;
                }
                if (m.fed >= m.es.size())
                {
                    if (m.parser) // the parser's last packet, then the decoder's
                    {
                        uint8_t *out = nullptr;
                        int outSize = 0;
                        av_parser_parse2(m.parser, m.codec, &out, &outSize, nullptr, 0, AV_NOPTS_VALUE, AV_NOPTS_VALUE, 0);
                        if (outSize > 0)
                        {
                            m.packet->data = out;
                            m.packet->size = outSize;
                            avcodec_send_packet(m.codec, m.packet);
                        }
                        av_parser_close(m.parser);
                        m.parser = nullptr;
                        avcodec_send_packet(m.codec, nullptr);
                        continue;
                    }
                    return avcodec_receive_frame(m.codec, m.frame) == 0 ? (toRgba(m.frame), true) : false;
                }
                const size_t chunk = std::min<size_t>(4096, m.es.size() - m.fed);
                uint8_t *out = nullptr;
                int outSize = 0;
                const int used = av_parser_parse2(m.parser, m.codec, &out, &outSize, m.es.data() + m.fed, int(chunk),
                                                  AV_NOPTS_VALUE, AV_NOPTS_VALUE, 0);
                m.fed += used > 0 ? size_t(used) : chunk;
                if (outSize > 0)
                {
                    m.packet->data = out;
                    m.packet->size = outSize;
                    avcodec_send_packet(m.codec, m.packet);
                }
            }
        }

        // The picture over the whole screen (the GS's 640 x 448), drawn as a frame of the renderer's.
        void show()
        {
            if (!g_movie.picture)
                return;
            auto &r = bozo::render::Renderer::instance();
            bozo::render::Screen screen;
            screen.originX = 0.0f;
            screen.originY = 0.0f;
            screen.width = 640.0f;
            screen.height = 448.0f;
            r.beginFrame(screen);
            bozo::render::Material m;
            m.blend = bozo::render::Material::Blend::Opaque;
            m.depthTest = false;
            m.depthWrite = false;
            m.clampU = m.clampV = true;
            m.tex0 = 0x4D4F564945ull;
            bozo::render::Vertex v[6];
            const float xs[6] = {0, 640, 0, 640, 640, 0}, ys[6] = {0, 0, 448, 0, 448, 448};
            for (int i = 0; i < 6; ++i)
            {
                v[i].x = xs[i];
                v[i].y = ys[i];
                v[i].u = xs[i] / 640.0f;
                v[i].v = ys[i] / 448.0f;
                v[i].rgba = 0x80808080u;
            }
            static const float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
            r.draw(m, identity, v, 6, g_movie.picture);
            r.endFrame();
        }

        enum class Mode { Native, Skip, Player };
        Mode mode()
        {
            static const Mode m = [] {
                const char *v = std::getenv("EYETOY_MOVIES");
                const std::string s = v ? v : "";
                return s == "skip" ? Mode::Skip : s == "player" ? Mode::Player : Mode::Native;
            }();
            return m;
        }

        // MovieStart(name, ...) 0x31dba0.
        void movieStart(uint8_t *, R5900Context *ctx, Runtime *)
        {
            Movie &m = g_movie;
            m.close();
            m.quit = false;
            m.fields = 0;
            m.picture.reset();
            m.name = guestString(ctx->r[4].uw[0]);
            std::vector<uint8_t> file;
            if (mode() == Mode::Native && readMovie(m.name, file))
            {
                std::vector<uint8_t> audio;
                m.es = videoOf(file, audio);
                m.pcm = pcmOf(audio);
                m.fed = 0;
                const AVCodec *c = avcodec_find_decoder(AV_CODEC_ID_MPEG2VIDEO);
                m.parser = av_parser_init(AV_CODEC_ID_MPEG2VIDEO);
                m.codec = c ? avcodec_alloc_context3(c) : nullptr;
                m.frame = av_frame_alloc();
                m.packet = av_packet_alloc();
                m.open = c && m.parser && m.codec && m.frame && m.packet && !m.es.empty() &&
                         avcodec_open2(m.codec, c, nullptr) == 0;
            }
            std::printf("[eyetoy:movie] %s: %s%c", m.name.c_str(),
                        m.open ? (m.pcm.empty() ? "playing (no sound)" : "playing") : "not played, ends at once", 10);
            std::fflush(stdout);
            ctx->r[2].sd[0] = 1;
            ctx->pc = ctx->r[31].uw[0];
        }

        // MoviePlay() 0x31dcf0: 1 while the movie plays, else done. Each call a field.
        void moviePlay(uint8_t *, R5900Context *ctx, Runtime *rt)
        {
            Movie &m = g_movie;
            bool playing = m.open && !m.quit;
            if (playing && (m.fields++ & 1) == 0)
                playing = decodeNext();
            if (playing)
                show();
            else if (m.open)
            {
                std::printf("[eyetoy:movie] %s: %llu pictures%s%c", m.name.c_str(),
                            static_cast<unsigned long long>(m.pictures), m.quit ? " (skipped)" : "", 10);
                m.close();
            }
            ctx->r[2].sd[0] = playing ? 1 : 0;
            ctx->pc = ctx->r[31].uw[0];
            if (playing)
                bozo::port::frameEnd(rt, ctx);
        }

        // MovieQuit() 0x31ded0: the player skipped it (Start or Cross); the next MoviePlay answers 0.
        void movieQuit(uint8_t *, R5900Context *ctx, Runtime *)
        {
            g_movie.quit = true;
            ctx->r[2].sd[0] = 0;
            ctx->pc = ctx->r[31].uw[0];
        }

        // MovieEnd() 0x31dde0: the decoder stopped.
        void movieEnd(uint8_t *, R5900Context *ctx, Runtime *)
        {
            g_movie.close();
            g_movie.picture.reset();
            ctx->r[2].sd[0] = 0;
            ctx->pc = ctx->r[31].uw[0];
        }
    } // namespace

    void mixMovieSound(int16_t *pcm, size_t frames)
    {
        Movie &m = g_movie;
        if (!m.open || m.quit)
            return;
        for (size_t f = 0; f < frames && (m.played + 1) * 2 <= m.pcm.size(); ++f, ++m.played)
            for (int c = 0; c < 2; ++c)
                pcm[f * 2 + c] = static_cast<int16_t>(std::clamp<int>(pcm[f * 2 + c] + m.pcm[m.played * 2 + c], -32768, 32767));
    }

    void installMovie(Runtime &rt, bozo::port::Registry &r)
    {
        g_ram = rt.memory.ram();
        if (mode() == Mode::Player) // the game's own player (study: BozoEngine's libmpeg under it)
            return;
        r.registerFunction(0x31dba0, movieStart); // MovieStart
        r.registerFunction(0x31dcf0, moviePlay);  // MoviePlay
        r.registerFunction(0x31ded0, movieQuit);  // MovieQuit
        r.registerFunction(0x31dde0, movieEnd);   // MovieEnd
    }
} // namespace eyetoy
