#include "core/voice/Transcriber.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QMutexLocker>
#include <QRegularExpression>
#include <QStringList>
#include <QThread>

#include <algorithm>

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
    const QByteArray lang = language.isEmpty() ? QByteArrayLiteral("auto") : language.toLatin1();
    p.language = lang.constData();
    p.detect_language = false;
    // A glossary as the "previous text": Whisper keeps these English words spelled as English
    // inside Czech (or any other language) instead of writing them the way they sound.
    p.initial_prompt =
        "Skyrix, Composer, Voice input, commit, push, pull request, merge, branch, bug, fix, "
        "deploy, build, frontend, backend, API, JSON, endpoint, refactor, review, settings, "
        "dark mode, React, TypeScript, Python, Rust, Qt, QML, GitHub, Claude, Codex.";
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
    const int langId = whisper_full_lang_id(m_ctx);
    return {cleanText(segments),
            langId >= 0 ? QString::fromLatin1(whisper_lang_str(langId)) : QString(),
            {}};
}

} // namespace skyrix
