#pragma once

#include <QCryptographicHash>
#include <QFile>
#include <QObject>
#include <QPointer>
#include <QThreadPool>
#include <QTimer>
#include <QVariantList>

#include <atomic>
#include <memory>
#include <vector>

#include <QNetworkReply>

class QNetworkAccessManager;

namespace skyrix {

class IAudioCapture;
class LayoutStateStore;
class WhisperTranscriber;

// Voice input for the composer: records the microphone, turns speech into text offline
// (Whisper), hands the text over with transcribed(). The first use downloads the speech
// model; a recording made meanwhile is transcribed once it is there.
// Settings (Settings → Voice input): input device, language (auto-detect or fixed), model.
class VoiceController : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString state READ state NOTIFY stateChanged) // idle | recording | transcribing
    Q_PROPERTY(qreal level READ level NOTIFY levelChanged)   // 0..1 while recording
    Q_PROPERTY(qreal seconds READ seconds NOTIFY levelChanged)
    Q_PROPERTY(QVariantList devices READ devices NOTIFY devicesChanged)
    Q_PROPERTY(QString device READ device WRITE setDevice NOTIFY settingsChanged) // "" = default
    Q_PROPERTY(QString language READ language WRITE setLanguage NOTIFY settingsChanged)
    Q_PROPERTY(QVariantList languages READ languages CONSTANT) // [{code, name}]
    // "Detect automatically" chooses among these (the languages the user speaks).
    Q_PROPERTY(QStringList spoken READ spoken WRITE setSpoken NOTIFY settingsChanged)
    Q_PROPERTY(QString model READ model WRITE setModel NOTIFY settingsChanged)
    Q_PROPERTY(QVariantList models READ models NOTIFY modelsChanged)
    Q_PROPERTY(bool modelReady READ modelReady NOTIFY modelsChanged)
    Q_PROPERTY(bool downloading READ downloading NOTIFY downloadChanged)
    Q_PROPERTY(qreal downloadProgress READ downloadProgress NOTIFY downloadChanged)
    Q_PROPERTY(QString downloadingModel READ downloadingModel NOTIFY downloadChanged)
    Q_PROPERTY(QString lastLanguage READ lastLanguage NOTIFY stateChanged)

public:
    VoiceController(LayoutStateStore *settings, QObject *parent = nullptr);
    ~VoiceController() override;

    QString state() const { return m_state; }
    qreal level() const;
    qreal seconds() const;
    QVariantList devices() const { return m_devices; }
    QString device() const { return m_device; }
    void setDevice(const QString &id);
    QString language() const { return m_language; }
    void setLanguage(const QString &code);
    QVariantList languages() const;
    QStringList spoken() const { return m_spoken; }
    void setSpoken(const QStringList &codes);
    QString model() const { return m_model; }
    void setModel(const QString &id);
    QVariantList models() const;
    bool modelReady() const;
    bool downloading() const { return m_reply != nullptr; }
    qreal downloadProgress() const { return m_progress; }
    QString downloadingModel() const { return m_downloadId; }
    QString lastLanguage() const { return m_lastLanguage; }

    Q_INVOKABLE void start();
    Q_INVOKABLE void stop(); // and transcribe
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void toggle();
    Q_INVOKABLE void refreshDevices();
    Q_INVOKABLE void downloadModel(const QString &id = {});
    Q_INVOKABLE void cancelDownload();
    Q_INVOKABLE void removeModel(const QString &id);

signals:
    void stateChanged();
    void levelChanged();
    void devicesChanged();
    void settingsChanged();
    void modelsChanged();
    void downloadChanged();
    void transcribed(const QString &text, const QString &language);
    // While recording: the text so far (it may still change), about once a second.
    void partial(const QString &text);
    void failed(const QString &message);

private:
    void setState(const QString &s);
    void transcribe(std::vector<float> pcm);
    void warmUp();
    void recorded(std::vector<float> pcm); // a recording ended: to text
    void preview();
    void finishDownload();

    LayoutStateStore *m_settings = nullptr;
    // Opening and closing a microphone takes the system anything from milliseconds to seconds
    // (a Bluetooth headset switching profiles): on a thread of its own, one call at a time.
    std::shared_ptr<IAudioCapture> m_capture;
    QThreadPool m_audio;
    bool m_opening = false; // asked for, not recording yet
    QThreadPool m_speech;   // recognition, behind everything the user sees
    std::shared_ptr<WhisperTranscriber> m_transcriber;
    std::shared_ptr<std::atomic_bool> m_cancel;
    QString m_state = QStringLiteral("idle");
    QString m_lastLanguage;
    QVariantList m_devices;
    QString m_device;
    QString m_language;
    QStringList m_spoken;
    QString m_previewLanguage; // detected once per recording: the draft does not flip
    QString m_model;
    QTimer m_meter;
    QTimer m_live;              // the live preview's tick
    QTimer m_rest;              // voice not used for a while: the model leaves memory
    bool m_previewBusy = false; // one preview at a time; a slow machine just gets fewer
    int m_session = 0;          // a preview of an older recording is dropped
    // A recording waiting for the model download.
    std::vector<float> m_waiting;
    bool m_hasWaiting = false;

    QNetworkAccessManager *m_net = nullptr;
    QPointer<QNetworkReply> m_reply;
    QFile m_part;
    QCryptographicHash m_hash{QCryptographicHash::Sha256};
    QString m_downloadId;
    qreal m_progress = 0;
};

} // namespace skyrix
