#pragma once

#include <QList>
#include <QString>

namespace skyrix {

// Whisper models for voice input (whisper.cpp ggml files from Hugging Face). Downloaded
// on first use into <app home>/models; checked by size and SHA-256.
struct SpeechModel {
    QString id;
    QString label;
    QString file;
    QString url;
    qint64 size = 0;
    QString sha256;
    bool recommended = false;
};

namespace speech {

QList<SpeechModel> models();
SpeechModel model(const QString &id); // the recommended one for an unknown id
QString defaultModelId();
QString modelsDir();                  // <app home>/models
QString pathOf(const SpeechModel &m); // where it is (or will be) stored
bool installed(const SpeechModel &m); // there, with the expected size

// Languages Whisper knows: {code, name} sorted by name, names in the language itself and
// in English ("Čeština – Czech").
struct Language {
    QString code;
    QString name;
};
QList<Language> languages();

} // namespace speech

} // namespace skyrix
