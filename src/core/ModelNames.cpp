#include "core/ModelNames.h"

#include <QList>
#include <QRegularExpression>
#include <QStringList>

namespace skyrix {

namespace {

struct VendorEntry {
    const char *id;
    const char *name;
    const char *logo;
    const char *monogram;
    // Model id prefixes (lower case) and the router slugs ("vendor/model") of the vendor.
    QStringList models;
    QStringList slugs;
};

const QList<VendorEntry> &vendors()
{
    static const QList<VendorEntry> v = {
        {"anthropic", "Anthropic", "claude-color", "AN", {"claude"}, {"anthropic"}},
        {"openai",
         "OpenAI",
         "openai",
         "OA",
         {"gpt", "chatgpt", "codex", "davinci", "text-embedding", "omni-"},
         {"openai"}},
        {"google", "Google", "gemini-color", "GO", {"gemini", "gemma"}, {"google"}},
        {"deepseek", "DeepSeek", "deepseek-color", "DS", {"deepseek"}, {"deepseek"}},
        {"mistral",
         "Mistral AI",
         "mistral-color",
         "MI",
         {"mistral", "mixtral", "codestral", "devstral", "magistral", "ministral", "pixtral"},
         {"mistralai", "mistral"}},
        {"xai", "xAI", "xai", "xAI", {"grok"}, {"x-ai", "xai"}},
        {"meta", "Meta", "meta", "ME", {"llama"}, {"meta-llama", "meta"}},
        {"qwen", "Qwen", "qwen-color", "QW", {"qwen", "qwq"}, {"qwen", "alibaba"}},
        {"moonshot",
         "Moonshot AI",
         "moonshot",
         "MO",
         {"kimi", "moonshot"},
         {"moonshotai", "moonshot"}},
        {"zai", "Z.ai", "zai", "Z", {"glm"}, {"z-ai", "zhipu", "thudm"}},
        {"cohere", "Cohere", "cohere-color", "CO", {"command"}, {"cohere"}},
        {"nvidia", "NVIDIA", "nvidia-color", "NV", {"nemotron"}, {"nvidia"}},
    };
    return v;
}

ModelVendor toVendor(const VendorEntry &e)
{
    return {QString::fromLatin1(e.id), QString::fromLatin1(e.name), QString::fromLatin1(e.logo),
            QString::fromLatin1(e.monogram)};
}

const VendorEntry *byId(const QString &id)
{
    for (const VendorEntry &e : vendors())
        if (id == QLatin1String(e.id))
            return &e;
    return nullptr;
}

} // namespace

QString monogramOf(const QString &name)
{
    QString base = name.section(QLatin1Char(' '), 0, 0);
    if (base.size() <= 3 && base == name)
        return base; // "xAI"
    QString out;
    for (const QChar c : name)
        if (c.isUpper() && out.size() < 2)
            out += c;
    if (out.size() < 2)
        out = base.left(1).toUpper() + base.mid(1, 1);
    return out;
}

ModelVendor modelVendor(const QString &provider, const QString &model)
{
    QString m = model.trimmed().toLower();
    if (m.startsWith(QLatin1String("sub:claude:")))
        return toVendor(*byId(QStringLiteral("anthropic")));
    if (m.startsWith(QLatin1String("sub:codex:")))
        return toVendor(*byId(QStringLiteral("openai")));
    if (m.startsWith(QLatin1String("sub:antigravity:claude")))
        return toVendor(*byId(QStringLiteral("anthropic"))); // it runs others' models too
    if (m.startsWith(QLatin1String("sub:antigravity:gpt")))
        return toVendor(*byId(QStringLiteral("openai")));
    if (m.startsWith(QLatin1String("sub:gemini:")) ||
        m.startsWith(QLatin1String("sub:antigravity:")))
        return toVendor(*byId(QStringLiteral("google")));
    if (m.startsWith(QLatin1String("sub:opencode:")))
        m = m.mid(13); // the agent's own provider/model
    // Routers name the vendor first: "meta-llama/llama-3.3-70b".
    if (const qsizetype slash = m.indexOf(QLatin1Char('/')); slash > 0) {
        const QString slug = m.left(slash);
        for (const VendorEntry &e : vendors())
            if (e.slugs.contains(slug))
                return toVendor(e);
        m = m.mid(m.lastIndexOf(QLatin1Char('/')) + 1);
    }
    if (!m.isEmpty()) {
        for (const VendorEntry &e : vendors())
            for (const QString &p : e.models)
                if (m.startsWith(p))
                    return toVendor(e);
        static const QRegularExpression oSeries(QStringLiteral("^o\\d"));
        if (oSeries.match(m).hasMatch())
            return toVendor(*byId(QStringLiteral("openai")));
    }

    // The id says nothing: whoever runs the source.
    const QString p = provider.trimmed().toLower();
    if (p == QLatin1String("claude-subscription"))
        return toVendor(*byId(QStringLiteral("anthropic")));
    if (p == QLatin1String("codex-subscription"))
        return toVendor(*byId(QStringLiteral("openai")));
    if (p == QLatin1String("gemini-subscription") || p == QLatin1String("antigravity-subscription"))
        return toVendor(*byId(QStringLiteral("google")));
    if (const VendorEntry *e = byId(p))
        return toVendor(*e);
    if (p == QLatin1String("ollama"))
        return {p, QStringLiteral("Ollama"), QStringLiteral("ollama"), QStringLiteral("OL")};
    if (p == QLatin1String("openrouter"))
        return {p, QStringLiteral("OpenRouter"), QStringLiteral("openrouter"),
                QStringLiteral("OR")};
    if (p == QLatin1String("lmstudio"))
        return {p, QStringLiteral("LM Studio"), QStringLiteral("lmstudio"), QStringLiteral("LM")};
    if (p == QLatin1String("groq"))
        return {p, QStringLiteral("Groq"), QStringLiteral("groq"), QStringLiteral("GR")};
    if (p.isEmpty())
        return {};
    return {p, provider, {}, monogramOf(provider).left(3)};
}

QString modelNameFromId(const QString &model)
{
    QString s = model.trimmed();
    if (s.isEmpty())
        return s;
    if (s.startsWith(QLatin1String("sub:claude:")))
        s = QStringLiteral("claude-") + s.mid(11); // plan alias: "opus" -> Claude Opus
    if (s.startsWith(QLatin1String("sub:codex:")))
        s = s.mid(10);
    else if (s.startsWith(QLatin1String("sub:gemini:")))
        s = s.mid(11);
    else if (s.startsWith(QLatin1String("sub:opencode:")))
        s = s.mid(13);
    else if (s.startsWith(QLatin1String("sub:antigravity:")))
        s = s.mid(16);
    s = s.mid(s.lastIndexOf(QLatin1Char('/')) + 1);
    static const QRegularExpression bracket(QStringLiteral("\\[[^\\]]*\\]$"));
    s.remove(bracket); // "claude-opus-4-1[1m]"
    s.replace(QLatin1Char(':'), QLatin1Char('-'));

    QStringList t = s.split(QRegularExpression(QStringLiteral("[-_ ]+")), Qt::SkipEmptyParts);
    static const QRegularExpression digits(QStringLiteral("^\\d+$"));
    // A release date at the end: "20250805" or "2024-08-06".
    if (!t.isEmpty() && t.last().size() == 8 && digits.match(t.last()).hasMatch())
        t.removeLast();
    else if (t.size() >= 3 && t[t.size() - 3].size() == 4 && t[t.size() - 2].size() == 2 &&
             t.last().size() == 2 && digits.match(t[t.size() - 3]).hasMatch() &&
             digits.match(t[t.size() - 2]).hasMatch() && digits.match(t.last()).hasMatch())
        t.remove(t.size() - 3, 3);
    if (t.isEmpty())
        return model;

    static const QRegularExpression oSeries(QStringLiteral("^o\\d"));
    if (oSeries.match(t.first()).hasMatch())
        return t.join(QLatin1Char('-')); // "o4-mini" is the name

    // Version numbers written as separate parts: "4-1" -> "4.1".
    QStringList parts;
    for (const QString &w : t) {
        if (!parts.isEmpty() && w.size() <= 2 && digits.match(w).hasMatch()) {
            static const QRegularExpression version(QStringLiteral("^\\d+(\\.\\d+)*$"));
            if (version.match(parts.last()).hasMatch() && parts.last().size() <= 4) {
                parts.last() += QLatin1Char('.') + w;
                continue;
            }
        }
        parts << w;
    }

    static const QList<QPair<QString, QString>> brands = {
        {"claude", "Claude"},  {"gpt", "GPT"},     {"chatgpt", "ChatGPT"},
        {"gemini", "Gemini"},  {"gemma", "Gemma"}, {"deepseek", "DeepSeek"},
        {"glm", "GLM"},        {"qwen", "Qwen"},   {"qwq", "QwQ"},
        {"llama", "Llama"},    {"grok", "Grok"},   {"kimi", "Kimi"},
        {"mistral", "Mistral"}};
    static const QStringList lower = {"mini", "nano", "preview", "latest", "exp", "instruct"};
    static const QRegularExpression size(QStringLiteral("^\\d+(\\.\\d+)?[bkm]$"));
    QStringList out;
    for (qsizetype i = 0; i < parts.size(); ++i) {
        QString w = parts[i];
        const QString lw = w.toLower();
        bool branded = false;
        for (const auto &b : brands)
            if (lw == b.first) {
                w = b.second;
                branded = true;
            }
        if (!branded) {
            if (lower.contains(lw))
                w = lw;
            else if (size.match(lw).hasMatch())
                w = w.toUpper(); // "70b" -> "70B"
            else if (w.at(0).isLetter())
                w[0] = w.at(0).toUpper();
        }
        // "GPT-4o", "GPT-5.1": the version stays attached.
        if (!out.isEmpty() && out.last() == QLatin1String("GPT") && w.at(0).isDigit()) {
            out.last() += QLatin1Char('-') + w;
            continue;
        }
        out << w;
    }
    return out.join(QLatin1Char(' '));
}

QString usageModelName(const QString &model, const QString &reported, bool plan)
{
    const QString derived = modelNameFromId(model);
    static const QRegularExpression separators(QStringLiteral("[-_ ]+"));
    const auto plain = [](QString s) { return s.remove(separators).toLower(); };
    // "GPT-6-Luna", or the bare id: the same name in Skyrix's spelling.
    QString name =
        reported.isEmpty() || plain(reported) == plain(derived) ? derived : reported.trimmed();
    if (modelVendor({}, model).id != QLatin1String("anthropic"))
        return name;
    if (name.startsWith(QLatin1String("Anthropic: ")))
        name = name.mid(11); // as routers list it
    if (name.startsWith(QLatin1String("Claude "), Qt::CaseInsensitive))
        name = name.mid(7);
    return plan ? QStringLiteral("Claude ") + name : name;
}

} // namespace skyrix
