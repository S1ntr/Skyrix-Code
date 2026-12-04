#include "tools/AskUserTool.h"

#include <QJsonArray>

namespace skyrix {

QString AskUserTool::description() const
{
    return QStringLiteral(
        "Ask the user a question when something is genuinely unclear and you cannot decide it "
        "from the code or sensible defaults. Give 2-4 short options; put your recommendation "
        "first and mark it with tag \"Recommended\" (or another short tag such as \"Fastest\"), "
        "or leave tags out when you have no preference. The user can also type their own answer. "
        "Ask one question at a time and continue with the answer.");
}

QJsonObject AskUserTool::inputSchema() const
{
    const QJsonObject option{
        {"type", "object"},
        {"properties",
         QJsonObject{
             {"label",
              QJsonObject{{"type", "string"}, {"description", "Short answer, a few words."}}},
             {"description",
              QJsonObject{{"type", "string"},
                          {"description", "One sentence on what this choice means."}}},
             {"tag", QJsonObject{{"type", "string"},
                                 {"description", "Optional short badge, e.g. Recommended."}}}}},
        {"required", QJsonArray{"label"}}};
    return {{"type", "object"},
            {"properties",
             QJsonObject{
                 {"question", QJsonObject{{"type", "string"}, {"description", "The question."}}},
                 {"options", QJsonObject{{"type", "array"},
                                         {"items", option},
                                         {"description", "2 to 4 options, recommended first."}}},
                 {"allow_custom",
                  QJsonObject{{"type", "boolean"},
                              {"description", "Let the user type an answer (default true)."}}}}},
            {"required", QJsonArray{"question", "options"}}};
}

QString AskUserTool::title(const QJsonObject &input) const
{
    return input.value("question").toString().simplified();
}

QList<AskUserTool::Option> AskUserTool::options(const QJsonObject &input)
{
    QList<Option> out;
    for (const auto &v : input.value("options").toArray()) {
        const QJsonObject o = v.toObject();
        // Models sometimes send plain strings instead of objects.
        const QString label =
            v.isString() ? v.toString().trimmed() : o.value("label").toString().trimmed();
        if (label.isEmpty())
            continue;
        out.append({QString(QChar(char16_t(u'A' + out.size()))), label,
                    o.value("description").toString().trimmed(),
                    o.value("tag").toString().trimmed()});
        if (out.size() == 4)
            break;
    }
    return out;
}

bool AskUserTool::allowsCustom(const QJsonObject &input)
{
    return !input.contains("allow_custom") || input.value("allow_custom").toBool(true);
}

ToolJob *AskUserTool::start(const QJsonObject &input, const ToolContext &ctx, QObject *parent)
{
    Q_UNUSED(input);
    Q_UNUSED(ctx);
    return new ImmediateJob({QStringLiteral("ask_user is answered by the user interface."), true,
                             QStringLiteral("error")},
                            parent);
}

} // namespace skyrix
