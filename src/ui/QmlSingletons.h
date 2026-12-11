#pragma once

// Exposes C++ core services to QML as singletons of module `Skyrix`.
// main.cpp owns the instances and sets them before the engine loads QML.

#include <QJSEngine>
#include <QQmlEngine>

#include "app/AccountsController.h"
#include "app/AttachmentsController.h"
#include "app/EditorController.h"
#include "app/FileTreeModel.h"
#include "app/GitHubAccount.h"
#include "app/LanguageController.h"
#include "app/MarkdownService.h"
#include "app/McpController.h"
#include "app/PluginsController.h"
#include "app/ProjectDiffModel.h"
#include "app/ProvidersController.h"
#include "app/SessionManager.h"
#include "app/SettingsSearchController.h"
#include "app/SkillsController.h"
#include "app/StatsController.h"
#include "app/UpdatesController.h"
#include "app/VoiceController.h"
#include "core/CommandRegistry.h"
#include "core/LayoutStateStore.h"
#include "core/PanelLayout.h"
#include "platform/WindowChrome.h"

namespace skyrix::qml {

template <typename T> T *exposeInstance(T *instance, QJSEngine *engine)
{
    Q_ASSERT(instance);
    Q_ASSERT(engine->thread() == instance->thread());
    QJSEngine::setObjectOwnership(instance, QJSEngine::CppOwnership);
    return instance;
}

struct CommandsSingleton {
    Q_GADGET
    QML_FOREIGN(skyrix::CommandRegistry)
    QML_NAMED_ELEMENT(Commands)
    QML_SINGLETON
public:
    static inline skyrix::CommandRegistry *instance = nullptr;
    static skyrix::CommandRegistry *create(QQmlEngine *, QJSEngine *engine)
    {
        return exposeInstance(instance, engine);
    }
};

struct LayoutStateSingleton {
    Q_GADGET
    QML_FOREIGN(skyrix::LayoutStateStore)
    QML_NAMED_ELEMENT(LayoutState)
    QML_SINGLETON
public:
    static inline skyrix::LayoutStateStore *instance = nullptr;
    static skyrix::LayoutStateStore *create(QQmlEngine *, QJSEngine *engine)
    {
        return exposeInstance(instance, engine);
    }
};

struct PanelsSingleton {
    Q_GADGET
    QML_FOREIGN(skyrix::PanelLayout)
    QML_NAMED_ELEMENT(Panels)
    QML_SINGLETON
public:
    static inline skyrix::PanelLayout *instance = nullptr;
    static skyrix::PanelLayout *create(QQmlEngine *, QJSEngine *engine)
    {
        return exposeInstance(instance, engine);
    }
};

struct WindowChromeSingleton {
    Q_GADGET
    QML_FOREIGN(skyrix::WindowChrome)
    QML_NAMED_ELEMENT(WindowChrome)
    QML_SINGLETON
public:
    static inline skyrix::WindowChrome *instance = nullptr;
    static skyrix::WindowChrome *create(QQmlEngine *, QJSEngine *engine)
    {
        return exposeInstance(instance, engine);
    }
};

struct ProvidersSingleton {
    Q_GADGET
    QML_FOREIGN(skyrix::ProvidersController)
    QML_NAMED_ELEMENT(Providers)
    QML_SINGLETON
public:
    static inline skyrix::ProvidersController *instance = nullptr;
    static skyrix::ProvidersController *create(QQmlEngine *, QJSEngine *engine)
    {
        return exposeInstance(instance, engine);
    }
};

struct AttachmentsSingleton {
    Q_GADGET
    QML_FOREIGN(skyrix::AttachmentsController)
    QML_NAMED_ELEMENT(Attachments)
    QML_SINGLETON
public:
    static inline skyrix::AttachmentsController *instance = nullptr;
    static skyrix::AttachmentsController *create(QQmlEngine *, QJSEngine *engine)
    {
        return exposeInstance(instance, engine);
    }
};

struct GitHubSingleton {
    Q_GADGET
    QML_FOREIGN(skyrix::GitHubAccount)
    QML_NAMED_ELEMENT(GitHub)
    QML_SINGLETON
public:
    static inline skyrix::GitHubAccount *instance = nullptr;
    static skyrix::GitHubAccount *create(QQmlEngine *, QJSEngine *engine)
    {
        return exposeInstance(instance, engine);
    }
};

struct McpSingleton {
    Q_GADGET
    QML_FOREIGN(skyrix::McpController)
    QML_NAMED_ELEMENT(Mcp)
    QML_SINGLETON
public:
    static inline skyrix::McpController *instance = nullptr;
    static skyrix::McpController *create(QQmlEngine *, QJSEngine *engine)
    {
        return exposeInstance(instance, engine);
    }
};

struct UpdatesSingleton {
    Q_GADGET
    QML_FOREIGN(skyrix::UpdatesController)
    QML_NAMED_ELEMENT(Updates)
    QML_SINGLETON
public:
    static inline skyrix::UpdatesController *instance = nullptr;
    static skyrix::UpdatesController *create(QQmlEngine *, QJSEngine *engine)
    {
        return exposeInstance(instance, engine);
    }
};

struct VoiceSingleton {
    Q_GADGET
    QML_FOREIGN(skyrix::VoiceController)
    QML_NAMED_ELEMENT(Voice)
    QML_SINGLETON
public:
    static inline skyrix::VoiceController *instance = nullptr;
    static skyrix::VoiceController *create(QQmlEngine *, QJSEngine *engine)
    {
        return exposeInstance(instance, engine);
    }
};

struct StatsSingleton {
    Q_GADGET
    QML_FOREIGN(skyrix::StatsController)
    QML_NAMED_ELEMENT(Stats)
    QML_SINGLETON
public:
    static inline skyrix::StatsController *instance = nullptr;
    static skyrix::StatsController *create(QQmlEngine *, QJSEngine *engine)
    {
        return exposeInstance(instance, engine);
    }
};

struct MarkdownSingleton {
    Q_GADGET
    QML_FOREIGN(skyrix::MarkdownService)
    QML_NAMED_ELEMENT(Markdown)
    QML_SINGLETON
public:
    static inline skyrix::MarkdownService *instance = nullptr;
    static skyrix::MarkdownService *create(QQmlEngine *, QJSEngine *engine)
    {
        return exposeInstance(instance, engine);
    }
};

struct SessionsSingleton {
    Q_GADGET
    QML_FOREIGN(skyrix::SessionManager)
    QML_NAMED_ELEMENT(Sessions)
    QML_SINGLETON
public:
    static inline skyrix::SessionManager *instance = nullptr;
    static skyrix::SessionManager *create(QQmlEngine *, QJSEngine *engine)
    {
        return exposeInstance(instance, engine);
    }
};

struct AccountsSingleton {
    Q_GADGET
    QML_FOREIGN(skyrix::AccountsController)
    QML_NAMED_ELEMENT(Accounts)
    QML_SINGLETON
public:
    static inline skyrix::AccountsController *instance = nullptr;
    static skyrix::AccountsController *create(QQmlEngine *, QJSEngine *engine)
    {
        return exposeInstance(instance, engine);
    }
};

struct FilesSingleton {
    Q_GADGET
    QML_FOREIGN(skyrix::FileTreeModel)
    QML_NAMED_ELEMENT(Files)
    QML_SINGLETON
public:
    static inline skyrix::FileTreeModel *instance = nullptr;
    static skyrix::FileTreeModel *create(QQmlEngine *, QJSEngine *engine)
    {
        return exposeInstance(instance, engine);
    }
};

struct ProjectDiffSingleton {
    Q_GADGET
    QML_FOREIGN(skyrix::ProjectDiffModel)
    QML_NAMED_ELEMENT(ProjectDiff)
    QML_SINGLETON
public:
    static inline skyrix::ProjectDiffModel *instance = nullptr;
    static skyrix::ProjectDiffModel *create(QQmlEngine *, QJSEngine *engine)
    {
        return exposeInstance(instance, engine);
    }
};

struct PluginsSingleton {
    Q_GADGET
    QML_FOREIGN(skyrix::PluginsController)
    QML_NAMED_ELEMENT(Plugins)
    QML_SINGLETON
public:
    static inline skyrix::PluginsController *instance = nullptr;
    static skyrix::PluginsController *create(QQmlEngine *, QJSEngine *engine)
    {
        return exposeInstance(instance, engine);
    }
};

struct SkillsSingleton {
    Q_GADGET
    QML_FOREIGN(skyrix::SkillsController)
    QML_NAMED_ELEMENT(Skills)
    QML_SINGLETON
public:
    static inline skyrix::SkillsController *instance = nullptr;
    static skyrix::SkillsController *create(QQmlEngine *, QJSEngine *engine)
    {
        return exposeInstance(instance, engine);
    }
};

struct EditorSingleton {
    Q_GADGET
    QML_FOREIGN(skyrix::EditorController)
    QML_NAMED_ELEMENT(Editor)
    QML_SINGLETON
public:
    static inline skyrix::EditorController *instance = nullptr;
    static skyrix::EditorController *create(QQmlEngine *, QJSEngine *engine)
    {
        return exposeInstance(instance, engine);
    }
};

struct SettingsSearchSingleton {
    Q_GADGET
    QML_FOREIGN(skyrix::SettingsSearchController)
    QML_NAMED_ELEMENT(SettingsSearch)
    QML_SINGLETON
public:
    static inline skyrix::SettingsSearchController *instance = nullptr;
    static skyrix::SettingsSearchController *create(QQmlEngine *, QJSEngine *engine)
    {
        return exposeInstance(instance, engine);
    }
};

struct LanguageSingleton {
    Q_GADGET
    QML_FOREIGN(skyrix::LanguageController)
    QML_NAMED_ELEMENT(Language)
    QML_SINGLETON
public:
    static inline skyrix::LanguageController *instance = nullptr;
    static skyrix::LanguageController *create(QQmlEngine *, QJSEngine *engine)
    {
        return exposeInstance(instance, engine);
    }
};

} // namespace skyrix::qml
