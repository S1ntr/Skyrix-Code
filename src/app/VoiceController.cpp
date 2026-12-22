#include "app/VoiceController.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QLocale>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QThreadPool>

#include "core/LayoutStateStore.h"
#include "core/voice/SpeechModels.h"
#include "core/voice/Transcriber.h"
#include "platform/AudioCapture.h"

namespace skyrix {

VoiceController::VoiceController(LayoutStateStore *settings, QObject *parent)
    : QObject(parent), m_settings(settings), m_capture(makeAudioCapture()),
      m_transcriber(std::make_shared<WhisperTranscriber>())
{
    auto value = [this](const char *key, const QString &fallback) {
        return m_settings ? m_settings->globalValue(QLatin1String(key), fallback).toString()
                          : fallback;
    };
    m_device = value("voice.device", QString());
    m_language = value("voice.language", QStringLiteral("auto"));
    m_model = speech::model(value("voice.model", speech::defaultModelId())).id;
    // The languages to detect among: the system's and English, until the user says otherwise.
    QString system = QLocale::system().name().section(QLatin1Char('_'), 0, 0);
    QStringList spoken{system, QStringLiteral("en")};
    spoken.removeAll(QString());
    spoken.removeDuplicates();
    const QString stored = value("voice.spoken", QString());
    m_spoken = stored.isEmpty() ? spoken : stored.split(QLatin1Char(','), Qt::SkipEmptyParts);
    m_transcriber->setCandidates(m_spoken);
    m_transcriber->setModelPath(speech::pathOf(speech::model(m_model)));
    m_audio.setMaxThreadCount(1);
    m_audio.setExpiryTimeout(-1); // the same thread opens and closes the device
    m_speech.setMaxThreadCount(2);
    m_speech.setThreadPriority(QThread::LowPriority);
    m_meter.setInterval(33);
    connect(&m_meter, &QTimer::timeout, this, &VoiceController::levelChanged);
    m_live.setInterval(900);
    connect(&m_live, &QTimer::timeout, this, &VoiceController::preview);
    // A large model takes a gigabyte or more; it loads again while the user speaks.
    m_rest.setSingleShot(true);
    m_rest.setInterval(5 * 60 * 1000);
    connect(&m_rest, &QTimer::timeout, this,
            [this] { m_speech.start([t = m_transcriber] { t->unload(); }); });
}

VoiceController::~VoiceController()
{
    if (m_cancel)
        *m_cancel = true;
    cancelDownload();
    // Recognition first (it holds the device for its live preview), then the device goes
    // on the thread that opened it, as the last owner.
    m_speech.clear();
    m_speech.waitForDone();
    m_audio.start([capture = std::move(m_capture)]() mutable {
        capture->stop();
        capture.reset();
    });
    m_audio.waitForDone();
}

// While the device opens, what the last recording left there is not this one's.
qreal VoiceController::level() const
{
    return m_opening || !m_capture ? 0.0 : qreal(m_capture->level());
}
qreal VoiceController::seconds() const
{
    return m_opening || !m_capture ? 0.0 : m_capture->seconds();
}

void VoiceController::setDevice(const QString &id)
{
    if (id == m_device)
        return;
    m_device = id;
    if (m_settings)
        m_settings->setGlobalValue(QStringLiteral("voice.device"), id);
    emit settingsChanged();
}

void VoiceController::setLanguage(const QString &code)
{
    const QString c = code.isEmpty() ? QStringLiteral("auto") : code;
    if (c == m_language)
        return;
    m_language = c;
    if (m_settings)
        m_settings->setGlobalValue(QStringLiteral("voice.language"), c);
    emit settingsChanged();
}

void VoiceController::setModel(const QString &id)
{
    const QString m = speech::model(id).id;
    if (m == m_model)
        return;
    m_model = m;
    m_transcriber->setModelPath(speech::pathOf(speech::model(m)));
    if (m_settings)
        m_settings->setGlobalValue(QStringLiteral("voice.model"), m);
    emit settingsChanged();
    emit modelsChanged();
}

void VoiceController::setSpoken(const QStringList &codes)
{
    QStringList c = codes;
    c.removeDuplicates();
    c.removeAll(QString());
    if (c == m_spoken)
        return;
    m_spoken = c;
    m_transcriber->setCandidates(c);
    if (m_settings)
        m_settings->setGlobalValue(QStringLiteral("voice.spoken"), c.join(QLatin1Char(',')));
    emit settingsChanged();
}

QVariantList VoiceController::languages() const
{
    static const QVariantList cached = [] {
        QVariantList out;
        for (const speech::Language &l : speech::languages())
            out.append(QVariantMap{{"code", l.code}, {"name", l.name}});
        return out;
    }();
    return cached;
}

QVariantList VoiceController::models() const
{
    QVariantList out;
    for (const SpeechModel &m : speech::models())
        out.append(QVariantMap{{"id", m.id},
                               {"label", m.label},
                               {"sizeMb", int(m.size / (1000 * 1000))},
                               {"installed", speech::installed(m)},
                               {"recommended", m.recommended}});
    return out;
}

bool VoiceController::modelReady() const { return speech::installed(speech::model(m_model)); }

void VoiceController::refreshDevices()
{
    QPointer<VoiceController> self(this);
    m_audio.start([self, capture = m_capture] {
        QVariantList out;
        for (const AudioDevice &d : capture->devices())
            out.append(QVariantMap{{"id", d.id}, {"name", d.name}, {"isDefault", d.isDefault}});
        QMetaObject::invokeMethod(
            qApp,
            [self, out] {
                if (!self)
                    return;
                self->m_devices = out;
                emit self->devicesChanged();
            },
            Qt::QueuedConnection);
    });
}

void VoiceController::setState(const QString &s)
{
    if (s == m_state)
        return;
    m_state = s;
    if (s == QLatin1String("idle"))
        m_rest.start();
    else
        m_rest.stop();
    emit stateChanged();
}

void VoiceController::start()
{
    if (m_state == QLatin1String("recording"))
        return;
    if (m_state == QLatin1String("transcribing") && m_cancel)
        *m_cancel = true; // a new recording wins over the old one's text
    const int session = ++m_session;
    m_opening = true;
    QPointer<VoiceController> self(this);
    m_audio.start([self, session, capture = m_capture, device = m_device] {
        QString error;
        const bool ok = capture->start(device, &error);
        QMetaObject::invokeMethod(
            qApp,
            [self, session, ok, error] {
                if (!self || session != self->m_session) // stopped or cancelled meanwhile
                    return;
                self->m_opening = false;
                if (ok)
                    return;
                self->m_meter.stop();
                self->m_live.stop();
                emit self->failed(error);
                self->setState(QStringLiteral("idle"));
            },
            Qt::QueuedConnection);
    });
    m_meter.start();
    m_previewBusy = false;
    m_previewLanguage.clear();
    setState(QStringLiteral("recording"));
    m_live.start();
    if (modelReady())
        warmUp(); // the model loads while the user speaks
    else if (!downloading())
        downloadModel(); // the first use: it comes while the user speaks
}

void VoiceController::stop()
{
    if (m_state != QLatin1String("recording"))
        return;
    m_meter.stop();
    m_live.stop();
    m_opening = false;
    const int session = ++m_session; // late previews are dropped: the final text follows
    setState(QStringLiteral("transcribing"));
    QPointer<VoiceController> self(this);
    m_audio.start([self, session, capture = m_capture] {
        auto pcm = std::make_shared<std::vector<float>>(capture->stop());
        QMetaObject::invokeMethod(
            qApp,
            [self, session, pcm] {
                if (self && session == self->m_session) // not cancelled, no newer recording
                    self->recorded(std::move(*pcm));
            },
            Qt::QueuedConnection);
    });
}

void VoiceController::recorded(std::vector<float> pcm)
{
    emit levelChanged();
    if (!modelReady()) {
        // Transcribed when the download is done.
        m_waiting = std::move(pcm);
        m_hasWaiting = true;
        setState(QStringLiteral("transcribing"));
        if (!downloading())
            downloadModel();
        return;
    }
    transcribe(std::move(pcm));
}

void VoiceController::cancel()
{
    m_meter.stop();
    m_live.stop();
    ++m_session;
    m_opening = false;
    m_audio.start([capture = m_capture] { capture->stop(); });
    if (m_cancel)
        *m_cancel = true;
    m_hasWaiting = false;
    m_waiting.clear();
    emit levelChanged();
    setState(QStringLiteral("idle"));
}

void VoiceController::toggle()
{
    if (m_state == QLatin1String("recording"))
        stop();
    else
        start();
}

void VoiceController::preview()
{
    if (m_previewBusy || !modelReady() || seconds() < 0.8)
        return;
    m_previewBusy = true;
    std::shared_ptr<WhisperTranscriber> t = m_transcriber;
    const QString language = m_previewLanguage.isEmpty() ? m_language : m_previewLanguage;
    const int session = m_session;
    QPointer<VoiceController> self(this);
    m_speech.start([self, t, language, session, capture = m_capture] {
        const Transcript r = t->transcribe(capture->snapshot(), language, nullptr, true);
        QMetaObject::invokeMethod(
            qApp,
            [self, session, r] {
                if (!self)
                    return;
                self->m_previewBusy = false;
                if (session != self->m_session || !r.error.isEmpty() || r.text.isEmpty())
                    return;
                // Two seconds of speech are enough to know the language for the rest.
                if (self->m_previewLanguage.isEmpty() && self->m_capture->seconds() >= 2.0)
                    self->m_previewLanguage = r.language;
                emit self->partial(r.text);
            },
            Qt::QueuedConnection);
    });
}

void VoiceController::warmUp()
{
    std::shared_ptr<WhisperTranscriber> t = m_transcriber;
    m_speech.start([t] { t->transcribe({}, QStringLiteral("auto"), nullptr); });
}

void VoiceController::transcribe(std::vector<float> pcm)
{
    setState(QStringLiteral("transcribing"));
    auto cancel = std::make_shared<std::atomic_bool>(false);
    m_cancel = cancel;
    std::shared_ptr<WhisperTranscriber> t = m_transcriber;
    const QString language = m_language;
    QPointer<VoiceController> self(this);
    m_speech.start([self, t, cancel, language, pcm = std::move(pcm)] {
        const Transcript r = t->transcribe(pcm, language, cancel.get());
        QMetaObject::invokeMethod(
            qApp,
            [self, cancel, r] {
                if (!self || *cancel) // cancelled or replaced
                    return;
                self->m_lastLanguage = r.language;
                // The text first: the composer that asked still knows it is its own.
                if (!r.error.isEmpty())
                    emit self->failed(r.error);
                else if (!r.text.isEmpty())
                    emit self->transcribed(r.text, r.language);
                self->setState(QStringLiteral("idle"));
            },
            Qt::QueuedConnection);
    });
}

// --- Model download ----------------------------------------------------------

void VoiceController::downloadModel(const QString &idIn)
{
    const SpeechModel m = speech::model(idIn.isEmpty() ? m_model : idIn);
    if (speech::installed(m) || (downloading() && m_downloadId == m.id))
        return;
    cancelDownload();
    QDir().mkpath(speech::modelsDir());
    m_part.setFileName(speech::pathOf(m) + QStringLiteral(".part"));
    if (!m_part.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        emit failed(tr("Cannot write the speech model to %1.")
                        .arg(QDir::toNativeSeparators(speech::modelsDir())));
        return;
    }
    m_hash.reset();
    if (!m_net)
        m_net = new QNetworkAccessManager(this);
    QNetworkRequest req{QUrl(m.url)};
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                     QNetworkRequest::NoLessSafeRedirectPolicy);
    m_downloadId = m.id;
    m_progress = 0;
    m_reply = m_net->get(req);
    connect(m_reply, &QNetworkReply::readyRead, this, [this] {
        const QByteArray chunk = m_reply->readAll();
        m_hash.addData(chunk);
        m_part.write(chunk);
    });
    connect(m_reply, &QNetworkReply::downloadProgress, this,
            [this, size = m.size](qint64 got, qint64 total) {
                m_progress = qreal(got) / qreal(total > 0 ? total : size);
                emit downloadChanged();
            });
    connect(m_reply, &QNetworkReply::finished, this, &VoiceController::finishDownload);
    emit downloadChanged();
}

void VoiceController::finishDownload()
{
    QNetworkReply *reply = m_reply;
    if (!reply)
        return;
    m_reply = nullptr;
    reply->deleteLater();
    const SpeechModel m = speech::model(m_downloadId);
    m_part.write(reply->readAll());
    m_part.close();
    QString error;
    if (reply->error() == QNetworkReply::OperationCanceledError) {
        m_part.remove();
    } else if (reply->error() != QNetworkReply::NoError) {
        error = tr("The speech model could not be downloaded: %1").arg(reply->errorString());
    } else if (m_part.size() != m.size ||
               QString::fromLatin1(m_hash.result().toHex()) != m.sha256) {
        error = tr("The downloaded speech model is damaged. Try again.");
    } else {
        QFile::remove(speech::pathOf(m));
        if (!m_part.rename(speech::pathOf(m)))
            error = tr("The speech model could not be saved.");
    }
    if (!error.isEmpty())
        m_part.remove();
    m_downloadId.clear();
    m_progress = 0;
    emit downloadChanged();
    emit modelsChanged();
    if (!error.isEmpty()) {
        if (m_hasWaiting) {
            m_hasWaiting = false;
            m_waiting.clear();
            setState(QStringLiteral("idle"));
        }
        emit failed(error);
        return;
    }
    if (m_hasWaiting && modelReady()) {
        m_hasWaiting = false;
        transcribe(std::move(m_waiting));
        m_waiting.clear();
    }
}

void VoiceController::cancelDownload()
{
    if (m_reply)
        m_reply->abort(); // finished() cleans up
}

void VoiceController::removeModel(const QString &id)
{
    const SpeechModel m = speech::model(id);
    if (m.id == m_model)
        m_transcriber->unload();
    QFile::remove(speech::pathOf(m));
    emit modelsChanged();
}

} // namespace skyrix
