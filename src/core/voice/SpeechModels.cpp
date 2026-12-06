#include "core/voice/SpeechModels.h"

#include <QCollator>
#include <QDir>
#include <QFileInfo>
#include <QLocale>

#include <algorithm>

#include "core/AppHome.h"
#include "whisper.h"

namespace skyrix::speech {

namespace {
const char *kBase = "https://huggingface.co/ggerganov/whisper.cpp/resolve/main/";
} // namespace

QList<SpeechModel> models()
{
    auto m = [](const char *id, const QString &label, const char *file, qint64 size,
                const char *sha, bool recommended) {
        return SpeechModel{QString::fromLatin1(id),
                           label,
                           QString::fromLatin1(file),
                           QLatin1String(kBase) + QLatin1String(file),
                           size,
                           QString::fromLatin1(sha),
                           recommended};
    };
    // large-v3: the most accurate, clearly better than turbo in Czech and other languages
    // with less training data (32 decoder layers instead of 4); about a second a sentence on
    // a GPU. turbo: faster, fine for English. small: for slow machines.
    return {m("large", QStringLiteral("Whisper Large v3"), "ggml-large-v3-q5_0.bin", 1081140203,
              "d75795ecff3f83b5faa89d1900604ad8c780abd5739fae406de19f23ecd98ad1", true),
            m("turbo", QStringLiteral("Whisper Large v3 Turbo"), "ggml-large-v3-turbo-q5_0.bin",
              574041195, "394221709cd5ad1f40c46e6031ca61bce88931e6e088c188294c6d5a55ffa7e2", false),
            m("small", QStringLiteral("Whisper Small"), "ggml-small-q5_1.bin", 190085487,
              "ae85e4a935d7a567bd102fe55afc16bb595bdb618e11b2fc7591bc08120411bb", false)};
}

QString defaultModelId() { return QStringLiteral("large"); }

SpeechModel model(const QString &id)
{
    const QList<SpeechModel> all = models();
    for (const SpeechModel &m : all)
        if (m.id == id)
            return m;
    return all.first();
}

QString modelsDir() { return QDir(appHomeDir()).filePath(QStringLiteral("models")); }

QString pathOf(const SpeechModel &m) { return QDir(modelsDir()).filePath(m.file); }

bool installed(const SpeechModel &m)
{
    const QFileInfo f(pathOf(m));
    return f.isFile() && f.size() == m.size;
}

QList<Language> languages()
{
    QList<Language> out;
    for (int id = 0; id <= whisper_lang_max_id(); ++id) {
        const QString code = QString::fromLatin1(whisper_lang_str(id));
        QString english = QString::fromLatin1(whisper_lang_str_full(id));
        if (!english.isEmpty())
            english[0] = english[0].toUpper();
        const QLocale locale(code);
        QString native = locale.language() == QLocale::C ? QString() : locale.nativeLanguageName();
        if (!native.isEmpty())
            native[0] = native[0].toUpper();
        // "American English" for en: the plain name is better.
        if (native.endsWith(english, Qt::CaseInsensitive))
            native.clear();
        const QString name = native.isEmpty() || native.compare(english, Qt::CaseInsensitive) == 0
                                 ? english
                                 : native + QStringLiteral(" – ") + english;
        out.append({code, name});
    }
    QCollator collator;
    std::sort(out.begin(), out.end(), [&collator](const Language &a, const Language &b) {
        return collator.compare(a.name, b.name) < 0;
    });
    return out;
}

} // namespace skyrix::speech
