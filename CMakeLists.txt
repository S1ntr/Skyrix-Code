cmake_minimum_required(VERSION 3.25)
project(SkyrixCode VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Plan targets Qt 6.12; 6.8 LTS accepted until 6.12 is installed.
find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Quick QuickControls2 Test)
qt_standard_project_setup(REQUIRES 6.8)

enable_testing()

# Core library (grows with each phase); linked by app and tests.
add_library(skyrix_core STATIC src/core/AppInfo.cpp src/core/AppInfo.h)
target_include_directories(skyrix_core PUBLIC src)
target_link_libraries(skyrix_core PUBLIC Qt6::Core)

# Application
set(SKYRIX_ICON_RC "")
if(WIN32)
  configure_file(assets/icon/app.rc.in ${CMAKE_BINARY_DIR}/app.rc @ONLY)
  set(SKYRIX_ICON_RC ${CMAKE_BINARY_DIR}/app.rc)
endif()

qt_add_executable(skyrix_code WIN32 MACOSX_BUNDLE src/main.cpp ${SKYRIX_ICON_RC})
set_target_properties(skyrix_code PROPERTIES OUTPUT_NAME "SkyrixCode")
if(APPLE)
  set(MACOSX_BUNDLE_ICON_FILE icon.icns)
  set_source_files_properties(${CMAKE_SOURCE_DIR}/assets/icon/icon.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  target_sources(skyrix_code PRIVATE assets/icon/icon.icns)
endif()

qt_add_qml_module(skyrix_code
  URI Skyrix
  VERSION 1.0
  QML_FILES src/ui/qml/Main.qml
  RESOURCES assets/icon/icon-256.png
)
target_link_libraries(skyrix_code PRIVATE skyrix_core Qt6::Quick Qt6::QuickControls2)

add_subdirectory(tests)
