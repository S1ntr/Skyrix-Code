#pragma once

#include <QString>

#include <functional>

class QQuickWindow;

namespace skyrix {

// Dev only (--input): sends mouse and key events to the window, so hover, clicks, context
// menus and shortcuts are checked through the same handlers the user's input reaches.
// Steps separated by ';':
//   move x,y · click x,y · rclick x,y · mclick x,y (wheel button) · dclick x,y · drag x,y x,y ·
//   hold x,y x,y (no release) · wheel x,y delta type <text> · key <sequence, e.g. Ctrl+A> · wait
//   <ms> · release x,y [ms to wait after it] · probe x,y (prints the items under the point) ·
//   stalls [label] (prints and restarts the stall measurement) · centered <objectName> (warns for
//   each row of that list view that is not centred in it) · session <id> (opens that session) ·
//   command <id> (triggers a command, e.g. voice.toggle) · tool <browser tool> <json input> (runs
//   it as the current session's agent would, prints the answer)
// Calls `done` after the last step.
void runDevInput(QQuickWindow *window, const QString &script, std::function<void()> done);

} // namespace skyrix
