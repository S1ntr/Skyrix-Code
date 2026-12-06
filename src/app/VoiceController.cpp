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
    m_meter.setInterval(33);
    connect(&m_meter, &QTimer::timeout, this, &VoiceController::levelChanged);
    m_live.setInterval(900);
    connect(&m_live, &QTimer::timeout, this, &VoiceController::preview);
}

VoiceController::~VoiceController()
{
    if (m_cancel)
        *m_cancel = true;
    cancelDownload();
    m_capture->stop();
}

qreal VoiceController::level() const { return m_capture->level(); }
qreal VoiceController::seconds() const { return m_capture->seconds(); }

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
    QVariantList out;
    for (const AudioDevice &d : m_capture->devices())
        out.append(QVariantMap{{"id", d.id}, {"name", d.name}, {"isDefault", d.isDefault}});
    m_devices = out;
    emit devicesChanged();
}

void VoiceController::setState(const QString &s)
{
    if (s == m_state)
        return;
    m_state = s;
    emit stateChanged();
}

void VoiceController::start()
{
    if (m_state == QLatin1String("recording"))
        return;
    if (m_state == QLatin1String("transcribing") && m_cancel)
        *m_cancel = true; // a new recording wins over the old one's text
    QString error;
    if (!m_capture->start(m_device, &error)) {
        emit failed(error);
        return;
    }
    m_meter.start();
    ++m_session;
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
    ++m_session; // late previews are dropped: the final text follows
    std::vector<float> pcm = m_capture->stop();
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
    m_capture->stop();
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
    if (m_previewBusy || !modelReady() || m_capture->seconds() < 0.8)
        return;
    m_previewBusy = true;
    std::shared_ptr<WhisperTranscriber> t = m_transcriber;
    const QString language = m_previewLanguage.isEmpty() ? m_language : m_previewLanguage;
    const int session = m_session;
    QPointer<VoiceController> self(this);
    QThreadPool::globalInstance()->start([self, t, language, session, pcm = m_capture->snapshot()] {
        const Transcript r = t->transcribe(pcm, language, nullptr, true);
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
    QThreadPool::globalInstance()->start(
        [t] { t->transcribe({}, QStringLiteral("auto"), nullptr); });
}

void VoiceController::transcribe(std::vector<float> pcm)
{
    setState(QStringLiteral("transcribing"));
    auto cancel = std::make_shared<std::atomic_bool>(false);
    m_cancel = cancel;
    std::shared_ptr<WhisperTranscriber> t = m_transcriber;
    const QString language = m_language;
    QPointer<VoiceController> self(this);
    QThreadPool::globalInstance()->start([self, t, cancel, language, pcm = std::move(pcm)] {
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
