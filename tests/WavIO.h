#pragma once

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <string>
#include <vector>

namespace clone_signal::wav {

// Lightweight 16-bit PCM Stereo WAV writer for instant audio verification of DSP & presets.
inline bool writeStereoWav16(const std::string& path,
                             const std::vector<float>& left,
                             const std::vector<float>& right,
                             uint32_t sampleRate) {
    if (left.size() != right.size() || left.empty()) return false;
    std::ofstream f(path, std::ios::binary);
    if (!f) return false;

    const uint32_t numFrames = static_cast<uint32_t>(left.size());
    const uint16_t numChannels = 2;
    const uint16_t bitsPerSample = 16;
    const uint16_t blockAlign = numChannels * (bitsPerSample / 8);
    const uint32_t byteRate = sampleRate * blockAlign;
    const uint32_t dataSize = numFrames * blockAlign;
    const uint32_t riffSize = 36u + dataSize;
    const uint32_t fmtChunkSize = 16u;
    const uint16_t audioFormat = 1u; // PCM

    auto writeU16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
    auto writeU32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };

    f.write("RIFF", 4);
    writeU32(riffSize);
    f.write("WAVE", 4);

    f.write("fmt ", 4);
    writeU32(fmtChunkSize);
    writeU16(audioFormat);
    writeU16(numChannels);
    writeU32(sampleRate);
    writeU32(byteRate);
    writeU16(blockAlign);
    writeU16(bitsPerSample);

    f.write("data", 4);
    writeU32(dataSize);

    std::vector<int16_t> interleaved(numFrames * 2u);
    for (uint32_t i = 0; i < numFrames; ++i) {
        const float l = std::clamp(left[i], -1.0f, 1.0f);
        const float r = std::clamp(right[i], -1.0f, 1.0f);
        interleaved[i * 2u + 0u] = static_cast<int16_t>(l * 32767.0f);
        interleaved[i * 2u + 1u] = static_cast<int16_t>(r * 32767.0f);
    }
    f.write(reinterpret_cast<const char*>(interleaved.data()), static_cast<std::streamsize>(dataSize));
    return f.good();
}

} // namespace clone_signal::wav

