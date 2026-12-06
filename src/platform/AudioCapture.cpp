#include "platform/AudioCapture.h"

#include <QCoreApplication>
#include <QMutex>
#include <QMutexLocker>

#include <atomic>
#include <cmath>

#include "miniaudio.h"

namespace skyrix {

namespace {

constexpr qsizetype kMaxSeconds = 10 * 60; // a dictation, not a recorder

class MiniaudioCapture : public IAudioCapture {
public:
    ~MiniaudioCapture() override
    {
        stop();
        if (m_contextReady)
            ma_context_uninit(&m_context);
    }

    QList<AudioDevice> devices() override
    {
        QList<AudioDevice> out;
        if (!ensureContext())
            return out;
        ma_device_info *capture = nullptr;
        ma_uint32 count = 0;
        if (ma_context_get_devices(&m_context, nullptr, nullptr, &capture, &count) != MA_SUCCESS)
            return out;
        for (ma_uint32 i = 0; i < count; ++i) {
            const QString name = QString::fromUtf8(capture[i].name);
            out.append({name, name, capture[i].isDefault != 0});
        }
        return out;
    }

    bool start(const QString &deviceId, QString *error) override
    {
        stop();
        if (!ensureContext()) {
            if (error)
                *error = QCoreApplication::translate("Voice", "No audio system is available.");
            return false;
        }
        {
            QMutexLocker lock(&m_mutex);
            m_samples.clear();
            m_samples.reserve(kSampleRate * 30);
        }
        m_level = 0;
        m_count = 0;

        ma_device_config config = ma_device_config_init(ma_device_type_capture);
        config.capture.format = ma_format_f32;
        config.capture.channels = 1;
        config.sampleRate = kSampleRate;
        config.dataCallback = &MiniaudioCapture::onData;
        config.pUserData = this;

        // The chosen device by its name; the default one when it is not there.
        ma_device_id id{};
        if (!deviceId.isEmpty()) {
            ma_device_info *capture = nullptr;
            ma_uint32 count = 0;
            if (ma_context_get_devices(&m_context, nullptr, nullptr, &capture, &count) ==
                MA_SUCCESS)
                for (ma_uint32 i = 0; i < count; ++i)
                    if (QString::fromUtf8(capture[i].name) == deviceId) {
                        id = capture[i].id;
                        config.capture.pDeviceID = &id;
                        break;
                    }
        }
        if (ma_device_init(&m_context, &config, &m_device) != MA_SUCCESS) {
            if (error)
                *error =
                    QCoreApplication::translate("Voice", "The microphone could not be opened.");
            return false;
        }
        if (ma_device_start(&m_device) != MA_SUCCESS) {
            ma_device_uninit(&m_device);
            if (error)
                *error =
                    QCoreApplication::translate("Voice", "The microphone could not be started.");
            return false;
        }
        m_running = true;
        return true;
    }

    std::vector<float> stop() override
    {
        if (m_running.exchange(false))
            ma_device_uninit(&m_device); // waits for the last callback
        m_level = 0;
        QMutexLocker lock(&m_mutex);
        return std::move(m_samples);
    }

    std::vector<float> snapshot() const override
    {
        QMutexLocker lock(&m_mutex);
        return m_samples;
    }
    bool running() const override { return m_running; }
    float level() const override { return m_level; }
    double seconds() const override { return double(m_count) / kSampleRate; }

private:
    bool ensureContext()
    {
        if (!m_contextReady)
            m_contextReady = ma_context_init(nullptr, 0, nullptr, &m_context) == MA_SUCCESS;
        return m_contextReady;
    }

    static void onData(ma_device *device, void *, const void *input, ma_uint32 frames)
    {
        auto *self = static_cast<MiniaudioCapture *>(device->pUserData);
        const auto *in = static_cast<const float *>(input);
        if (!in || frames == 0)
            return;
        double sum = 0;
        for (ma_uint32 i = 0; i < frames; ++i)
            sum += double(in[i]) * in[i];
        // RMS on a speech-friendly scale: quiet talking ~0.3, loud ~1.
        const float rms = float(std::sqrt(sum / frames));
        self->m_level = std::min(1.0f, std::sqrt(rms) * 2.2f);
        QMutexLocker lock(&self->m_mutex);
        if (qsizetype(self->m_samples.size()) >= kMaxSeconds * kSampleRate)
            return;
        self->m_samples.insert(self->m_samples.end(), in, in + frames);
        self->m_count = qint64(self->m_samples.size());
    }

    ma_context m_context{};
    bool m_contextReady = false;
    ma_device m_device{};
    std::atomic_bool m_running{false};
    std::atomic<float> m_level{0};
    std::atomic<qint64> m_count{0};
    mutable QMutex m_mutex;
    std::vector<float> m_samples;
};

} // namespace

std::unique_ptr<IAudioCapture> makeAudioCapture() { return std::make_unique<MiniaudioCapture>(); }

} // namespace skyrix
