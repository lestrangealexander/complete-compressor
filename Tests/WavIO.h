// Complete Compressor tools — minimal WAV reading (PCM 16/24/32, float 32/64) and writing (float 32)
#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace wav
{
struct Audio
{
    double rate = 48000.0;
    std::vector<std::vector<float>> ch;
    size_t frames() const { return ch.empty() ? 0 : ch[0].size(); }
};

inline bool read (const std::string& path, Audio& out)
{
    FILE* f = std::fopen (path.c_str(), "rb");
    if (f == nullptr) return false;
    std::vector<uint8_t> d;
    uint8_t buf[1 << 16];
    size_t r;
    while ((r = std::fread (buf, 1, sizeof (buf), f)) > 0) d.insert (d.end(), buf, buf + r);
    std::fclose (f);
    if (d.size() < 12 || std::memcmp (d.data(), "RIFF", 4) != 0 || std::memcmp (d.data() + 8, "WAVE", 4) != 0) return false;
    auto u16 = [&] (size_t p) { return (uint32_t) d[p] | ((uint32_t) d[p + 1] << 8); };
    auto u32 = [&] (size_t p) { return u16 (p) | (u16 (p + 2) << 16); };
    int fmt = 0, chans = 0, bits = 0;
    size_t pos = 12, dataPos = 0, dataLen = 0;
    while (pos + 8 <= d.size())
    {
        const size_t len = u32 (pos + 4);
        if (std::memcmp (d.data() + pos, "fmt ", 4) == 0)
        {
            fmt = (int) u16 (pos + 8);
            chans = (int) u16 (pos + 10);
            out.rate = (double) u32 (pos + 12);
            bits = (int) u16 (pos + 22);
            if (fmt == 0xFFFE && len >= 26) fmt = (int) u16 (pos + 32);
        }
        else if (std::memcmp (d.data() + pos, "data", 4) == 0)
        {
            dataPos = pos + 8;
            dataLen = std::min (len, d.size() - dataPos);
            break;
        }
        pos += 8 + len + (len & 1);
    }
    if (dataPos == 0 || chans <= 0) return false;
    const int bps = bits / 8;
    const size_t n = dataLen / (size_t) (bps * chans);
    out.ch.assign ((size_t) chans, std::vector<float> (n));
    for (size_t i = 0; i < n; ++i)
        for (int c = 0; c < chans; ++c)
        {
            const uint8_t* p = d.data() + dataPos + (i * (size_t) chans + (size_t) c) * (size_t) bps;
            float v = 0.0f;
            if (fmt == 3 && bits == 32) { std::memcpy (&v, p, 4); }
            else if (fmt == 3 && bits == 64) { double dv; std::memcpy (&dv, p, 8); v = (float) dv; }
            else if (bits == 16) v = (float) (int16_t) (p[0] | (p[1] << 8)) / 32768.0f;
            else if (bits == 24) { int32_t x = (p[0] << 8) | (p[1] << 16) | (p[2] << 24); v = (float) (x >> 8) / 8388608.0f; }
            else if (bits == 32) { int32_t x; std::memcpy (&x, p, 4); v = (float) x / 2147483648.0f; }
            out.ch[(size_t) c][i] = v;
        }
    return true;
}

inline bool write (const std::string& path, const Audio& a)
{
    FILE* f = std::fopen (path.c_str(), "wb");
    if (f == nullptr) return false;
    const uint32_t chans = (uint32_t) a.ch.size(), n = (uint32_t) a.frames(), rate = (uint32_t) a.rate;
    const uint32_t dataLen = n * chans * 4;
    auto w32 = [f] (uint32_t v) { std::fwrite (&v, 4, 1, f); };
    auto w16 = [f] (uint16_t v) { std::fwrite (&v, 2, 1, f); };
    std::fwrite ("RIFF", 1, 4, f); w32 (36 + dataLen); std::fwrite ("WAVE", 1, 4, f);
    std::fwrite ("fmt ", 1, 4, f); w32 (16); w16 (3); w16 ((uint16_t) chans); w32 (rate); w32 (rate * chans * 4); w16 ((uint16_t) (chans * 4)); w16 (32);
    std::fwrite ("data", 1, 4, f); w32 (dataLen);
    std::vector<float> frame (chans);
    for (uint32_t i = 0; i < n; ++i)
    {
        for (uint32_t c = 0; c < chans; ++c) frame[c] = a.ch[c][i];
        std::fwrite (frame.data(), 4, chans, f);
    }
    std::fclose (f);
    return true;
}
} // namespace wav
