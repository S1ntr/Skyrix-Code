function(skyrix_add_test name)
  add_executable(${name} ${name}.cpp)
  target_link_libraries(${name} PRIVATE skyrix_core Qt6::Test)
  add_test(NAME ${name} COMMAND ${name})
endfunction()

skyrix_add_test(test_appinfo)
skyrix_add_test(test_fuzzy)
skyrix_add_test(test_commandregistry)
skyrix_add_test(test_layoutstate)
skyrix_add_test(test_sse)
skyrix_add_test(test_anthropic)
skyrix_add_test(test_anthropic_transport)
skyrix_add_test(test_usage)
skyrix_add_test(test_secrets)
skyrix_add_test(test_providers)
skyrix_add_test(test_markdown)
skyrix_add_test(test_sessions)
skyrix_add_test(test_chat_providers)

# UI smoke test: loads the full QML app offscreen, fails on any QML warning.
add_test(NAME ui_selftest
  COMMAND skyrix_code --selftest --settings-file ${CMAKE_CURRENT_BINARY_DIR}/selftest-layout.ini)
set_tests_properties(ui_selftest PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_FORCE_STDERR_LOGGING=1" TIMEOUT 60)
