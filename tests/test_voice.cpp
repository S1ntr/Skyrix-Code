#include <QtTest>

#include "core/voice/SpeechModels.h"
#include "core/voice/Transcriber.h"
#include "platform/AudioCapture.h"

using namespace skyrix;

namespace {

// 16-bit PCM WAV (any rate, mono or stereo) as 16 kHz mono floats.
std::vector<float> readWav(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const QByteArray d = f.readAll();
    auto u16 = [&](qsizetype at) { return quint16(uchar(d[at]) | uchar(d[at + 1]) << 8); };
    auto u32 = [&](qsizetype at) { return quint32(u16(at) | quint32(u16(at + 2)) << 16); };
    int channels = 1, rate = 16000;
    qsizetype pos = 12, dataAt = -1, dataLen = 0;
    while (pos + 8 <= d.size()) {
        const QByteArray id = d.mid(pos, 4);
        const quint32 len = u32(pos + 4);
        if (id == "fmt ") {
            channels = u16(pos + 10);
            rate = int(u32(pos + 12));
        } else if (id == "data") {
            dataAt = pos + 8;
            dataLen = std::min<qsizetype>(len, d.size() - dataAt);
            break;
        }
        pos += 8 + len + (len & 1);
    }
    if (dataAt < 0)
        return {};
    const qsizetype frames = dataLen / (2 * channels);
    std::vector<float> mono(static_cast<size_t>(frames));
    for (qsizetype i = 0; i < frames; ++i)
        mono[size_t(i)] = qint16(u16(dataAt + i * 2 * channels)) / 32768.0f;
    std::vector<float> out;
    const double step = double(rate) / 16000.0;
    for (double t = 0; t < double(frames - 1); t += step) {
        const auto i = qsizetype(t);
        const double k = t - double(i);
        out.push_back(float(mono[size_t(i)] * (1 - k) + mono[size_t(i + 1)] * k));
    }
    return out;
}

} // namespace

class TestVoice : public QObject {
    Q_OBJECT
private slots:
    void cleansWhisperMarkers()
    {
        QCOMPARE(WhisperTranscriber::cleanText({" [BLANK_AUDIO]"}), QString());
        QCOMPARE(WhisperTranscriber::cleanText({" Ahoj, (hudba) jak se máš?", " [Music]"}),
                 QString("Ahoj, jak se máš?"));
        QCOMPARE(WhisperTranscriber::cleanText({" Fix the login *laughs* page ."}),
                 QString("Fix the login page."));
        // Ordinary parentheses stay.
        QCOMPARE(WhisperTranscriber::cleanText({" Call foo (the helper) first."}),
                 QString("Call foo (the helper) first."));
    }

    void dropsSubtitleHallucinations()
    {
        // Alone (silence), glued to real speech, with and without punctuation.
        QCOMPARE(WhisperTranscriber::cleanText({" Titulky vytvořil JohnyX"}), QString());
        QCOMPARE(WhisperTranscriber::cleanText({" Titulky vytvořil Johny X."}), QString());
        QCOMPARE(WhisperTranscriber::cleanText(
                     {" Oprav ten bug v Composer.", " Titulky vytvořil JohnyX"}),
                 QString("Oprav ten bug v Composer."));
        QCOMPARE(WhisperTranscriber::cleanText({" Oprav ten bug Titulky vytvořil JohnyX"}),
                 QString("Oprav ten bug"));
        QCOMPARE(WhisperTranscriber::cleanText({" České titulky vytvořila Jana."}), QString());
        QCOMPARE(WhisperTranscriber::cleanText({" Titulky preložil Peter."}), QString());
        QCOMPARE(WhisperTranscriber::cleanText({" www.titulky.com"}), QString());
        QCOMPARE(WhisperTranscriber::cleanText({" Subtitles by the Amara.org community"}),
                 QString());
        QCOMPARE(WhisperTranscriber::cleanText({" Fix the build.", " Thanks for watching!"}),
                 QString("Fix the build."));
        QCOMPARE(WhisperTranscriber::cleanText({" Děkuji za pozornost."}), QString());
        QCOMPARE(WhisperTranscriber::cleanText({" Untertitel im Auftrag des ZDF, 2021"}),
                 QString());
        QCOMPARE(WhisperTranscriber::cleanText({" Napisy stworzone przez społeczność Amara.org"}),
                 QString());
        // The user's own words stay: the phrases inside a sentence of theirs.
        QCOMPARE(WhisperTranscriber::cleanText({" Přidej titulky do videa a děkuji za pomoc."}),
                 QString("Přidej titulky do videa a děkuji za pomoc."));
        QCOMPARE(WhisperTranscriber::cleanText({" Napiš test, který řekne thanks for watching."}),
                 QString("Napiš test, který řekne thanks for watching."));
        QVERIFY(!WhisperTranscriber::isHallucination("Titulky jsou rozbité, oprav je."));
    }

    void trimsSilenceAroundSpeech()
    {
        // Silence only (a faint hiss): nothing to transcribe.
        std::vector<float> quiet(16000 * 3);
        for (size_t i = 0; i < quiet.size(); ++i)
            quiet[i] = 0.0005f * float(std::sin(double(i) * 0.37));
        QVERIFY(WhisperTranscriber::trimSilence(quiet).empty());
        // A click is not speech.
        std::vector<float> click = quiet;
        for (size_t i = 16000; i < 16000 + 640; ++i)
            click[i] = 0.3f;
        QVERIFY(WhisperTranscriber::trimSilence(click).empty());
        // One second of "speech" in the middle of four: about it and its margins are kept.
        std::vector<float> pcm(16000 * 4);
        for (size_t i = 0; i < pcm.size(); ++i)
            pcm[i] = 0.0005f * float(std::sin(double(i) * 0.37));
        for (size_t i = 16000 * 2; i < 16000 * 3; ++i)
            pcm[i] = 0.1f * float(std::sin(double(i) * 0.05));
        const std::vector<float> speech = WhisperTranscriber::trimSilence(pcm);
        QVERIFY(speech.size() > 16000);
        QVERIFY(speech.size() < size_t(16000 * 2.1));
    }

    void languagesHaveNativeNames()
    {
        const QList<speech::Language> all = speech::languages();
        QVERIFY(all.size() >= 90);
        bool cs = false, en = false;
        for (const speech::Language &l : all) {
            cs = cs || (l.code == "cs" && l.name == QString("Čeština – Czech"));
            en = en || (l.code == "en" && l.name.startsWith("English"));
        }
        QVERIFY(cs);
        QVERIFY(en);
    }

    void modelCatalog()
    {
        const SpeechModel m = speech::model("nope");
        QCOMPARE(m.id, speech::defaultModelId());
        QVERIFY(m.recommended);
        QVERIFY(m.url.startsWith("https://huggingface.co/"));
        QCOMPARE(m.sha256.size(), 64);
    }

    // With the model downloaded and SKYRIX_VOICE_SAMPLES pointing at cs.wav / en.wav /
    // mix.wav (spoken test sentences): real recognition, Czech, English and both mixed.
    void recognizesCzechEnglishAndMixed_data()
    {
        QTest::addColumn<QString>("file");
        QTest::addColumn<QString>("language");
        QTest::addColumn<QStringList>("words");
        QTest::newRow("cs auto") << "cs.wav" << "auto"
                                 << QStringList{"opravit", "chybu", "formulář"};
        QTest::newRow("en auto") << "en.wav" << "auto" << QStringList{"dark mode", "settings"};
        QTest::newRow("mix auto") << "mix.wav" << "auto"
                                  << QStringList{"Composer", "Voice", "prosím"};
        QTest::newRow("mix cs") << "mix.wav" << "cs" << QStringList{"Composer", "Voice", "prosím"};
    }
    void recognizesCzechEnglishAndMixed()
    {
        QFETCH(QString, file);
        QFETCH(QString, language);
        QFETCH(QStringList, words);
        const QString dir = qEnvironmentVariable("SKYRIX_VOICE_SAMPLES");
        const SpeechModel m = speech::model(speech::defaultModelId());
        if (dir.isEmpty() || !speech::installed(m))
            QSKIP("Needs the speech model and SKYRIX_VOICE_SAMPLES");
        static WhisperTranscriber t;
        t.setModelPath(speech::pathOf(m));
        t.setCandidates({"cs", "en"});
        const std::vector<float> pcm = readWav(QDir(dir).filePath(file));
        QVERIFY(!pcm.empty());
        QElapsedTimer clock;
        clock.start();
        const Transcript r = t.transcribe(pcm, language, nullptr);
        qInfo().noquote() << file << language << "→" << r.language << clock.elapsed()
                          << "ms:" << r.text;
        QVERIFY2(r.error.isEmpty(), qPrintable(r.error));
        QCOMPARE(r.language, file.startsWith("en") ? QString("en") : QString("cs"));
        for (const QString &w : words)
            QVERIFY2(r.text.contains(w, Qt::CaseInsensitive), qPrintable(w + " in: " + r.text));
    }

    // With the model downloaded: a recording of the room only gives no text (Whisper alone
    // writes "Titulky vytvořil JohnyX" there).
    void silenceGivesNoText()
    {
        const SpeechModel m = speech::model(speech::defaultModelId());
        if (!speech::installed(m))
            QSKIP("Needs the speech model");
        WhisperTranscriber t;
        t.setModelPath(speech::pathOf(m));
        std::vector<float> room(16000 * 8);
        quint32 seed = 7;
        for (float &s : room) {
            seed = seed * 1664525u + 1013904223u;
            s = (float(seed >> 8) / float(1u << 24) - 0.5f) * 0.003f;
        }
        for (const QString &language : {QString("cs"), QString("auto")}) {
            const Transcript r = t.transcribe(room, language, nullptr);
            QVERIFY2(r.error.isEmpty(), qPrintable(r.error));
            QVERIFY2(r.text.isEmpty(), qPrintable(r.text));
        }
    }

    void listsInputDevices()
    {
        // Whatever the machine has; it must not crash without any microphone.
        auto capture = makeAudioCapture();
        const QList<AudioDevice> devices = capture->devices();
        for (const AudioDevice &d : devices)
            QVERIFY(!d.id.isEmpty());
        QVERIFY(!capture->running());
    }
};

QTEST_GUILESS_MAIN(TestVoice)
#include "test_voice.moc"
