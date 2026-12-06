#include "core/voice/Transcriber.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QMutexLocker>
#include <QRegularExpression>
#include <QStringList>
#include <QThread>

#include <algorithm>
#include <mutex>

#include "ggml-backend.h"
#include "whisper.h"

namespace skyrix {

namespace {

void quietLog(ggml_log_level, const char *, void *) {}

} // namespace

WhisperTranscriber::~WhisperTranscriber() { unload(); }

void WhisperTranscriber::setModelPath(const QString &path)
{
    QMutexLocker lock(&m_mutex);
    m_path = path;
}

void WhisperTranscriber::setCandidates(const QStringList &codes)
{
    QMutexLocker lock(&m_mutex);
    m_candidates = codes;
}

QString WhisperTranscriber::detectLocked(const std::vector<float> &pcm, int threads)
{
    // The first 30 s are what Whisper listens to for the language.
    const int n = int(std::min<size_t>(pcm.size(), size_t(30 * 16000)));
    if (whisper_pcm_to_mel(m_ctx, pcm.data(), n, threads) != 0)
        return {};
    std::vector<float> probs(size_t(whisper_lang_max_id() + 1), 0.0f);
    if (whisper_lang_auto_detect(m_ctx, 0, threads, probs.data()) < 0)
        return {};
    int best = -1;
    for (const QString &code : std::as_const(m_candidates)) {
        const int id = whisper_lang_id(code.toLatin1().constData());
        if (id >= 0 && (best < 0 || probs[size_t(id)] > probs[size_t(best)]))
            best = id;
    }
    if (best < 0) // no usable candidates: Whisper's own choice
        best = int(std::max_element(probs.begin(), probs.end()) - probs.begin());
    return QString::fromLatin1(whisper_lang_str(best));
}

void WhisperTranscriber::unload()
{
    QMutexLocker lock(&m_mutex);
    if (m_ctx)
        whisper_free(m_ctx);
    m_ctx = nullptr;
    m_loadedPath.clear();
}

QString WhisperTranscriber::cleanText(const QStringList &segments)
{
    QString text = segments.join(QLatin1Char(' '));
    // Markers Whisper writes for what is not speech.
    static const QRegularExpression markers(
        QStringLiteral(
            R"(\[[^\]]*\]|\((?:[^()]*(?:music|hudba|silence|ticho|noise|laugh|smích|applause|potlesk|inaudible|nesrozumiteln)[^()]*)\)|\*[^*]{1,40}\*)"),
        QRegularExpression::CaseInsensitiveOption);
    text.remove(markers);
    text = text.simplified();
    // Space before punctuation left by a removed marker.
    static const QRegularExpression beforePunct(QStringLiteral(R"(\s+([,.!?;:]))"));
    text.replace(beforePunct, QStringLiteral("\\1"));
    return text;
}

Transcript WhisperTranscriber::transcribe(const std::vector<float> &pcm, const QString &language,
                                          const std::atomic_bool *cancel, bool fast)
{
    QMutexLocker lock(&m_mutex);
    if (m_path.isEmpty() || !QFileInfo(m_path).isFile())
        return {
            {}, {}, QCoreApplication::translate("Voice", "The speech model is not downloaded.")};
    if (m_ctx && m_loadedPath != m_path) {
        whisper_free(m_ctx);
        m_ctx = nullptr;
    }
    if (!m_ctx) {
        whisper_log_set(&quietLog, nullptr);
        // The CPU backend and, with a Vulkan driver, the GPU one: what loads, is used.
        static std::once_flag backends;
        std::call_once(backends, [] { ggml_backend_load_all(); });
        whisper_context_params cp = whisper_context_default_params();
        cp.flash_attn = true;
        m_ctx = whisper_init_from_file_with_params(m_path.toLocal8Bit().constData(), cp);
        if (!m_ctx)
            return {{},
                    {},
                    QCoreApplication::translate(
                        "Voice", "The speech model could not be loaded (damaged file?).")};
        m_loadedPath = m_path;
    }
    if (pcm.size() < size_t(0.3 * 16000)) // under 0.3 s: nothing said
        return {};

    whisper_full_params p =
        whisper_full_default_params(fast ? WHISPER_SAMPLING_GREEDY : WHISPER_SAMPLING_BEAM_SEARCH);
    p.beam_search.beam_size = 5; // the final text: noticeably better than greedy for Czech
    // Half the cores at most: dictation must not take the whole machine.
    p.n_threads = std::clamp(QThread::idealThreadCount() / 2, 1, 6);
    p.print_progress = false;
    p.print_realtime = false;
    p.print_special = false;
    p.print_timestamps = false;
    p.no_timestamps = true;
    p.translate = false; // never into English: the user's own words
    p.suppress_blank = true;
    p.suppress_nst = true;
    QString chosen = language.isEmpty() ? QStringLiteral("auto") : language;
    if (chosen == QLatin1String("auto"))
        if (const QString d = detectLocked(pcm, p.n_threads); !d.isEmpty())
            chosen = d;
    const QByteArray lang = chosen.toLatin1();
    p.language = lang.constData();
    p.detect_language = false;
    // The "previous text" sets the style: a sentence in the language itself with English
    // terms in it, so Whisper writes proper diacritics and punctuation and keeps the English
    // words as English instead of spelling them the way they sound.
    const char *glossary =
        "Skyrix, Composer, Voice input, commit, push, pull request, merge, branch, bug, fix, "
        "deploy, build, frontend, backend, API, JSON, endpoint, refactor, review, settings, "
        "dark mode, React, TypeScript, Python, Rust, Qt, QML, GitHub, Claude, Codex.";
    if (chosen == QLatin1String("cs"))
        p.initial_prompt =
            "Ahoj, potřebuju, abys v projektu Skyrix opravil ten bug v Composer, udělal "
            "refactor backendu a pak commit a push na GitHub. Zkontroluj taky settings, "
            "dark mode a Voice input v React a TypeScript.";
    else if (chosen == QLatin1String("sk"))
        p.initial_prompt =
            "Ahoj, potrebujem, aby si v projekte Skyrix opravil ten bug v Composer, urobil "
            "refactor backendu a potom commit a push na GitHub.";
    else
        p.initial_prompt = glossary;
    p.abort_callback = [](void *data) {
        const auto *c = static_cast<const std::atomic_bool *>(data);
        return c && c->load();
    };
    p.abort_callback_user_data = const_cast<std::atomic_bool *>(cancel);

    if (whisper_full(m_ctx, p, pcm.data(), int(pcm.size())) != 0)
        return {{},
                {},
                cancel && *cancel
                    ? QString()
                    : QCoreApplication::translate("Voice", "Speech recognition failed.")};
    QStringList segments;
    for (int i = 0; i < whisper_full_n_segments(m_ctx); ++i)
        segments << QString::fromUtf8(whisper_full_get_segment_text(m_ctx, i));
    return {cleanText(segments), chosen == QLatin1String("auto") ? QString() : chosen, {}};
}

} // namespace skyrix
