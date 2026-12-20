#pragma once

#include <QtGlobal>

namespace skyrix {

// How far a model call has got, for the status line. A model first reads the whole prompt
// (nothing arrives meanwhile: on a slow machine a long conversation takes minutes), then
// writes. Reading is estimated from the model's measured reading speed, writing from what
// it wrote. Fractions are 0..1 and never reach 1 before the call is done.
namespace callprogress {

// Reading speed assumed before a model was measured (tokens per second).
double defaultSpeed(bool local);

// The reading speed a call showed: its prompt over the time to its first output. 0 when the
// call says nothing about it (short, or answered at once from a cache).
double measuredSpeed(qint64 promptTokens, qint64 firstOutputMs);

// The speed to keep after a measurement. A call much faster than known read little of its
// prompt (the server kept the start of it): it does not count.
double blendSpeed(double known, double measured);

// The part of the prompt read after `elapsedMs`.
double readFraction(qint64 promptTokens, double tokensPerSecond, qint64 elapsedMs);

// Seconds reading the prompt is expected to take.
double readSeconds(qint64 promptTokens, double tokensPerSecond);

// The part of an answer of about `expectedTokens` written with `writtenTokens` so far.
double writeFraction(qint64 writtenTokens, qint64 expectedTokens);

// Compacting: reading the conversation is most of the work, then the summary is written.
double compactFraction(double read, double written);

} // namespace callprogress
} // namespace skyrix
