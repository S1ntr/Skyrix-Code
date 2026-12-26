cmake_minimum_required(VERSION 3.25)
project(SkyrixCode VERSION 0.2.11 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Plan targets Qt 6.12; 6.8 LTS accepted until 6.12 is available.
find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Network Sql Qml Quick QuickControls2 Svg Test LinguistTools)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
# Optional: the side panel's browser. Without it the panel says so.
find_package(Qt6 6.8 QUIET OPTIONAL_COMPONENTS WebEngineQuick)
qt_standard_project_setup(REQUIRES 6.8)

enable_testing()

# --- Design tokens -> Theme.qml (configure time, re-runs when inputs change) ---
set(SKYRIX_TOKENS ${CMAKE_SOURCE_DIR}/design/tokens.json)
set(SKYRIX_THEME_GEN ${CMAKE_SOURCE_DIR}/tools/gen_theme.py)
set(SKYRIX_THEME_QML ${CMAKE_BINARY_DIR}/generated/Theme.qml)
file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/generated)
execute_process(
  COMMAND ${Python3_EXECUTABLE} ${SKYRIX_THEME_GEN} ${SKYRIX_TOKENS} ${SKYRIX_THEME_QML}
  RESULT_VARIABLE _gen_rc)
if(NOT _gen_rc EQUAL 0)
  message(FATAL_ERROR "Theme generation failed (${_gen_rc})")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${SKYRIX_TOKENS} ${SKYRIX_THEME_GEN})
set_source_files_properties(src/ui/qml/state/Workspace.qml src/ui/qml/state/Prefs.qml
  src/ui/qml/state/Ambient.qml
  PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
set_source_files_properties(${SKYRIX_THEME_QML} PROPERTIES
  QT_QML_SINGLETON_TYPE TRUE
  QT_RESOURCE_ALIAS design/Theme.qml)

# --- Third party: md4c (Markdown parser, MIT, vendored) ---
add_library(md4c STATIC third_party/md4c/md4c.c)
target_include_directories(md4c PUBLIC third_party/md4c)
set_target_properties(md4c PROPERTIES C_STANDARD 99 POSITION_INDEPENDENT_CODE ON)

# --- Third party: whisper.cpp (speech to text for voice input, MIT, vendored) ---
# A static library, CPU only. AVX2 (any x86-64 CPU since ~2015), not -march=native: no
# AVX-512 bursts, and the build runs on other machines too.
set(GGML_NATIVE OFF CACHE BOOL "" FORCE)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "AMD64|x86_64|amd64")
  foreach(opt GGML_AVX GGML_AVX2 GGML_FMA GGML_F16C GGML_BMI2)
    set(${opt} ON CACHE BOOL "" FORCE)
  endforeach()
endif()
set(CMAKE_POLICY_DEFAULT_CMP0077 NEW) # its options take the values set here
set(GGML_CCACHE OFF CACHE BOOL "" FORCE)
set(WHISPER_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(WHISPER_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(WHISPER_BUILD_SERVER OFF CACHE BOOL "" FORCE)
set(WHISPER_ALL_WARNINGS OFF CACHE BOOL "" FORCE)
set(GGML_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GGML_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GGML_ALL_WARNINGS OFF CACHE BOOL "" FORCE)
# The GPU through Vulkan when its SDK is there (AMD, NVIDIA, Intel alike): a sentence in well
# under a second instead of seconds on the CPU. Without a usable GPU it runs on the CPU.
find_package(Vulkan QUIET COMPONENTS glslc)
if(Vulkan_FOUND AND Vulkan_glslc_FOUND)
  set(GGML_VULKAN ON CACHE BOOL "" FORCE)
  message(STATUS "Voice input: whisper.cpp with Vulkan (GPU)")
else()
  message(STATUS "Voice input: whisper.cpp on the CPU (no Vulkan SDK)")
endif()
# Backends as libraries loaded at run time (GGML_BACKEND_DL): without a Vulkan driver the
# Vulkan backend simply does not load and speech runs on the CPU; the app always starts.
set(GGML_BACKEND_DL ON CACHE BOOL "" FORCE)
set(SKYRIX_SAVED_SHARED ${BUILD_SHARED_LIBS})
set(BUILD_SHARED_LIBS ON)
add_subdirectory(third_party/whisper.cpp EXCLUDE_FROM_ALL)
set(BUILD_SHARED_LIBS ${SKYRIX_SAVED_SHARED})
# Next to the executable, where ggml looks for its backends.
foreach(t whisper ggml ggml-base ggml-cpu ggml-vulkan)
  if(TARGET ${t})
    set_target_properties(${t} PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}
                                          LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
  endif()
endforeach()

# --- Third party: miniaudio (microphone capture, public domain / MIT-0, vendored) ---
add_library(miniaudio STATIC src/platform/MiniaudioImpl.c)
target_include_directories(miniaudio PUBLIC third_party/miniaudio)
set_target_properties(miniaudio PROPERTIES C_STANDARD 99 POSITION_INDEPENDENT_CODE ON)
if(UNIX AND NOT APPLE)
  target_link_libraries(miniaudio PRIVATE ${CMAKE_DL_LIBS} pthread m)
endif()
if(APPLE)
  target_link_libraries(miniaudio PRIVATE "-framework CoreAudio" "-framework AudioToolbox" "-framework CoreFoundation")
endif()

# --- Core library: C++ services, no QML/UI dependency ---
add_library(skyrix_core STATIC
  src/core/AppInfo.cpp src/core/AppInfo.h
  src/core/FuzzyMatcher.cpp src/core/FuzzyMatcher.h
  src/core/CommandRegistry.cpp src/core/CommandRegistry.h
  src/core/LayoutStateStore.cpp src/core/LayoutStateStore.h
  src/core/PanelLayout.cpp src/core/PanelLayout.h
  src/platform/WindowChrome.cpp src/platform/WindowChrome.h
  src/agent/AgentEvent.h
  src/providers/ProviderTypes.h
  src/providers/SseParser.cpp src/providers/SseParser.h
  src/providers/ProviderCatalog.cpp src/providers/ProviderCatalog.h
  src/platform/SecretStore.cpp src/platform/SecretStore.h
  src/platform/ProcessTree.cpp src/platform/ProcessTree.h
  src/platform/SearchPath.cpp src/platform/SearchPath.h
  src/providers/anthropic/AnthropicRequest.cpp src/providers/anthropic/AnthropicRequest.h
  src/providers/anthropic/AnthropicDecoder.cpp src/providers/anthropic/AnthropicDecoder.h
  src/providers/IProvider.h
  src/providers/ProviderRegistry.cpp src/providers/ProviderRegistry.h
  src/providers/SseStream.cpp src/providers/SseStream.h
  src/providers/anthropic/AnthropicProvider.cpp src/providers/anthropic/AnthropicProvider.h
  src/providers/openai/ChatCompletions.cpp src/providers/openai/ChatCompletions.h
  src/providers/openai/Responses.cpp src/providers/openai/Responses.h
  src/providers/google/Gemini.cpp src/providers/google/Gemini.h
  src/providers/claude_cli/ClaudeCliProvider.cpp src/providers/claude_cli/ClaudeCliProvider.h
  src/providers/claude_cli/CliInfo.cpp src/providers/claude_cli/CliInfo.h
  src/providers/codex_cli/CodexInfo.cpp src/providers/codex_cli/CodexInfo.h
  src/providers/codex_cli/CodexProvider.cpp src/providers/codex_cli/CodexProvider.h
  src/providers/acp/AcpProvider.cpp src/providers/acp/AcpProvider.h
  src/providers/acp/PlanLimits.cpp src/providers/acp/PlanLimits.h
  src/providers/EffortRetry.cpp src/providers/EffortRetry.h
  src/providers/claude_cli/PermissionBridge.cpp src/providers/claude_cli/PermissionBridge.h
  src/providers/ProviderConnector.cpp src/providers/ProviderConnector.h
  src/core/Database.cpp src/core/Database.h
  src/core/UsageStore.cpp src/core/UsageStore.h
  src/core/UsageImport.cpp src/core/UsageImport.h
  src/app/ProvidersController.cpp src/app/ProvidersController.h
  src/app/StatsController.cpp src/app/StatsController.h
  src/app/UsageSync.cpp src/app/UsageSync.h
  src/app/VoiceController.cpp src/app/VoiceController.h
  src/app/UpdatesController.cpp src/app/UpdatesController.h
  src/app/GitHubAccount.cpp src/app/GitHubAccount.h
  src/core/Updates.cpp src/core/Updates.h
  src/core/ModelReleases.cpp src/core/ModelReleases.h
  src/app/ModelReleaseFeed.cpp src/app/ModelReleaseFeed.h
  src/core/voice/SpeechModels.cpp src/core/voice/SpeechModels.h
  src/core/voice/Transcriber.cpp src/core/voice/Transcriber.h
  src/platform/AudioCapture.cpp src/platform/AudioCapture.h
  src/app/MarkdownService.cpp src/app/MarkdownService.h
  src/app/TranscriptModel.cpp src/app/TranscriptModel.h
  src/app/SessionManager.cpp src/app/SessionManager.h
  src/app/SessionCompact.cpp
  src/app/SessionSide.cpp
  src/app/SessionAgents.cpp
  src/app/SessionInfo.cpp
  src/app/SessionHooks.cpp
  src/app/SessionHostTools.cpp
  src/app/SessionRules.cpp
  src/app/SessionPlan.cpp
  src/app/SessionTitle.cpp
  src/app/SessionTodos.cpp
  src/app/SessionBackground.cpp
  src/app/SessionBrowser.cpp
  src/app/SessionSandbox.cpp
  src/app/SessionMcp.cpp
  src/app/McpController.cpp src/app/McpController.h
  src/app/AttachmentsController.cpp src/app/AttachmentsController.h
  src/core/BrowserBridge.cpp src/core/BrowserBridge.h
  src/core/BrowserStore.cpp src/core/BrowserStore.h
  src/core/CookieJournal.cpp src/core/CookieJournal.h
  src/tools/BrowserTools.cpp src/tools/BrowserTools.h
  src/core/AgentTodos.cpp src/core/AgentTodos.h
  src/core/AgentDefs.cpp src/core/AgentDefs.h
  src/core/Sandbox.cpp src/core/Sandbox.h
  src/core/GitInfo.cpp src/core/GitInfo.h
  src/core/Hooks.cpp src/core/Hooks.h
  src/tools/TodoTool.cpp src/tools/TodoTool.h
  src/core/SessionStore.cpp src/core/SessionStore.h
  src/core/PermissionService.cpp src/core/PermissionService.h
  src/core/TextDiff.cpp src/core/TextDiff.h
  src/core/CallProgress.cpp src/core/CallProgress.h
  src/core/EditPatch.cpp src/core/EditPatch.h
  src/core/GitDiff.cpp src/core/GitDiff.h
  src/core/CheckpointStore.cpp src/core/CheckpointStore.h
  src/core/AccountStore.cpp src/core/AccountStore.h
  src/core/FileIndex.cpp src/core/FileIndex.h
  src/core/FileOps.cpp src/core/FileOps.h
  src/app/FileTreeModel.cpp src/app/FileTreeModel.h
  src/app/ProjectDiffModel.cpp src/app/ProjectDiffModel.h
  src/app/SkillsController.cpp src/app/SkillsController.h
  src/app/PluginsController.cpp src/app/PluginsController.h
  src/app/EditorController.cpp src/app/EditorController.h
  src/app/EditorLanguage.cpp
  src/core/DocumentHighlighter.cpp src/core/DocumentHighlighter.h
  src/platform/Pty.cpp src/platform/Pty.h
  src/core/VtScreen.cpp src/core/VtScreen.h
  src/core/TerminalText.cpp src/core/TerminalText.h
  src/core/Mentions.cpp src/core/Mentions.h
  src/core/ProjectMemory.cpp src/core/ProjectMemory.h
  src/core/AppHome.cpp src/core/AppHome.h
  src/core/Archive.cpp src/core/Archive.h
  src/core/Plugins.cpp src/core/Plugins.h
  src/core/SlashCommands.cpp src/core/SlashCommands.h
  src/core/ModelNames.cpp src/core/ModelNames.h
  src/core/ToolLabels.cpp src/core/ToolLabels.h
  src/core/CommandOutput.cpp src/core/CommandOutput.h
  src/core/Attachments.cpp src/core/Attachments.h
  src/mcp/McpConfig.cpp src/mcp/McpConfig.h
  src/mcp/McpTransport.cpp src/mcp/McpTransport.h
  src/mcp/McpClient.cpp src/mcp/McpClient.h
  src/mcp/McpHost.cpp src/mcp/McpHost.h
  src/mcp/McpOAuth.cpp src/mcp/McpOAuth.h
  src/lsp/LspServers.cpp src/lsp/LspServers.h
  src/lsp/LspClient.cpp src/lsp/LspClient.h
  src/lsp/LspHost.cpp src/lsp/LspHost.h
  src/tools/LspTool.cpp src/tools/LspTool.h
  src/mcp/McpDemoServer.cpp src/mcp/McpDemoServer.h
  src/core/Skills.cpp src/core/Skills.h
  src/core/SkillInstaller.cpp src/core/SkillInstaller.h
  src/core/CliInstaller.cpp src/core/CliInstaller.h
  src/tools/SkillTool.cpp src/tools/SkillTool.h
  src/platform/DirWatcher.cpp src/platform/DirWatcher.h
  src/app/AccountsController.cpp src/app/AccountsController.h
  src/app/LanguageController.cpp src/app/LanguageController.h
  src/core/Tr.h
  src/core/SettingsIndex.cpp src/core/SettingsIndex.h
  src/core/DevServer.cpp src/core/DevServer.h
  src/app/SettingsSearchController.cpp src/app/SettingsSearchController.h
  src/tools/Tool.h
  src/tools/FileTools.cpp src/tools/FileTools.h
  src/tools/ShellTool.cpp src/tools/ShellTool.h
  src/tools/BackgroundProcesses.cpp src/tools/BackgroundProcesses.h
  src/tools/AskUserTool.cpp src/tools/AskUserTool.h
  src/tools/WebTools.cpp src/tools/WebTools.h
  src/tools/GitTools.cpp src/tools/GitTools.h
  src/tools/McpTools.cpp src/tools/McpTools.h
  src/tools/ToolRegistry.cpp src/tools/ToolRegistry.h
  src/core/Markdown.cpp src/core/Markdown.h
  src/core/SyntaxHighlighter.cpp src/core/SyntaxHighlighter.h
)
target_include_directories(skyrix_core PUBLIC src)
target_link_libraries(skyrix_core PUBLIC Qt6::Core Qt6::Gui Qt6::Network Qt6::Sql PRIVATE md4c whisper miniaudio)
# The version the app reports (Settings > Updates compares it with the releases): the project's,
# plus a pre-release suffix for betas (-DSKYRIX_VERSION_SUFFIX=beta.1 -> 0.1.0-beta.1).
set(SKYRIX_VERSION_SUFFIX "" CACHE STRING "Pre-release suffix of the version, e.g. beta.1")
set(SKYRIX_VERSION_FULL "${PROJECT_VERSION}")
if(SKYRIX_VERSION_SUFFIX)
  string(APPEND SKYRIX_VERSION_FULL "-${SKYRIX_VERSION_SUFFIX}")
endif()
set_source_files_properties(src/core/AppInfo.cpp PROPERTIES
  COMPILE_DEFINITIONS "SKYRIX_VERSION=\"${SKYRIX_VERSION_FULL}\"")
# The backends are not linked (loaded at run time): built with the app all the same.
foreach(t ggml-cpu ggml-vulkan)
  if(TARGET ${t})
    add_dependencies(skyrix_core ${t})
  endif()
endforeach()
# Skill archives (.tar.gz, .zip): the zlib Qt itself uses, else the system's.
find_package(Qt6 QUIET COMPONENTS ZlibPrivate)
if(TARGET Qt6::ZlibPrivate)
  target_link_libraries(skyrix_core PRIVATE Qt6::ZlibPrivate)
else()
  find_package(ZLIB REQUIRED)
  target_link_libraries(skyrix_core PRIVATE ZLIB::ZLIB)
endif()
if(APPLE)
  # SecretStore: the login Keychain.
  target_link_libraries(skyrix_core PRIVATE "-framework Security" "-framework CoreFoundation")
endif()
if(WIN32)
  target_link_libraries(skyrix_core PRIVATE dwmapi crypt32 advapi32)
endif()

# --- Application ---
set(SKYRIX_ICON_RC "")
if(WIN32)
  configure_file(assets/icon/app.rc.in ${CMAKE_BINARY_DIR}/app.rc @ONLY)
  set(SKYRIX_ICON_RC ${CMAKE_BINARY_DIR}/app.rc)
endif()

qt_add_executable(skyrix_code WIN32 MACOSX_BUNDLE src/main.cpp src/ui/DevInput.cpp src/ui/DevInput.h ${SKYRIX_ICON_RC})
set_target_properties(skyrix_code PROPERTIES OUTPUT_NAME "SkyrixCode")
if(APPLE)
  set(MACOSX_BUNDLE_ICON_FILE icon.icns)
  set_source_files_properties(${CMAKE_SOURCE_DIR}/assets/icon/icon.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  target_sources(skyrix_code PRIVATE assets/icon/icon.icns)
endif()

file(GLOB SKYRIX_ICONS RELATIVE ${CMAKE_SOURCE_DIR} CONFIGURE_DEPENDS assets/icons/*.svg assets/providers/*.svg)

qt_add_qml_module(skyrix_code
  URI Skyrix
  VERSION 1.0
  SOURCES
    src/ui/QmlSingletons.h
    src/ui/CodeHighlighter.cpp src/ui/CodeHighlighter.h
    src/ui/TerminalView.cpp src/ui/TerminalView.h
    src/ui/DevServerProbe.cpp src/ui/DevServerProbe.h
    src/ui/MentionHighlighter.cpp src/ui/MentionHighlighter.h
    src/ui/SvgIcon.cpp src/ui/SvgIcon.h
    src/ui/TextViewport.cpp src/ui/TextViewport.h
    src/ui/PageInput.cpp src/ui/PageInput.h
    src/ui/BrowserCookies.cpp src/ui/BrowserCookies.h
  QML_FILES
    src/ui/qml/Main.qml
    ${SKYRIX_THEME_QML}
    src/ui/qml/components/SxIcon.qml
    src/ui/qml/components/SxLabel.qml
    src/ui/qml/components/SxButton.qml
    src/ui/qml/components/SxIconButton.qml
    src/ui/qml/components/SxCaptionButtons.qml
    src/ui/qml/components/SxWindowDragArea.qml
    src/ui/qml/components/SxToolTip.qml
    src/ui/qml/components/SxTextField.qml
    src/ui/qml/components/SxSelect.qml
    src/ui/qml/components/SxTabBar.qml
    src/ui/qml/components/SxTabButton.qml
    src/ui/qml/components/SxMenu.qml
    src/ui/qml/components/SxMenuItem.qml
    src/ui/qml/components/SxMenuSeparator.qml
    src/ui/qml/components/SxDialog.qml
    src/ui/qml/components/SxToastHost.qml
    src/ui/qml/components/SxProgressRing.qml
    src/ui/qml/components/SxContextBar.qml
    src/ui/qml/components/SxRoundedImage.qml
    src/ui/qml/components/SxImageViewer.qml
    src/ui/qml/components/SxTree.qml
    src/ui/qml/components/SxSignalLine.qml
    src/ui/qml/components/SxSignalDot.qml
    src/ui/qml/components/SxKeycap.qml
    src/ui/qml/components/SxPopupBackground.qml
    src/ui/qml/components/SxProjectIcon.qml
    src/ui/qml/components/SxChoiceChip.qml
    src/ui/qml/components/SxSwitch.qml
    src/ui/qml/components/SxModelPicker.qml
    src/ui/qml/components/SxSegmented.qml
    src/ui/qml/components/SxPanelTab.qml
    src/ui/qml/components/SxScrollBar.qml
    src/ui/qml/components/SxAutoScroll.qml
    src/ui/qml/components/SxNestedWheel.qml
    src/ui/qml/components/SxPanelTabs.qml
    src/ui/qml/settings/ProviderLogo.qml
    src/ui/qml/settings/ProviderRow.qml
    src/ui/qml/settings/ProvidersPage.qml
    src/ui/qml/settings/ActivityHeatmap.qml
    src/ui/qml/settings/UsageChart.qml
    src/ui/qml/settings/StatisticsPage.qml
    src/ui/qml/settings/AccountsPage.qml
    src/ui/qml/settings/SkillsPage.qml
    src/ui/qml/settings/PluginsPage.qml
    src/ui/qml/settings/McpPage.qml
    src/ui/qml/settings/PermissionsPage.qml
    src/ui/qml/settings/AdvancedPage.qml
    src/ui/qml/settings/VoicePage.qml
    src/ui/qml/settings/UpdatesPage.qml
    src/ui/qml/settings/ConnectionsPage.qml
    src/ui/qml/settings/ShortcutsPage.qml
    src/ui/qml/chat/MarkdownView.qml
    src/ui/qml/chat/CodeBlock.qml
    src/ui/qml/chat/PatchView.qml
    src/ui/qml/chat/SlotModel.qml
    src/ui/qml/state/Workspace.qml
    src/ui/qml/state/Prefs.qml
    src/ui/qml/state/Ambient.qml
    src/ui/qml/components/SxAmbientUser.qml
    src/ui/qml/shell/PanelCluster.qml
    src/ui/qml/shell/AgentWatchView.qml
    src/ui/qml/shell/CenterPane.qml
    src/ui/qml/shell/CommandPalette.qml
    src/ui/qml/shell/Composer.qml
    src/ui/qml/shell/ContextMeter.qml
    src/ui/qml/shell/LeftSidebar.qml
    src/ui/qml/shell/RightPanel.qml
    src/ui/qml/panels/FilesPanel.qml
    src/ui/qml/panels/InfoPanel.qml
    src/ui/qml/panels/ContextDetail.qml
    src/ui/qml/panels/ProjectDiffView.qml
    src/ui/qml/panels/AgentRow.qml
    src/ui/qml/panels/BackgroundRow.qml
    src/ui/qml/panels/SideChatPanel.qml
    src/ui/qml/panels/EditorPanel.qml
    src/ui/qml/panels/BrowserPanel.qml
    src/ui/qml/panels/BrowserSession.qml
    src/ui/qml/panels/BrowserProfile.qml
    src/ui/qml/panels/TerminalPanel.qml
    src/ui/qml/panels/WebView.qml
    src/ui/qml/panels/DevToolsWindow.qml
    src/ui/qml/panels/BrowserAgent.js
    src/ui/qml/shell/SessionRow.qml
    src/ui/qml/shell/ProjectRow.qml
    src/ui/qml/shell/NewSessionView.qml
    src/ui/qml/shell/SessionView.qml
    src/ui/qml/shell/SettingsDialog.qml
    src/ui/qml/shell/Onboarding.qml
    src/ui/qml/shell/SidebarRow.qml
    src/ui/qml/shell/StatusBar.qml
    src/ui/qml/shell/NotificationCenter.qml
    src/ui/qml/shell/ProjectFolderDialog.qml
    src/ui/qml/shell/ProjectPicker.qml
    src/ui/qml/shell/SandboxBadge.qml
    src/ui/qml/chat/Transcript.qml
    src/ui/qml/chat/QueueTray.qml
    src/ui/qml/chat/TodoTray.qml
    src/ui/qml/chat/PermissionCard.qml
    src/ui/qml/chat/PlanCard.qml
    src/ui/qml/chat/QuestionCard.qml
    src/ui/qml/chat/ChangesCard.qml
  RESOURCES
    assets/icon/icon-64.png
    assets/icon/icon-128.png
    assets/icon/icon-256.png
    ${SKYRIX_ICONS}
)
# Bundled fonts (OFL), loaded at startup from :/fonts/.
file(GLOB SKYRIX_FONTS CONFIGURE_DEPENDS third_party/fonts/*/*.ttf)
foreach(_f ${SKYRIX_FONTS})
  get_filename_component(_n ${_f} NAME)
  set_source_files_properties(${_f} PROPERTIES QT_RESOURCE_ALIAS ${_n})
endforeach()
qt_add_resources(skyrix_code "fonts" PREFIX "/fonts" FILES ${SKYRIX_FONTS})

# qmltyperegistrations includes QmlSingletons.h by bare name.
target_include_directories(skyrix_code PRIVATE src/ui)
target_link_libraries(skyrix_code PRIVATE skyrix_core Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Svg)
# TextViewport reaches into Qt Quick's text edit (no public API for its viewport refresh).
target_link_libraries(skyrix_code PRIVATE Qt6::QuickPrivate)
# Built-in Agent Skills (our own, MIT): a real folder next
# to the executable, so skill files and scripts have paths the agent can use. Copied on every
# build (only what changed), not just when the executable relinks.
add_custom_target(skyrix_skills ALL
  COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different ${CMAKE_SOURCE_DIR}/skills $<TARGET_FILE_DIR:skyrix_code>/skills
  COMMENT "Built-in skills")
add_dependencies(skyrix_code skyrix_skills)
if(TARGET Qt6::WebEngineQuick)
  target_link_libraries(skyrix_code PRIVATE Qt6::WebEngineQuick)
  target_compile_definitions(skyrix_code PRIVATE SKYRIX_HAS_WEBENGINE)
endif()

# UI translations (English is the source): i18n/skyrix_<lang>.ts, compiled into :/i18n.
# In the core library, so tests have them too. Refresh the .ts files with the lupdate target.
qt_add_translations(TARGETS skyrix_core
  SOURCE_TARGETS skyrix_code skyrix_core
  TS_FILES i18n/skyrix_cs.ts
  PLURALS_TS_FILE i18n/skyrix_en.ts
  RESOURCE_PREFIX /i18n
  LUPDATE_OPTIONS -no-obsolete -locations none)

add_subdirectory(tests)
