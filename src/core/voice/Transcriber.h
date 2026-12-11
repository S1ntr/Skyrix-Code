#pragma once

#include <QMutex>
#include <QString>
#include <QStringList>

#include <atomic>
#include <vector>

struct whisper_context;

namespace skyrix {

struct Transcript {
    QString text;     // "" when nothing was said
    QString language; // the language heard ("cs", "en", …)
    QString error;
};

// Speech to text. Blocking: call it off the UI thread.
class ITranscriber {
public:
    virtual ~ITranscriber() = default;
    // pcm: 16 kHz mono. language: a Whisper code ("cs") or "auto" (detected).
    // fast: a quick draft (greedy decoding) for the live preview.
    virtual Transcript transcribe(const std::vector<float> &pcm, const QString &language,
                                  const std::atomic_bool *cancel, bool fast = false) = 0;
};

// whisper.cpp, offline. The model loads on first use and stays until unload() (or another
// model is chosen).
class WhisperTranscriber : public ITranscriber {
public:
    WhisperTranscriber() = default;
    ~WhisperTranscriber() override;

    void setModelPath(const QString &path); // takes effect on the next transcription
    // "auto" picks among these languages only (the ones the user speaks): Whisper alone
    // weighs 99 and often lands on a neighbour (Slovak, Polish) or flips between them.
    // Empty: any language.
    void setCandidates(const QStringList &codes);
    Transcript transcribe(const std::vector<float> &pcm, const QString &language,
                          const std::atomic_bool *cancel, bool fast = false) override;
    void unload();

    // Joins Whisper's segments, drops its markers for silence and noise ("[BLANK_AUDIO]",
    // "(music)", "*laughs*") and the stray spaces between them.
    // Also drops what Whisper makes up where nobody speaks: lines it learnt from subtitles
    // ("Titulky vytvořil JohnyX", "Subtitles by the Amara.org community", "Thanks for
    // watching!").
    static QString cleanText(const QStringList &segments);
    // Whether a sentence is one of those made-up lines.
    static bool isHallucination(const QString &sentence);
    // The recording without the silence before and after the speech (a little margin
    // kept); empty when nothing louder than the room was said. Whisper invents text in
    // silence, so it only ever hears speech.
    static std::vector<float> trimSilence(const std::vector<float> &pcm);

private:
    QMutex m_mutex;    // the model and its work: held for as long as a transcription takes
    QMutex m_settings; // m_path, m_candidates: never waits for one (set on the UI thread)
    QString m_path;
    QStringList m_candidates;
    QString detectLocked(const std::vector<float> &pcm, int threads);
    QString m_loadedPath;
    whisper_context *m_ctx = nullptr;
};

} // namespace skyrix
