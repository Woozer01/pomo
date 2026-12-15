#include "sounds.h"

#include <QtEndian>
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace Sounds {
namespace {

constexpr double Pi = 3.14159265358979323846;

// One note from a soft mallet: an unhurried attack, so it blooms rather than
// strikes, then partials that fade at their own pace, the higher ones
// sooner, as a struck bar's do. They're kept faint, so the note stays round.
double mallet(double t, double frequency) {
    if (t < 0)
        return 0;
    const double attack = 1 - std::exp(-t / 0.015);
    const double w = 2 * Pi * frequency * t;
    return attack
         * (std::sin(w) * std::exp(-t / 0.6) + 0.12 * std::sin(2 * w) * std::exp(-t / 0.2)
            + 0.03 * std::sin(2.76 * w) * std::exp(-t / 0.25));
}

QVector<float> ding() {
    // G5, then C5 a third of a second later and a little softer.
    const int n = int(2.2 * Rate);
    QVector<float> out(n);
    for (int i = 0; i < n; ++i) {
        const double t = double(i) / Rate;
        out[i] = float(mallet(t, 783.99) + 0.85 * mallet(t - 0.32, 523.25));
    }
    return out;
}

QVector<float> ring() {
    // A small bell's partials, which are not whole multiples of its
    // fundamental, each with how loud it is and how long it lasts.
    struct Partial {
        double ratio, level, decay;
    };
    const Partial partials[] = {{1.0, 1.0, 0.35}, {2.43, 0.18, 0.15}, {4.1, 0.04, 0.08}};
    // Low for a timer bell, and struck lightly, so it calls rather than
    // alarms.
    const double fundamental = 1175; // D6
    const double hammerRate = 16;    // strikes a second
    const double ringing = 1.2;      // seconds of striking, then it rings out
    const double swell = 0.5;        // seconds to come up to full strength
    const int n = int(2.2 * Rate);

    QVector<float> out(n);
    double envelope[3] = {0, 0, 0}, smoothed[3] = {0, 0, 0};
    uint32_t seed = 12345;
    auto random = [&seed] {
        seed = seed * 1664525u + 1013904223u;
        return double(seed >> 8) / double(1u << 24);
    };
    const int strikeEvery = int(Rate / hammerRate);
    for (int i = 0; i < n; ++i) {
        const double t = double(i) / Rate;
        // A hammer blow, a little uneven as a clockwork one is, adds energy
        // to every partial. The first blows are lighter, so the ring swells
        // in rather than starting at full strength.
        if (t < ringing && i % strikeEvery == 0) {
            const double rise = std::min(1.0, t / swell);
            const double strength = (0.15 + 0.85 * rise * rise) * (0.8 + 0.2 * random());
            for (double &e : envelope)
                e += strength;
        }
        double sample = 0;
        for (int p = 0; p < 3; ++p) {
            envelope[p] *= std::exp(-1.0 / (partials[p].decay * Rate));
            // Smoothing each blow over a few milliseconds keeps it a soft
            // pulse rather than a click.
            smoothed[p] += (envelope[p] - smoothed[p]) * (1 - std::exp(-1.0 / (0.004 * Rate)));
            sample += partials[p].level * smoothed[p] * std::sin(2 * Pi * fundamental * partials[p].ratio * t);
        }
        out[i] = float(sample);
    }
    return out;
}

// Scaled to a comfortable peak, with the last moments faded so it ends in
// silence rather than a click.
QVector<float> finish(QVector<float> sound, double peak) {
    float loudest = 0;
    for (float s : sound)
        loudest = std::max(loudest, std::abs(s));
    const int fade = Rate / 20;
    for (qsizetype i = 0; i < sound.size(); ++i) {
        const double tail = std::min(1.0, double(sound.size() - 1 - i) / fade);
        sound[i] = float(sound[i] / loudest * peak * tail);
    }
    return sound;
}

QByteArray encode(const QVector<float> &sound, double gain) {
    const quint32 dataSize = quint32(sound.size() * 2);
    QByteArray out(44 + int(dataSize), Qt::Uninitialized);
    char *d = out.data();
    auto u32 = [&d](quint32 v) { qToLittleEndian(v, d); d += 4; };
    auto u16 = [&d](quint16 v) { qToLittleEndian(v, d); d += 2; };
    auto tag = [&d](const char *s) { std::copy(s, s + 4, d); d += 4; };
    tag("RIFF"); u32(36 + dataSize); tag("WAVE");
    tag("fmt "); u32(16); u16(1); u16(1); u32(Rate); u32(Rate * 2); u16(2); u16(16);
    tag("data"); u32(dataSize);
    for (float s : sound)
        u16(quint16(qint16(std::lround(std::clamp(float(s * gain), -1.0f, 1.0f) * 32767))));
    return out;
}

} // namespace

// Well below full scale: a chime is heard in a quiet room with the volume up
// for everything else, and it should never make anyone jump.
const QVector<float> &samples(Kind kind) {
    static const QVector<float> dingSamples = finish(ding(), 0.25);
    static const QVector<float> ringSamples = finish(ring(), 0.16);
    return kind == Ding ? dingSamples : ringSamples;
}

QByteArray wav(Kind kind, double gain) { return encode(samples(kind), gain); }

} // namespace Sounds
