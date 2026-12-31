cmake_minimum_required(VERSION 3.21)
project(Cohort VERSION 0.16.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

option(EQB_BUILD_GUI   "Build the Qt desktop app"        ON)
option(EQB_BUILD_TESTS "Build the unit tests"            ON)
option(EQB_BUILD_TOOLS "Build the command-line tools"    ON)

find_package(Threads REQUIRED)

# SQLite: the system's on Linux (distributions build it with FTS5, which search needs). Windows has
# none and macOS's may lack FTS5, so there the official amalgamation is fetched (hash-checked) and
# compiled in with FTS5 on.
if(WIN32 OR APPLE)
  set(EQB_BUNDLED_SQLITE_DEFAULT ON)
else()
  set(EQB_BUNDLED_SQLITE_DEFAULT OFF)
endif()
option(EQB_BUNDLED_SQLITE "Compile SQLite in (downloads the amalgamation) instead of using the system's" ${EQB_BUNDLED_SQLITE_DEFAULT})
if(EQB_BUNDLED_SQLITE)
  include(FetchContent)
  FetchContent_Declare(sqlite_amalgamation
    URL https://www.sqlite.org/2026/sqlite-amalgamation-3540100.zip
    URL_HASH SHA3_256=92281c86e2957f9b9305890f9ac04204caa7b677cc868dc326d942689df28e30
    DOWNLOAD_EXTRACT_TIMESTAMP ON)
  FetchContent_MakeAvailable(sqlite_amalgamation)
  add_library(eqb_sqlite3 STATIC ${sqlite_amalgamation_SOURCE_DIR}/sqlite3.c)
  target_include_directories(eqb_sqlite3 PUBLIC ${sqlite_amalgamation_SOURCE_DIR})
  target_compile_definitions(eqb_sqlite3 PRIVATE SQLITE_ENABLE_FTS5 SQLITE_THREADSAFE=1 SQLITE_DEFAULT_FOREIGN_KEYS=0
                                                 SQLITE_OMIT_LOAD_EXTENSION)
  if(NOT WIN32)
    target_link_libraries(eqb_sqlite3 PRIVATE ${CMAKE_DL_LIBS} Threads::Threads)
  endif()
  set(EQB_SQLITE eqb_sqlite3)
else()
  find_package(SQLite3 REQUIRED)
  if(TARGET SQLite3::SQLite3)
    set(EQB_SQLITE SQLite3::SQLite3)
  else()
    set(EQB_SQLITE SQLite::SQLite3)
  endif()
endif()

if(MSVC)
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS NOMINMAX UNICODE _UNICODE)
  set(EQB_WARNINGS /W4 /permissive- /utf-8)
else()
  set(EQB_WARNINGS -Wall -Wextra -Wpedantic -Wshadow -Wno-unused-parameter)
endif()

# ---- core: log tailing, parsing, fight tracking, storage. No GUI dependency. ----
add_library(eqb_core STATIC
  src/core/Timestamp.cpp
  src/core/Parser.cpp
  src/core/Tailer.cpp
  src/core/LogArchive.cpp
  src/core/Seal.cpp
  src/core/Tracker.cpp
  src/core/Store.cpp
  src/core/LogDiscovery.cpp
  src/core/Engine.cpp
  src/core/Combat.cpp
  src/core/SearchQuery.cpp
  src/core/Knowledge.cpp
  src/core/GameData.cpp
  src/core/World.cpp
  src/core/Crawl.cpp
  src/core/Raids.cpp
  src/core/Delaunay.cpp
  src/core/Floor.cpp
  src/core/Rag.cpp
  src/core/Kits.cpp
  src/core/SpellTimers.cpp
  src/core/SpellChoice.cpp
  src/core/Achievements.cpp
  src/core/DropRate.cpp
  src/core/MobDrops.cpp
  src/core/Exalt.cpp
  src/core/Replay.cpp
  src/core/LogMerge.cpp
  src/core/LevelStats.cpp
  src/core/CrowdControl.cpp
  src/core/Quests.cpp
  src/core/SpawnPoints.cpp
  src/core/Respawn.cpp
  src/core/Tiers.cpp
  src/core/GameSettings.cpp
)
target_include_directories(eqb_core PUBLIC src)
target_link_libraries(eqb_core PUBLIC ${EQB_SQLITE} Threads::Threads)
target_compile_options(eqb_core PRIVATE ${EQB_WARNINGS})

# ---- GUI: Qt 6 Widgets ----
if(EQB_BUILD_GUI)
  set(CMAKE_AUTOMOC ON)
  if(APPLE)
    # Qt 6.8's FindWrapOpenGL links Apple's old AGL framework, which recent macOS SDKs (26+) no
    # longer have: point it at OpenGL, which every SDK has and Qt links anyway.
    set(WrapOpenGL_AGL "-framework OpenGL" CACHE STRING "What Qt links in place of AGL")
  endif()
  find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets Network)
  qt_standard_project_setup()
  qt_add_executable(cohort-eql WIN32 MACOSX_BUNDLE
    src/ui/main.cpp
    src/ui/MainWindow.cpp
    src/ui/CombatPanel.cpp
    src/ui/Actors.cpp
    src/ui/OverlayWindow.cpp
    src/ui/FloatingPanel.cpp
    src/ui/GameWindow.cpp
    src/ui/Pages.cpp
    src/ui/Overview.cpp
    src/ui/Charts.cpp
    src/ui/Timeline.cpp
    src/ui/FightBrowser.cpp
    src/ui/ItemView.cpp
    src/ui/MapViews.cpp
    src/ui/MapsPage.cpp
    src/ui/MapAtlas.cpp
    src/ui/CrawlTracker.cpp
    src/ui/CrawlPage.cpp
    src/ui/RaidsPage.cpp
    src/ui/CrawlOverlay.cpp
    src/ui/AAPage.cpp
    src/ui/LevelingPage.cpp
    src/ui/LevelingOverlay.cpp
    src/ui/AbilityCard.cpp
    src/ui/BarList.cpp
    src/ui/Platform.cpp
    src/ui/WindowIcon.cpp
    src/ui/LogBackup.cpp
    src/ui/ArchiveDialog.cpp
    src/ui/StatusStats.cpp
    src/ui/BellButton.cpp
    src/ui/AssistantPage.cpp
    src/ui/LlmClient.cpp
    src/ui/LlmWire.cpp
    src/ui/UpdateCheck.cpp
    src/ui/UpdateWire.cpp
    src/ui/SpawnShare.cpp
    src/ui/WidgetSpec.cpp
    src/ui/CustomOverlay.cpp
    src/ui/WidgetData.cpp
    src/ui/ZoneMap.cpp
    src/ui/PhoneServer.cpp
    src/ui/PhoneView.cpp
    src/ui/HomeNetwork.cpp
    src/ui/Qr.cpp
    src/ui/OverlayEditor.cpp
    src/ui/Util.cpp
    src/ui/Gear.cpp
    src/ui/Alerts.cpp
    src/ui/GinaImport.cpp
    src/ui/AlertOverlay.cpp
    src/ui/BuffsOverlay.cpp
    src/ui/DocDialog.cpp
    src/ui/DesktopEntry.cpp
    src/ui/KitsPage.cpp
    src/ui/HuntPage.cpp
    src/ui/QuestsPage.cpp
    src/ui/TriggersPage.cpp
    src/ui/TimersPage.cpp
    src/ui/FactionsPage.cpp
    src/ui/AchievementsPage.cpp
    src/ui/Exports.cpp
    src/ui/ExportReminder.cpp
    src/ui/Exalts.cpp
    src/ui/ExaltFinder.cpp
    src/ui/SearchPage.cpp
    src/ui/ZoneLootPanel.cpp
    src/ui/GameSettingsDialog.cpp
    src/ui/FightCard.cpp
    src/ui/CardLayout.cpp
    src/ui/CardBuilder.cpp
    src/ui/StopwatchOverlay.cpp
    src/ui/TodoOverlay.cpp
    src/ui/TodoPage.cpp
  )
  target_link_libraries(cohort-eql PRIVATE eqb_core Qt6::Widgets Qt6::Network)
  if(WIN32)
    target_link_libraries(cohort-eql PRIVATE iphlpapi)  # (which router this network has: HomeNetwork.cpp)
  endif()
  # The alert sounds (tools/sounds/make_sounds.py renders them).
  # Six packs: data/sounds (day shift), and the night, starship-day, starship-night, faire and
  # overdrive folders.
  set(EQB_SOUND_FILES "")
  foreach(pack_dir "" "night/" "starship-day/" "starship-night/" "faire/" "overdrive/")
    foreach(sound tell alert upgrade found timer low)
      list(APPEND EQB_SOUND_FILES "data/sounds/${pack_dir}${sound}.wav")
    endforeach()
  endforeach()
  qt_add_resources(cohort-eql "sounds" PREFIX "/sounds" BASE data/sounds FILES ${EQB_SOUND_FILES})
  # The phone view's page (PhoneServer serves it).
  set(EQB_PHONE_FILES src/ui/phone/index.html src/ui/phone/app.js src/ui/phone/app.css src/ui/phone/hmac.js src/ui/phone/seal.js src/ui/phone/sortable.js
    src/ui/phone/awake.mp4 src/ui/phone/icon.png)
  qt_add_resources(cohort-eql "phone" PREFIX "/phone" BASE src/ui/phone FILES ${EQB_PHONE_FILES})
  # Help > Help Documentation, Changelog and License read these, built in (they work offline).
  qt_add_resources(cohort-eql "docs" PREFIX "/docs" BASE .
    FILES docs/HELP.md CHANGELOG.md LICENSE THIRD_PARTY_NOTICES.md data/sounds/NOTICE.txt)
  # One version number for the whole project: project(... VERSION) above.
  target_compile_definitions(cohort-eql PRIVATE EQB_VERSION="${PROJECT_VERSION}")
  # The app's icon: the window's (built in), Windows' (.rc, with version info), macOS's (.icns).
  qt_add_resources(cohort-eql "icons" PREFIX "/icons" BASE packaging/icons FILES packaging/icons/cohort-eql.png)
  if(WIN32)
    configure_file(packaging/cohort-eql.rc.in ${CMAKE_BINARY_DIR}/cohort-eql.rc @ONLY)
    target_sources(cohort-eql PRIVATE ${CMAKE_BINARY_DIR}/cohort-eql.rc)
  elseif(APPLE)
    set(EQB_ICNS ${CMAKE_SOURCE_DIR}/packaging/icons/cohort-eql.icns)
    set_source_files_properties(${EQB_ICNS} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    target_sources(cohort-eql PRIVATE ${EQB_ICNS})
    set_target_properties(cohort-eql PROPERTIES
      MACOSX_BUNDLE_BUNDLE_NAME "Cohort"
      MACOSX_BUNDLE_GUI_IDENTIFIER "io.github.lwmatysik.cohort-eql"
      MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
      MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
      MACOSX_BUNDLE_ICON_FILE cohort-eql.icns
      MACOSX_BUNDLE_COPYRIGHT "Copyright (c) 2026 Lance Matysik, BSD 3-Clause License")
  endif()
  # Optional: sound effects (Multimedia), spoken alerts (TextToSpeech), desktop notifications on
  # Linux (DBus). Without them alerts beep, stay silent, or use the tray icon.
  find_package(Qt6 QUIET COMPONENTS Multimedia TextToSpeech DBus)
  if(TARGET Qt6::Multimedia)
    target_link_libraries(cohort-eql PRIVATE Qt6::Multimedia)
    target_compile_definitions(cohort-eql PRIVATE EQB_HAVE_MULTIMEDIA)
  endif()
  if(TARGET Qt6::TextToSpeech)
    target_link_libraries(cohort-eql PRIVATE Qt6::TextToSpeech)
    target_compile_definitions(cohort-eql PRIVATE EQB_HAVE_TTS)
  endif()
  if(TARGET Qt6::DBus AND UNIX AND NOT APPLE)
    target_link_libraries(cohort-eql PRIVATE Qt6::DBus)
    target_compile_definitions(cohort-eql PRIVATE EQB_HAVE_DBUS)
  endif()
  # Optional GPU drawing (Settings > Draw with the GPU): Qt's RHI - Vulkan, Metal, Direct3D, OpenGL -
  # through QRhiWidget (Qt 6.7+), which needs Qt's private Gui API, and Qt Shader Tools to build the
  # shaders for every backend. Without them it's left out and the setting is hidden.
  option(EQB_GPU "Build the optional GPU drawing (Qt RHI)" ON)
  option(EQB_REQUIRE_GPU "Fail if the GPU drawing can't be built (release builds)" OFF)
  target_sources(cohort-eql PRIVATE src/ui/Gpu.cpp)
  if(EQB_GPU OR EQB_REQUIRE_GPU)
    # Separately: Qt 6.8 has no GuiPrivate package of its own (its Gui package makes the target), 6.9+ does.
    find_package(Qt6 QUIET COMPONENTS ShaderTools)
    find_package(Qt6 QUIET COMPONENTS GuiPrivate)
    if(TARGET Qt6::GuiPrivate AND COMMAND qt_add_shaders AND Qt6_VERSION VERSION_GREATER_EQUAL 6.7)
      target_sources(cohort-eql PRIVATE src/ui/GpuCanvas.cpp)
      target_link_libraries(cohort-eql PRIVATE Qt6::GuiPrivate)
      target_compile_definitions(cohort-eql PRIVATE EQB_GPU)
      qt_add_shaders(cohort-eql "shaders" PREFIX "/shaders" BASE src/ui/shaders
        FILES src/ui/shaders/lines.vert src/ui/shaders/lines.frag src/ui/shaders/wide.vert src/ui/shaders/wide.frag
              src/ui/shaders/post.vert src/ui/shaders/blur.frag src/ui/shaders/glow.frag)
      message(STATUS "GPU drawing: built in (Qt ${Qt6_VERSION} RHI)")
    elseif(EQB_REQUIRE_GPU)
      message(FATAL_ERROR "GPU drawing needs Qt 6.7+ with its private Gui headers and Qt Shader Tools")
    else()
      message(STATUS "GPU drawing: left out (needs Qt 6.7+, its private Gui headers and Qt Shader Tools)")
    endif()
  endif()
  # View > Show Overlays: which window is in front. Windows and macOS say; on Linux the X server does,
  # for Wine's windows on Wayland too.
  option(EQB_REQUIRE_GAME_WINDOW "Fail if following the game's window can't be built (release builds)" OFF)
  set(EQB_GAME_WINDOW_LIBS "")
  if(APPLE)
    target_sources(cohort-eql PRIVATE src/ui/GameWindow_mac.mm)
    target_link_libraries(cohort-eql PRIVATE "-framework AppKit")
    set(EQB_GAME_WINDOW_LIBS "-framework AppKit")
  elseif(UNIX)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
      pkg_check_modules(XCB QUIET IMPORTED_TARGET xcb)
    endif()
    if(XCB_FOUND)
      target_link_libraries(cohort-eql PRIVATE PkgConfig::XCB)
      target_compile_definitions(cohort-eql PRIVATE EQB_HAVE_XCB)
    elseif(EQB_REQUIRE_GAME_WINDOW)
      message(FATAL_ERROR "Following the game's window needs libxcb (libxcb1-dev)")
    else()
      message(STATUS "Following the game's window: left out (needs libxcb)")
    endif()
  endif()
  # Development runs find the item knowledge in the source tree; installs carry their own copy.
  target_compile_definitions(cohort-eql PRIVATE EQB_DEV_DATA_DIR="${CMAKE_SOURCE_DIR}/data")
  target_compile_options(cohort-eql PRIVATE ${EQB_WARNINGS})

  # Wayland: LayerShellQt turns the floating meter into an always-on-top overlay layer, the only
  # way a Wayland client can stay above other windows. Optional; Plasma ships it.
  if(UNIX AND NOT APPLE)
    option(EQB_LAYER_SHELL "Use LayerShellQt so the floating meter stays on top on Wayland" ON)
    option(EQB_REQUIRE_LAYER_SHELL "Fail if LayerShellQt isn't found (release builds)" OFF)
    if(EQB_LAYER_SHELL OR EQB_REQUIRE_LAYER_SHELL)
      find_package(LayerShellQt QUIET)
      find_package(PkgConfig QUIET)
      if(PkgConfig_FOUND)
        pkg_check_modules(WAYLAND_CLIENT QUIET IMPORTED_TARGET wayland-client)
      endif()
      if(LayerShellQt_FOUND AND WAYLAND_CLIENT_FOUND)
        target_link_libraries(cohort-eql PRIVATE LayerShellQt::Interface PkgConfig::WAYLAND_CLIENT)
        target_compile_definitions(cohort-eql PRIVATE EQB_HAVE_LAYER_SHELL)
        # Window::setActivateOnShow came in a later LayerShellQt than some builds have (the AppImage's).
        include(CheckCXXSourceCompiles)
        set(CMAKE_REQUIRED_LIBRARIES LayerShellQt::Interface)
        check_cxx_source_compiles("#include <LayerShellQt/Window>
          int main() { LayerShellQt::Window* w = nullptr; if (w) w->setActivateOnShow(false); return 0; }"
          EQB_LAYER_SHELL_ACTIVATE_ON_SHOW)
        unset(CMAKE_REQUIRED_LIBRARIES)
        if(EQB_LAYER_SHELL_ACTIVATE_ON_SHOW)
          target_compile_definitions(cohort-eql PRIVATE EQB_LAYER_SHELL_ACTIVATE_ON_SHOW)
        endif()
        message(STATUS "LayerShellQt ${LayerShellQt_VERSION}: native Wayland overlay enabled")
      elseif(EQB_REQUIRE_LAYER_SHELL)
        message(FATAL_ERROR "LayerShellQt (and wayland-client) not found, and EQB_REQUIRE_LAYER_SHELL is on: without "
                            "it the overlays fall behind the game on Wayland")
      else()
        message(WARNING "LayerShellQt not found: on Wayland the floating meter will be an ordinary window "
                        "(install layer-shell-qt / liblayershellqtinterface-dev for an always-on-top overlay)")
      endif()
    endif()

    # Wayland: the windows' icon, sent by the app itself (see WindowIcon.h). Qt 6.9+ does it. Needs
    # Qt's private Gui API for a window's Wayland role, and wayland-scanner, which comes with
    # libwayland's headers.
    option(EQB_REQUIRE_WINDOW_ICON "Fail if sending window icons on Wayland can't be built (release builds)" OFF)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
      pkg_check_modules(WAYLAND_CLIENT QUIET IMPORTED_TARGET wayland-client)
    endif()
    find_program(WAYLAND_SCANNER wayland-scanner)
    find_package(Qt6 QUIET COMPONENTS GuiPrivate)
    if(Qt6_VERSION VERSION_GREATER_EQUAL 6.9)
      message(STATUS "Window icons on Wayland: sent by Qt ${Qt6_VERSION}")
    elseif(TARGET Qt6::GuiPrivate AND WAYLAND_CLIENT_FOUND AND WAYLAND_SCANNER)
      set(icon_xml ${CMAKE_SOURCE_DIR}/src/ui/wayland/xdg-toplevel-icon-v1.xml)
      set(icon_dir ${CMAKE_BINARY_DIR}/wayland)
      file(MAKE_DIRECTORY ${icon_dir})
      add_custom_command(
        OUTPUT ${icon_dir}/xdg-toplevel-icon-v1-client-protocol.h ${icon_dir}/xdg-toplevel-icon-v1-protocol.c
        COMMAND ${WAYLAND_SCANNER} client-header ${icon_xml} ${icon_dir}/xdg-toplevel-icon-v1-client-protocol.h
        COMMAND ${WAYLAND_SCANNER} private-code ${icon_xml} ${icon_dir}/xdg-toplevel-icon-v1-protocol.c
        DEPENDS ${icon_xml} VERBATIM)
      target_sources(cohort-eql PRIVATE ${icon_dir}/xdg-toplevel-icon-v1-client-protocol.h ${icon_dir}/xdg-toplevel-icon-v1-protocol.c)
      target_include_directories(cohort-eql SYSTEM PRIVATE ${icon_dir})
      target_link_libraries(cohort-eql PRIVATE Qt6::GuiPrivate PkgConfig::WAYLAND_CLIENT)
      target_compile_definitions(cohort-eql PRIVATE EQB_HAVE_WINDOW_ICON)
      message(STATUS "Window icons on Wayland: built in")
    elseif(EQB_REQUIRE_WINDOW_ICON)
      message(FATAL_ERROR "Window icons on Wayland need Qt's private Gui headers, wayland-client and wayland-scanner")
    else()
      message(STATUS "Window icons on Wayland: left out (needs Qt's private Gui headers, wayland-client and wayland-scanner)")
    endif()
  endif()

  install(TARGETS cohort-eql RUNTIME DESTINATION bin BUNDLE DESTINATION .)
  # The licence, notices, changelog and help travel with every install too.
  if(WIN32)
    set(EQB_DOC_DIR bin)
  elseif(APPLE)
    set(EQB_DOC_DIR cohort-eql.app/Contents/Resources)
  else()
    set(EQB_DOC_DIR share/doc/cohort-eql)
  endif()
  install(FILES LICENSE THIRD_PARTY_NOTICES.md CHANGELOG.md docs/HELP.md DESTINATION ${EQB_DOC_DIR})
  if(UNIX AND NOT APPLE)  # menu entry and icon, for distributions and the AppImage
    install(FILES packaging/cohort-eql.desktop DESTINATION share/applications)
    install(FILES packaging/icons/cohort-eql.svg DESTINATION share/icons/hicolor/scalable/apps)
    install(FILES packaging/icons/cohort-eql.png DESTINATION share/icons/hicolor/256x256/apps)
  endif()
  # The alert sounds are built into the app; their samples' licence notice ships beside it.
  if(WIN32)
    install(FILES data/sounds/NOTICE.txt DESTINATION bin RENAME SOUNDS-NOTICE.txt)
  elseif(APPLE)
    install(FILES data/sounds/NOTICE.txt DESTINATION cohort-eql.app/Contents/Resources RENAME SOUNDS-NOTICE.txt)
  else()
    install(FILES data/sounds/NOTICE.txt DESTINATION share/doc/cohort-eql RENAME SOUNDS-NOTICE.txt)
  endif()
  # Item knowledge (built by tools/knowledge/build_knowledge.py) ships beside the app:
  # Windows next to the .exe, Linux in share/cohort-eql, macOS in the bundle's Resources.
  if(EXISTS "${CMAKE_SOURCE_DIR}/data/knowledge.sqlite")
    if(WIN32)
      install(FILES data/knowledge.sqlite DESTINATION bin)
    elseif(APPLE)
      install(FILES data/knowledge.sqlite DESTINATION cohort-eql.app/Contents/Resources)
    else()
      install(FILES data/knowledge.sqlite DESTINATION share/cohort-eql)
    endif()
  endif()
endif()

# ---- tools ----
if(EQB_BUILD_TOOLS)
  add_executable(eqb-scan tools/eqb_scan.cpp)
  target_link_libraries(eqb-scan PRIVATE eqb_core)
  target_compile_options(eqb-scan PRIVATE ${EQB_WARNINGS})
  add_executable(eqb-merge tools/eqb_merge.cpp)
  target_link_libraries(eqb-merge PRIVATE eqb_core)
  target_compile_options(eqb-merge PRIVATE ${EQB_WARNINGS})
  add_executable(eqb-rag tools/eqb_rag.cpp)
  target_link_libraries(eqb-rag PRIVATE eqb_core)
  target_compile_options(eqb-rag PRIVATE ${EQB_WARNINGS})
endif()

# ---- tests ----
if(EQB_BUILD_TESTS)
  enable_testing()
  add_executable(eqb_tests tests/test_main.cpp tests/test_parser.cpp tests/test_tracker.cpp tests/test_store.cpp tests/test_combat.cpp tests/test_search.cpp tests/test_knowledge.cpp tests/test_world.cpp tests/test_crawl.cpp tests/test_raids.cpp tests/test_floor.cpp tests/test_raster.cpp tests/test_rag.cpp tests/test_kits.cpp tests/test_spelltimers.cpp tests/test_spellchoice.cpp tests/test_replay.cpp tests/test_logmerge.cpp tests/test_levelstats.cpp tests/test_crowdcontrol.cpp tests/test_respawn_learn.cpp tests/test_quests.cpp tests/test_spawnpoints.cpp tests/test_engine.cpp tests/test_achievements.cpp tests/test_droprate.cpp tests/test_exalt.cpp tests/test_gamesettings.cpp tests/test_seal.cpp)
  target_link_libraries(eqb_tests PRIVATE eqb_core)
  target_compile_definitions(eqb_tests PRIVATE EQB_SOURCE_DIR="${CMAKE_SOURCE_DIR}")  # for .eqb-test.env
  target_compile_options(eqb_tests PRIVATE ${EQB_WARNINGS})
  add_test(NAME eqb_tests COMMAND eqb_tests)
  find_package(Python3 COMPONENTS Interpreter QUIET)
  if(Python3_Interpreter_FOUND)  # the knowledge builder's parsing (no network)
    add_test(NAME knowledge_tool_tests COMMAND Python3::Interpreter -B ${CMAKE_SOURCE_DIR}/tools/knowledge/test_build_knowledge.py)
  endif()
  if(EQB_BUILD_GUI)  # the assistant's wire formats: Qt Core and Network, no GUI
    add_executable(eqb_wire_tests tests/test_main.cpp tests/test_llmwire.cpp tests/test_updatewire.cpp tests/test_spawnshare.cpp tests/test_widgetspec.cpp tests/test_gina.cpp tests/test_phone.cpp src/core/Seal.cpp src/ui/PhoneServer.cpp src/ui/HomeNetwork.cpp src/ui/Qr.cpp src/ui/GinaImport.cpp src/ui/LlmWire.cpp src/ui/UpdateWire.cpp src/ui/SpawnShare.cpp src/ui/WidgetSpec.cpp)
    target_include_directories(eqb_wire_tests PRIVATE src)
    target_link_libraries(eqb_wire_tests PRIVATE Qt6::Core Qt6::Network)
    if(WIN32)
      target_link_libraries(eqb_wire_tests PRIVATE iphlpapi)
    endif()
    qt_add_resources(eqb_wire_tests "phone_test" PREFIX "/phone" BASE src/ui/phone FILES ${EQB_PHONE_FILES})
    target_compile_options(eqb_wire_tests PRIVATE ${EQB_WARNINGS})
    add_test(NAME eqb_wire_tests COMMAND eqb_wire_tests)
    add_executable(eqb_gear_tests tests/test_main.cpp tests/test_gear.cpp tests/test_logbackup.cpp src/ui/Gear.cpp src/ui/Exports.cpp src/ui/LogBackup.cpp)
    target_link_libraries(eqb_gear_tests PRIVATE eqb_core Qt6::Widgets)
    target_compile_options(eqb_gear_tests PRIVATE ${EQB_WARNINGS})
    add_test(NAME eqb_gear_tests COMMAND eqb_gear_tests)
    # The alerts, on their own (silent: without Qt Multimedia they'd only beep, and EQB_QUIET stops that).
    add_executable(eqb_alert_tests tests/test_main.cpp tests/test_alerts.cpp src/ui/Alerts.cpp src/ui/BellButton.cpp src/ui/Gear.cpp src/ui/Exports.cpp src/ui/GinaImport.cpp)
    target_link_libraries(eqb_alert_tests PRIVATE eqb_core Qt6::Widgets)
    target_compile_options(eqb_alert_tests PRIVATE ${EQB_WARNINGS})
    add_test(NAME eqb_alert_tests COMMAND eqb_alert_tests)
    set_tests_properties(eqb_alert_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;EQB_QUIET=1")
    # The fight infographic: its layout, and that it draws.
    add_executable(eqb_card_tests tests/test_main.cpp tests/test_card.cpp src/ui/CardBuilder.cpp src/ui/FightCard.cpp src/ui/CardLayout.cpp src/ui/Util.cpp src/ui/Charts.cpp src/ui/Gpu.cpp)
    target_link_libraries(eqb_card_tests PRIVATE eqb_core Qt6::Widgets)
    target_compile_options(eqb_card_tests PRIVATE ${EQB_WARNINGS})
    add_test(NAME eqb_card_tests COMMAND eqb_card_tests)
    # (Offscreen, Qt on Windows has no fonts of its own: without these the infographic has no words.)
    set_tests_properties(eqb_card_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen$<$<PLATFORM_ID:Windows>:;QT_QPA_FONTDIR=C:/Windows/Fonts>")
    # The overlays that follow the game's window.
    add_executable(eqb_follow_tests tests/test_main.cpp tests/test_follow.cpp src/ui/GameWindow.cpp src/ui/FloatingPanel.cpp src/ui/Platform.cpp src/ui/Util.cpp src/ui/Charts.cpp src/ui/Gpu.cpp)
    if(APPLE)
      target_sources(eqb_follow_tests PRIVATE src/ui/GameWindow_mac.mm)
    endif()
    target_link_libraries(eqb_follow_tests PRIVATE eqb_core Qt6::Widgets ${EQB_GAME_WINDOW_LIBS})
    target_compile_options(eqb_follow_tests PRIVATE ${EQB_WARNINGS})
    add_test(NAME eqb_follow_tests COMMAND eqb_follow_tests)
    set_tests_properties(eqb_follow_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
    find_program(EQB_NODE node)
    if(EQB_NODE)  # the phone page's keys and encryption, against Node's own
      add_test(NAME phone_seal_tests COMMAND ${EQB_NODE} ${CMAKE_SOURCE_DIR}/tests/test_seal.mjs)
      add_test(NAME phone_hmac_tests COMMAND ${EQB_NODE} ${CMAKE_SOURCE_DIR}/tests/test_hmac.mjs)
    endif()
  endif()
endif()

# ---- a Debian/Ubuntu package (cpack), against that distribution's own Qt ----
# Built per distribution, in its container, by packaging/linux/build-deb.sh: EQB_DEB names it
# (debian13, ubuntu26.04) - in the package's version and file name, and to the update check, which
# then points at the same distribution's .deb.
set(EQB_DEB "" CACHE STRING "Build a .deb for this distribution (debian13, ubuntu26.04); empty for none")
if(EQB_DEB AND EQB_BUILD_GUI AND UNIX AND NOT APPLE)
  if(NOT EQB_DEB MATCHES "^[a-z]+[0-9.]+$")
    message(FATAL_ERROR "EQB_DEB (${EQB_DEB}) should be a distribution and its version, like debian13 or ubuntu26.04")
  endif()
  target_compile_definitions(cohort-eql PRIVATE EQB_DEB="${EQB_DEB}")
  install(FILES LICENSE DESTINATION share/doc/cohort-eql RENAME copyright)  # where Debian looks for it
  execute_process(COMMAND dpkg --print-architecture OUTPUT_VARIABLE EQB_DEB_ARCH OUTPUT_STRIP_TRAILING_WHITESPACE)
  set(CPACK_GENERATOR DEB)
  set(CPACK_PACKAGE_NAME cohort-eql)
  set(CPACK_PACKAGE_VENDOR "Cohort")
  set(CPACK_PACKAGING_INSTALL_PREFIX /usr)
  set(CPACK_STRIP_FILES ON)
  set(CPACK_DEBIAN_PACKAGE_VERSION ${PROJECT_VERSION})
  set(CPACK_DEBIAN_PACKAGE_RELEASE "1~${EQB_DEB}")
  set(CPACK_DEBIAN_PACKAGE_ARCHITECTURE ${EQB_DEB_ARCH})
  set(CPACK_DEBIAN_FILE_NAME "Cohort-${PROJECT_VERSION}-${EQB_DEB}-${EQB_DEB_ARCH}.deb")
  set(CPACK_DEBIAN_PACKAGE_MAINTAINER "Lance Matysik <9015082+lwmatysik@users.noreply.github.com>")
  set(CPACK_DEBIAN_PACKAGE_HOMEPAGE "https://lwmatysik.github.io/cohort-eql/")
  set(CPACK_DEBIAN_PACKAGE_SECTION games)
  set(CPACK_DEBIAN_PACKAGE_PRIORITY optional)
  set(CPACK_DEBIAN_PACKAGE_DESCRIPTION "companion for EverQuest Legends, read from your log
 Cohort reads your EverQuest Legends log as you play: a DPS meter, overlays
 over the game, buff timers, alerts, a leveling tracker, gear kits, maps,
 loot and treasure hunting, quests and AAs.")
  # The libraries it links are found by dpkg-shlibdeps; these are the plugins Qt loads by name: the
  # Wayland platform, layer-shell (the overlays above the game on Wayland) and SVG icons.
  set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
  set(CPACK_DEBIAN_PACKAGE_DEPENDS "qt6-wayland, layer-shell-qt, qt6-svg-plugins")
  # Spoken alerts, and the desktop's own file dialogs and colours.
  set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "qt6-speech-speechd-plugin, speech-dispatcher, qt6-xdgdesktopportal-platformtheme")
  set(CPACK_DEBIAN_COMPRESSION_TYPE xz)
  include(CPack)
endif()
