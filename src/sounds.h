#pragma once

#include <QByteArray>
#include <QVector>

// Pomo's two chimes, synthesized rather than shipped as recordings, so they
// are always there and need no sound theme installed.
namespace Sounds {

enum Kind {
    // A focus period is over: a soft two-note ding, a fifth down, like a
    // mallet on a glass bar. It says "done" without startling.
    Ding,
    // A break is over: a gentle kitchen-timer ring, a small bell tapped
    // quickly for a moment, swelling in and left to ring out.
    Ring,
};

constexpr int Rate = 48000;

// The sound as samples from -1 to 1, mono at Rate, made once and kept.
const QVector<float> &samples(Kind kind);

// The sound as a 16-bit mono WAV file, at `gain` times its own level.
QByteArray wav(Kind kind, double gain = 1.0);

} // namespace Sounds
