#pragma once

#include <QJsonObject>
#include <QString>

namespace skyrix {

// How a tool call reads in the transcript: an action in words ("Read", "Ran", "Searched
// the web") and what it acted on. Covers the native tools and the official CLIs' tools
// (Claude Code), so a row never shows a raw tool id such as "ToolSearch select:WebSearch".
struct ToolLabel {
    QString done;      // "Ran"
    QString live;      // "Running"
    bool code = false; // the target is code (a command, a pattern): set in mono
};

// The label of a tool by name; an unknown tool keeps its name.
ToolLabel toolLabel(const QString &name);

// What an official CLI's tool call acted on, from its input ("" when nothing to show).
QString cliToolTarget(const QString &name, const QJsonObject &input);

} // namespace skyrix
