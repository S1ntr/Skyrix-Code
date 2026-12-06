#pragma once

#include <QList>
#include <QString>

#include <memory>
#include <vector>

namespace skyrix {

struct AudioDevice {
    QString id;   // stable across runs (the system's name for it)
    QString name; // for the user
    bool isDefault = false;
};

// The microphone: records 16 kHz mono float samples (what speech recognition takes),
// converted from whatever the device delivers.
class IAudioCapture {
public:
    virtual ~IAudioCapture() = default;
    virtual QList<AudioDevice> devices() = 0;
    // deviceId "" (or one that is gone): the system's default input.
    virtual bool start(const QString &deviceId, QString *error) = 0;
    // Stops and hands over what was recorded.
    virtual std::vector<float> stop() = 0;
    // What was recorded so far, while it goes on (the live preview).
    virtual std::vector<float> snapshot() const = 0;
    virtual bool running() const = 0;
    // Loudness of the latest few milliseconds, 0..1 (for the waveform).
    virtual float level() const = 0;
    // Seconds recorded so far.
    virtual double seconds() const = 0;

    static constexpr int kSampleRate = 16000;
};

// miniaudio (WASAPI, Core Audio, PulseAudio/ALSA).
std::unique_ptr<IAudioCapture> makeAudioCapture();

} // namespace skyrix
