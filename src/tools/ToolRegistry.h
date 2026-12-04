#pragma once

#include <QList>
#include <QString>

#include <memory>
#include <vector>

#include "tools/Tool.h"

namespace skyrix {

// The tools the native agent offers to models.
class ToolRegistry {
public:
    void add(std::unique_ptr<ITool> tool);
    ITool *find(const QString &name) const;
    QList<ITool *> all() const;
    // Specs to send with a request; `readOnly` (plan mode) keeps Read and Network tools.
    QList<ToolSpec> specs(bool readOnly) const;

    // read_file, write_file, edit_file, list_dir, glob, grep, shell, web_search,
    // web_fetch, ask_user.
    static std::unique_ptr<ToolRegistry> createDefault();

private:
    std::vector<std::unique_ptr<ITool>> m_tools;
};

} // namespace skyrix
