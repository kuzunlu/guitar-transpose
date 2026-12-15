// Render a WAV file through one of the transpose or doubler engines. Not part of a release.
//   tp_render <live|varispeed|studio|offline> <semitones> in.wav out.wav [block]
//   tp_render <double|double-studio> <seed> in.wav out.wav [block]
// The output is 32-bit float at the same rate, stereo for the doubler, with the engine's latency.
// The latency is printed, so a script can line the output up.
#include "tp/DoublerEngine.h"
#include "tp/LiveEngine.h"
#include "tp/OfflineEngine.h"
#include "tp/SignalsmithEngine.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace
{
struct Audio
{
    int rate = 0, channels = 0;
    std::vector<std::vector<float>> data;
};

uint32_t u32(const unsigned char* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<uint32_t>(p[3]) << 24); }
uint16_t u16(const unsigned char* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }

bool readWav(const char* path, Audio& a)
{
    std::ifstream f(path, std::ios::binary);
    std::vector<unsigned char> b((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (b.size() < 12 || std::memcmp(b.data(), "RIFF", 4) != 0 || std::memcmp(b.data() + 8, "WAVE", 4) != 0)
        return false;
    int tag = 0, bits = 0;
    for (size_t pos = 12; pos + 8 <= b.size();)
    {
        const uint32_t size = u32(&b[pos + 4]);
        const unsigned char* body = &b[pos + 8];
        if (std::memcmp(&b[pos], "fmt ", 4) == 0)
        {
            tag = u16(body);
            a.channels = u16(body + 2);
            a.rate = static_cast<int>(u32(body + 4));
            bits = u16(body + 14);
            if (tag == 0xFFFE && size >= 26)
                tag = u16(body + 24);
        }
        else if (std::memcmp(&b[pos], "data", 4) == 0 && a.channels > 0)
        {
            const int bytes = bits / 8;
            const size_t frames = std::min<size_t>(size, b.size() - pos - 8) / static_cast<size_t>(bytes * a.channels);
            a.data.assign(static_cast<size_t>(a.channels), std::vector<float>(frames));
            for (size_t i = 0; i < frames; ++i)
                for (int ch = 0; ch < a.channels; ++ch)
                {
                    const unsigned char* p = body + (i * static_cast<size_t>(a.channels) + static_cast<size_t>(ch)) * static_cast<size_t>(bytes);
                    float v = 0.0f;
                    if (tag == 3 && bits == 32)
                        std::memcpy(&v, p, 4);
                    else if (tag == 1 && bits == 16)
                        v = static_cast<int16_t>(u16(p)) / 32768.0f;
                    else if (tag == 1 && bits == 24)
                        v = static_cast<float>(static_cast<int32_t>((p[0] << 8) | (p[1] << 16) | (static_cast<uint32_t>(p[2]) << 24)) / 2147483648.0);
                    else if (tag == 1 && bits == 32)
                        v = static_cast<float>(static_cast<int32_t>(u32(p)) / 2147483648.0);
                    else
                        return false;
                    a.data[static_cast<size_t>(ch)][i] = v;
                }
            return true;
        }
        pos += 8 + size + (size & 1);
    }
    return false;
}

bool writeWav(const char* path, const Audio& a)
{
    std::ofstream f(path, std::ios::binary);
    const size_t frames = a.data.empty() ? 0 : a.data[0].size();
    const uint32_t dataBytes = static_cast<uint32_t>(frames * static_cast<size_t>(a.channels) * 4);
    auto put32 = [&f](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
    auto put16 = [&f](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
    f.write("RIFF", 4);
    put32(36 + dataBytes);
    f.write("WAVEfmt ", 8);
    put32(16);
    put16(3);
    put16(static_cast<uint16_t>(a.channels));
    put32(static_cast<uint32_t>(a.rate));
    put32(static_cast<uint32_t>(a.rate * a.channels * 4));
    put16(static_cast<uint16_t>(a.channels * 4));
    put16(32);
    f.write("data", 4);
    put32(dataBytes);
    for (size_t i = 0; i < frames; ++i)
        for (int ch = 0; ch < a.channels; ++ch)
            f.write(reinterpret_cast<const char*>(&a.data[static_cast<size_t>(ch)][i]), 4);
    return static_cast<bool>(f);
}
} // namespace

int main(int argc, char** argv)
{
    if (argc < 5)
    {
        std::fprintf(stderr, "usage: tp_render <live|varispeed|studio|offline> <semitones> in.wav out.wav [block]\n"
                             "       tp_render <double|double-studio> <seed> in.wav out.wav [block]\n");
        return 1;
    }
    const std::string name = argv[1];
    const double semitones = std::atof(argv[2]);
    const int block = argc > 5 ? std::max(1, std::atoi(argv[5])) : 64;

    Audio in;
    if (! readWav(argv[3], in))
    {
        std::fprintf(stderr, "cannot read %s (PCM 16/24/32 or float 32)\n", argv[3]);
        return 2;
    }

    if (name == "double" || name == "double-studio")
    {
        tp::DoublerEngine engine;
        tp::DoublerParams params;
        params.seed = static_cast<uint32_t>(std::atoi(argv[2]));
        params.studio = name == "double-studio";
        engine.prepare(in.rate, block, in.channels);
        engine.setParams(params);
        const size_t frames = in.data[0].size();
        Audio out { in.rate, 2, std::vector<std::vector<float>>(2, std::vector<float>(frames)) };
        const auto start = std::chrono::steady_clock::now();
        for (size_t i = 0; i < frames; i += static_cast<size_t>(block))
        {
            const float* input[] = { in.data.front().data() + i, in.data.back().data() + i };
            float* output[] = { out.data[0].data() + i, out.data[1].data() + i };
            engine.process(input, output, static_cast<int>(std::min<size_t>(block, frames - i)));
        }
        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        if (!writeWav(argv[4], out))
            return 3;
        std::printf("latency %d\ncpu %.2f\npicks %lld\n", engine.latencySamples(), 100.0 * secs * in.rate / frames,
                    static_cast<long long>(engine.pickCount()));
        return 0;
    }

    if (name == "offline")   // the whole file at once (PLAN 5.8); like the others, the output is `latency` late
    {
        Audio out = in;
        const auto t0 = std::chrono::steady_clock::now();
        for (int ch = 0; ch < in.channels; ++ch)
        {
            const auto y = tp::OfflineEngine::process(std::vector<double>(in.data[static_cast<size_t>(ch)].begin(), in.data[static_cast<size_t>(ch)].end()),
                                                      in.rate, semitones);
            for (size_t i = 0; i < y.size(); ++i)
                out.data[static_cast<size_t>(ch)][i] = static_cast<float>(y[i]);
        }
        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        if (! writeWav(argv[4], out))
            return 3;
        std::printf("latency %d\ncpu %.2f\n", tp::OfflineEngine::latency(in.rate, semitones),
                    100.0 * secs / (static_cast<double>(in.data[0].size()) / in.rate));
        return 0;
    }

    std::unique_ptr<tp::Engine> engine;
    if (name == "live")
        engine = std::make_unique<tp::LiveEngine>();
    else if (name == "varispeed")
        engine = std::make_unique<tp::LiveEngine>(tp::LiveEngine::Kind::Varispeed);
    else if (name == "studio")
        engine = std::make_unique<tp::SignalsmithEngine>(tp::SignalsmithEngine::Preset::Studio);
    else
    {
        std::fprintf(stderr, "unknown engine %s\n", name.c_str());
        return 1;
    }
    engine->setRatio(std::pow(2.0, semitones / 12.0));
    engine->prepare(in.rate, block, in.channels);
    engine->reset();

    Audio out = in;
    const size_t frames = in.data[0].size();
    std::vector<const float*> ip(static_cast<size_t>(in.channels));
    std::vector<float*> op(static_cast<size_t>(in.channels));
    const auto t0 = std::chrono::steady_clock::now();
    for (size_t pos = 0; pos < frames; pos += static_cast<size_t>(block))
    {
        const int n = static_cast<int>(std::min<size_t>(static_cast<size_t>(block), frames - pos));
        for (int ch = 0; ch < in.channels; ++ch)
        {
            ip[static_cast<size_t>(ch)] = in.data[static_cast<size_t>(ch)].data() + pos;
            op[static_cast<size_t>(ch)] = out.data[static_cast<size_t>(ch)].data() + pos;
        }
        engine->process(ip.data(), op.data(), n);
    }
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    if (! writeWav(argv[4], out))
        return 3;
    std::printf("latency %d\ncpu %.2f\n", engine->latencySamples(), 100.0 * secs / (static_cast<double>(frames) / in.rate));
    return 0;
}
