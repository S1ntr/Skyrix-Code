#include "core/CallProgress.h"

#include <algorithm>
#include <cmath>

namespace skyrix::callprogress {

namespace {
constexpr double kMaxBeforeDone = 0.97; // the last step is the call ending
constexpr double kReadShare = 0.7;      // of compacting
} // namespace

double defaultSpeed(bool local)
{
    // A local model on an ordinary machine reads a few hundred tokens a second; an API
    // tens of thousands.
    return local ? 400.0 : 20000.0;
}

double measuredSpeed(qint64 promptTokens, qint64 firstOutputMs)
{
    if (promptTokens < 2000 || firstOutputMs < 1500)
        return 0;
    return double(promptTokens) * 1000.0 / double(firstOutputMs);
}

double blendSpeed(double known, double measured)
{
    if (measured <= 0)
        return known;
    if (known <= 0)
        return measured;
    if (measured > known * 3)
        return known; // most of the prompt came from the server's cache
    return known * 0.5 + measured * 0.5;
}

double readSeconds(qint64 promptTokens, double tokensPerSecond)
{
    if (promptTokens <= 0 || tokensPerSecond <= 0)
        return 0;
    return double(promptTokens) / tokensPerSecond;
}

double readFraction(qint64 promptTokens, double tokensPerSecond, qint64 elapsedMs)
{
    const double seconds = readSeconds(promptTokens, tokensPerSecond);
    if (seconds <= 0)
        return kMaxBeforeDone;
    return std::clamp(double(elapsedMs) / 1000.0 / seconds, 0.0, kMaxBeforeDone);
}

double writeFraction(qint64 writtenTokens, qint64 expectedTokens)
{
    if (writtenTokens <= 0)
        return 0;
    const double expected = double(std::max<qint64>(expectedTokens, 1));
    // Approaches the end without knowing where it is: 63 % at the expected length.
    return std::min(kMaxBeforeDone, 1.0 - std::exp(-double(writtenTokens) / expected));
}

double compactFraction(double read, double written)
{
    return std::clamp(kReadShare * std::clamp(read, 0.0, 1.0) +
                          (1.0 - kReadShare) * std::clamp(written, 0.0, 1.0),
                      0.0, 0.99);
}

} // namespace skyrix::callprogress
