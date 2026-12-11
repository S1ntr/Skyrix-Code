#include "core/voice/Transcriber.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QMutexLocker>
#include <QRegularExpression>
#include <QStringList>
#include <QThread>

#include <algorithm>
#include <cmath>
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
    QMutexLocker lock(&m_settings);
    m_path = path;
}

void WhisperTranscriber::setCandidates(const QStringList &codes)
{
    QMutexLocker lock(&m_settings);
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
    QStringList candidates;
    {
        QMutexLocker lock(&m_settings);
        candidates = m_candidates;
    }
    int best = -1;
    for (const QString &code : std::as_const(candidates)) {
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

namespace {

// Credits Whisper learnt from subtitle files (its training data has many, at the end of
// films where nobody speaks): it writes them over silence and noise, sometimes after real
// speech. Nobody dictates these, so they go wherever they appear, to the end of their sentence.
const QRegularExpression &subtitleCredits()
{
    static const QRegularExpression re(
        QStringLiteral(
            R"((?:\b(?:české|slovenské|czech|slovak)\s+)?\btitulky\s+(?:pro\s+vás\s+|do\s+češtiny\s+)?)"
            R"((?:vytvořil|vytvořila|vytvořili|vytvoril|vytvorila|vytvorili|přeložil|přeložila|)"
            R"(preložil|preložila|připravil|připravila|pripravil|zpracoval|zpracovala|zajistil|)"
            R"(zajistila|udělal|udělala|vyrobil|vyrobila|by)\b[^.!?…\n]*[.!?…]*)"
            R"(|\b(?:www\.)?titulky\.com\b[^.!?…\n]*[.!?…]*)"
            R"(|\b[^.!?…\n]*\bamara\.org\b[^.!?…\n]*[.!?…]*)"
            R"(|\bsubtitles?\s+(?:by|created\s+by|made\s+by|provided\s+by|done\s+by)\b[^.!?…\n]*[.!?…]*)"
            R"(|\bnapisy\s+(?:stworzone|wykonane|przygotowane|przygotował|zrobione|by)\b[^.!?…\n]*[.!?…]*)"
            R"(|\buntertitel(?:ung)?\s+(?:im\s+auftrag|der\s+amara|von|durch)\b[^.!?…\n]*[.!?…]*)"
            R"(|\bsous-titr(?:es|age)\s+(?:réalisés?|par|faits?)\b[^.!?…\n]*[.!?…]*)"
            R"(|\bsottotitoli\s+(?:creati|a\s+cura|di)\b[^.!?…\n]*[.!?…]*)"
            R"(|\bsubtítulos\s+(?:realizados|creados|por|hechos)\b[^.!?…\n]*[.!?…]*)"
            R"(|(?:редактор\s+)?субтитр\w*\s+(?:сделал|создал|создавал|подготовил|делал)[^.!?…\n]*[.!?…]*)"),
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    return re;
}

// Closing lines of videos: made up only when they are a whole sentence of their own (in a
// sentence with other words they are the user's).
const QRegularExpression &videoOutros()
{
    static const QRegularExpression re(
        QStringLiteral(
            R"(^\W*(?:(?:moc\s+|mockrát\s+)?(?:děkuj\w*|díky|dík|ďakuj\w*|vďaka)\s+(?:vám\s+|ti\s+)?(?:moc\s+|pekne\s+)?za\s+)"
            R"((?:pozornost|pozornosť|zhlédnutí|shlédnutí|sledování|pozretie|sledovanie|pozorność)|)"
            R"(nezapomeňte\s+(?:odebírat|dát\s+like)\b.*|odebírejte\b.*|)"
            R"((?:thanks|thank\s+you)(?:\s+so\s+much|\s+very\s+much)?\s+for\s+watching|)"
            R"(please\s+subscribe\b.*|(?:like\s+and\s+)?subscribe\s+to\s+(?:my|the|our)\s+channel\b.*|)"
            R"(see\s+you\s+in\s+the\s+next\s+(?:video|one)|)"
            R"((?:vielen\s+)?dank\s+(?:fürs|für\s+das)\s+zuschauen|)"
            R"(dzięki\s+za\s+obejrzenie|dziękuję\s+za\s+obejrzenie|)"
            R"(merci\s+d'avoir\s+regardé(?:\s+cette\s+vidéo)?|)"
            R"(gracias\s+por\s+ver(?:\s+el\s+video)?|)"
            R"(спасибо\s+за\s+просмотр)\W*$)"),
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::UseUnicodePropertiesOption);
    return re;
}

} // namespace

bool WhisperTranscriber::isHallucination(const QString &sentence)
{
    const QString s = sentence.trimmed();
    if (s.isEmpty())
        return false;
    if (videoOutros().match(s).hasMatch())
        return true;
    // The whole sentence is a credit (nothing of the user's left once it is taken out).
    QString rest = s;
    rest.remove(subtitleCredits());
    return rest != s &&
           rest.trimmed()
               .remove(QRegularExpression(QStringLiteral(R"(\W)"),
                                          QRegularExpression::UseUnicodePropertiesOption))
               .isEmpty();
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
    text.remove(subtitleCredits());
    // Sentence by sentence: a made-up closing line of its own goes.
    static const QRegularExpression sentences(QStringLiteral(R"([^.!?…]+(?:[.!?…]+|$))"));
    QString kept;
    for (auto it = sentences.globalMatch(text); it.hasNext();) {
        const QString sentence = it.next().captured(0);
        if (!isHallucination(sentence))
            kept += sentence;
    }
    text = kept.simplified();
    // Space before punctuation left by a removed marker, and punctuation left alone.
    static const QRegularExpression beforePunct(QStringLiteral(R"(\s+([,.!?;:]))"));
    text.replace(beforePunct, QStringLiteral("\\1"));
    static const QRegularExpression onlyPunct(QStringLiteral(R"(^[\s.,!?;:…-]+$)"));
    if (onlyPunct.match(text).hasMatch())
        text.clear();
    return text;
}

std::vector<float> WhisperTranscriber::trimSilence(const std::vector<float> &pcm)
{
    constexpr size_t frame = 320; // 20 ms at 16 kHz
    const size_t frames = pcm.size() / frame;
    if (frames == 0)
        return {};
    std::vector<float> rms(frames);
    for (size_t f = 0; f < frames; ++f) {
        double sum = 0;
        for (size_t i = f * frame; i < (f + 1) * frame; ++i)
            sum += double(pcm[i]) * double(pcm[i]);
        rms[f] = float(std::sqrt(sum / double(frame)));
    }
    // The room: the quieter frames (there are always pauses around and between words).
    std::vector<float> sorted = rms;
    const size_t at = sorted.size() / 5;
    std::nth_element(sorted.begin(), sorted.begin() + std::ptrdiff_t(at), sorted.end());
    const float room = sorted[at];
    // Speech: clearly over the room, and over a floor a quiet microphone still clears
    // (-52 dBFS); a constant noise (a fan) raises the bar with it.
    const float bar = std::max(room * 2.5f, 0.0025f);
    size_t first = frames, last = 0, voiced = 0;
    for (size_t f = 0; f < frames; ++f) {
        if (rms[f] < bar)
            continue;
        ++voiced;
        first = std::min(first, f);
        last = f;
    }
    if (voiced < 8) // under 160 ms over the room: a click, a breath, nothing said
        return {};
    // Margins: soft starts and endings of words are under the bar.
    const size_t from = first > 18 ? (first - 18) * frame : 0;       // 360 ms
    const size_t to = std::min(pcm.size(), (last + 1 + 30) * frame); // 600 ms
    return {pcm.begin() + std::ptrdiff_t(from), pcm.begin() + std::ptrdiff_t(to)};
}

Transcript WhisperTranscriber::transcribe(const std::vector<float> &pcm, const QString &language,
                                          const std::atomic_bool *cancel, bool fast)
{
    QMutexLocker lock(&m_mutex);
    QString path;
    {
        QMutexLocker settings(&m_settings);
        path = m_path;
    }
    if (path.isEmpty() || !QFileInfo(path).isFile())
        return {
            {}, {}, QCoreApplication::translate("Voice", "The speech model is not downloaded.")};
    if (m_ctx && m_loadedPath != path) {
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
        m_ctx = whisper_init_from_file_with_params(path.toLocal8Bit().constData(), cp);
        if (!m_ctx)
            return {{},
                    {},
                    QCoreApplication::translate(
                        "Voice", "The speech model could not be loaded (damaged file?).")};
        m_loadedPath = path;
    }
    if (pcm.size() < size_t(0.3 * 16000)) // under 0.3 s: nothing said
        return {};
    // Only the speech: in silence Whisper makes text up (subtitle credits and the like).
    const std::vector<float> speech = trimSilence(pcm);
    if (speech.empty())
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
        if (const QString d = detectLocked(speech, p.n_threads); !d.isEmpty())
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

    // Each window on its own: text made up in one is not carried into the next.
    p.no_context = true;
    if (whisper_full(m_ctx, p, speech.data(), int(speech.size())) != 0)
        return {{},
                {},
                cancel && *cancel
                    ? QString()
                    : QCoreApplication::translate("Voice", "Speech recognition failed.")};
    QStringList segments;
    for (int i = 0; i < whisper_full_n_segments(m_ctx); ++i) {
        // A window Whisper itself takes for no speech: whatever it wrote there is made up.
        if (whisper_full_get_segment_no_speech_prob(m_ctx, i) > 0.8f)
            continue;
        segments << QString::fromUtf8(whisper_full_get_segment_text(m_ctx, i));
    }
    return {cleanText(segments), chosen == QLatin1String("auto") ? QString() : chosen, {}};
}

} // namespace skyrix
