#include "core/Config.hpp"
#include "core/FileShelf.hpp"
#include "core/LauncherCore.hpp"
#include "core/LyricsParser.hpp"
#include "core/Spring.hpp"
#include "core/SysInfo.hpp"
#include "core/TimerEngine.hpp"
#include "core/Version.hpp"
#include "platform/IpcServer.hpp"

#include "third_party/miniz.h"

#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using namespace mydock::linux_app;

namespace {

int gPassed = 0;
int gFailed = 0;

void Check(bool cond, const char* expr, int line) {
    if (cond) {
        ++gPassed;
    } else {
        ++gFailed;
        std::cerr << "FAIL [line " << line << "]: " << expr << '\n';
    }
}

#define CHECK(expr) Check((expr), #expr, __LINE__)

struct TempDirGuard {
    fs::path path;
    explicit TempDirGuard(const std::string& tag) {
        path = fs::temp_directory_path() / ("mydock_test_" + tag + "_" + std::to_string(::getpid()));
        std::error_code ec;
        fs::remove_all(path, ec);
        fs::create_directories(path, ec);
    }
    ~TempDirGuard() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

void WriteTextFile(const fs::path& p, const std::string& content) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream out(p, std::ios::binary);
    out << content;
}

void TestVersion() {
    CHECK(std::string(kVersion) == "1.2.0");
    CHECK(IsNewerVersion("v1.2.1", "1.2.0"));
    CHECK(IsNewerVersion("1.3", "1.2.9"));
    CHECK(IsNewerVersion("v2.0.0", "1.9.9"));
    CHECK(IsNewerVersion("v1.3.0+build5", "1.2.0"));
    CHECK(!IsNewerVersion("v1.2.0", "1.2.0"));
    CHECK(!IsNewerVersion("1.2", "1.2.0"));
    CHECK(!IsNewerVersion("v1.1.9", "1.2.0"));
    CHECK(!IsNewerVersion("v1.2.0-rc1", "1.2.0"));
    CHECK(!IsNewerVersion("invalid", "1.2.0"));
    CHECK(!IsNewerVersion("", "1.2.0"));
}

void TestSpring() {
    CHECK(kExpandK == 510.f && kExpandC == 55.f);
    CHECK(kCollapseK == 520.f && kCollapseC == 46.f);
    CHECK(kSlideK == 370.f && kSlideC == 38.f);
    CHECK(kTileK == 200.f && kTileC == 16.f);

    Spring s;
    s.Snap(0.f);
    CHECK(s.Settled());
    CHECK(!s.Step(1.f / 60.f));

    s.target = 1.f;
    CHECK(!s.Settled());
    int frames = 0;
    while (s.Step(1.f / 60.f) && frames < 300) {
        ++frames;
    }
    CHECK(frames > 0 && frames < 300);
    CHECK(s.Settled());
    CHECK(s.pos == 1.f);
    CHECK(s.vel == 0.f);

    // Tile preset is slightly underdamped and still settles cleanly.
    Spring tile{0.f, 0.f, 100.f, kTileK, kTileC};
    float maxPos = 0.f;
    for (int i = 0; i < 300; ++i) {
        const bool moving = tile.Step(1.f / 60.f);
        maxPos = std::max(maxPos, tile.pos);
        if (!moving) break;
    }
    CHECK(maxPos >= 100.f);
    CHECK(tile.Settled());
    CHECK(tile.pos == 100.f);

    // Zero/negative dt keeps unsettled spring unsettled without NaN.
    Spring z{0.f, 0.f, 1.f, kSlideK, kSlideC};
    CHECK(z.Step(0.f));
    CHECK(z.Step(-0.1f));
    CHECK(std::isfinite(z.pos));
}

void TestConfig() {
    TempDirGuard tmp("cfg");
    const std::string cfgPath = (tmp.path / "nested" / "config.json").string();

    // Missing file writes defaults and returns true.
    Config def;
    CHECK(def.Load(cfgPath));
    CHECK(fs::exists(cfgPath));
    CHECK(def.hoverDelayMs == 250);
    CHECK(def.slides.size() == 4);
    CHECK(def.EnabledSlides().size() == 4);

    // Round-trip all fields including escaped JSON strings and Unicode.
    Config c;
    c.expandOnHover = false;
    c.hoverDelayMs = 420;
    c.browserClickThrough = false;
    c.gameDormantMode = false;
    c.browserExes = {"Zen-Custom"};
    c.mediaExes = {"MPV"};
    c.gameExes = {"SteamGame"};
    c.slides = {{"controls", true}, {"music", false}, {"clipboard", true}, {"clock", true}};
    c.showLyricsOnMinimizedDock = true;
    c.autoCleanAfterDrops = 5;
    c.showTimerOnMinimizedDock = true;
    c.launcherHotkey = "Super+Space";
    c.micMuteHotkey = "Ctrl+Shift+M";
    c.hideHotkey = "Ctrl+Alt+H";
    c.lyricsHotkey = "Ctrl+Alt+Y";
    c.clipboardHotkey = "Ctrl+Shift+V";
    c.clipExcludeExes = {"KeePassXC"};
    c.monitorIndex = 2;
    c.offsetX = -120;
    c.theme = "albumTint";
    c.uiSounds = true;
    c.idleClock = false;
    c.clock24h = false;
    c.focusWorkMin = 50;
    c.focusBreakMin = 10;
    c.focusLongMin = 25;
    c.notifPreview = 2;
    c.mediaStaleMin = 30;
    c.notifListen = false;
    c.searchFolders = {"/home/user/Docs \"A\"\\B", "/tmp/line\nbreak"};
    c.webPrefixes = {"rs=https://docs.rs/{q}"};
    c.launcherRecent = {"firefox", "kitty"};
    c.launcherPins = {"code", "obsidian"};
    c.notifRules = {"Slack=mute"};
    c.updateCheck = false;
    c.lastUpdateDay = 20123;
    c.updateSeen = "v1.3.0";
    c.trayIcon = false;
    CHECK(c.Save(cfgPath));

    // Atomic save leaves no temporary files behind.
    int fileCount = 0;
    for (const auto& e : fs::directory_iterator(tmp.path / "nested")) {
        (void)e;
        ++fileCount;
    }
    CHECK(fileCount == 1);

    Config loaded;
    CHECK(loaded.Load(cfgPath));
    CHECK(!loaded.expandOnHover);
    CHECK(loaded.hoverDelayMs == 420);
    CHECK(!loaded.browserClickThrough);
    CHECK(!loaded.gameDormantMode);
    CHECK(std::find(loaded.browserExes.begin(), loaded.browserExes.end(), "zen-custom") != loaded.browserExes.end());
    CHECK(loaded.mediaExes.size() == 1 && loaded.mediaExes[0] == "mpv");
    CHECK(loaded.gameExes.size() == 1 && loaded.gameExes[0] == "steamgame");
    CHECK(loaded.slides[0].id == "controls" && loaded.slides[1].id == "music" && !loaded.slides[1].enabled);
    CHECK(loaded.EnabledSlides().size() == 3);
    CHECK(loaded.showLyricsOnMinimizedDock);
    CHECK(loaded.autoCleanAfterDrops == 5);
    CHECK(loaded.showTimerOnMinimizedDock);
    CHECK(loaded.launcherHotkey == "Super+Space");
    CHECK(loaded.micMuteHotkey == "Ctrl+Shift+M");
    CHECK(loaded.hideHotkey == "Ctrl+Alt+H");
    CHECK(loaded.lyricsHotkey == "Ctrl+Alt+Y");
    CHECK(loaded.clipboardHotkey == "Ctrl+Shift+V");
    CHECK(loaded.clipExcludeExes.size() == 1 && loaded.clipExcludeExes[0] == "keepassxc");
    CHECK(loaded.monitorIndex == 2);
    CHECK(loaded.offsetX == -120);
    CHECK(loaded.theme == "albumTint");
    CHECK(loaded.uiSounds);
    CHECK(!loaded.idleClock);
    CHECK(!loaded.clock24h);
    CHECK(loaded.focusWorkMin == 50 && loaded.focusBreakMin == 10 && loaded.focusLongMin == 25);
    CHECK(loaded.notifPreview == 2);
    CHECK(loaded.mediaStaleMin == 30);
    CHECK(!loaded.notifListen);
    CHECK(loaded.searchFolders.size() == 2 && loaded.searchFolders[0] == "/home/user/Docs \"A\"\\B");
    CHECK(loaded.searchFolders[1] == "/tmp/line\nbreak");
    CHECK(loaded.webPrefixes.size() == 1 && loaded.webPrefixes[0] == "rs=https://docs.rs/{q}");
    CHECK(loaded.launcherRecent.size() == 2 && loaded.launcherRecent[0] == "firefox");
    CHECK(loaded.launcherPins.size() == 2 && loaded.launcherPins[1] == "obsidian");
    CHECK(loaded.notifRules.size() == 1 && loaded.notifRules[0] == "slack=mute");
    CHECK(!loaded.updateCheck && loaded.lastUpdateDay == 20123 && loaded.updateSeen == "v1.3.0");
    CHECK(!loaded.trayIcon);

    // Malformed JSON fallback leaves object untouched.
    const std::string badPath = (tmp.path / "bad.json").string();
    WriteTextFile(badPath, "{ \"hoverDelayMs\": NaN }");
    Config intact;
    intact.hoverDelayMs = 333;
    CHECK(!intact.Load(badPath));
    CHECK(intact.hoverDelayMs == 333);

    WriteTextFile(badPath, "[1, 2, 3]");
    CHECK(!intact.Load(badPath));
    CHECK(intact.hoverDelayMs == 333);

    // Out-of-range clamping and slide migration (inject missing clipboard, drop launcher).
    const std::string migPath = (tmp.path / "mig.json").string();
    WriteTextFile(migPath,
                  "{\"hoverDelayMs\": 9999, \"slides\": [{\"id\":\"launcher\",\"enabled\":true},"
                  "{\"id\":\"music\",\"enabled\":true}]}");
    Config mig;
    CHECK(mig.Load(migPath));
    CHECK(mig.hoverDelayMs == 500);
    CHECK(mig.slides[0].id == "clipboard");
    CHECK(std::none_of(mig.slides.begin(), mig.slides.end(),
                       [](const SlideEntry& e) { return e.id == "launcher"; }));

    CHECK(Config::Path().find("mydock/config.json") != std::string::npos);
}

void TestTimerEngine() {
    TimerEngine t;
    auto snap = t.Snapshot();
    CHECK(snap.mode == TimerMode::Timer);
    CHECK(!snap.running && !snap.alertActive);
    CHECK(snap.displayMs == 10 * 60000LL);
    CHECK(snap.formatted == "10:00");
    CHECK(!t.HasActiveIndicator());

    // Microwave digit input: 1, 5, 0, 0 -> 15:00
    t.InputDigit(1);
    t.InputDigit(5);
    t.InputDigit(0);
    t.InputDigit(0);
    CHECK(t.IsEditing());
    CHECK(t.Snapshot().formatted == "15:00");
    t.BackspaceDigit();
    CHECK(t.IsEditing());
    CHECK(t.Snapshot().formatted == "1:50");
    t.InputDigit(0);
    CHECK(t.Snapshot().formatted == "15:00");
    t.CommitDigitInput();
    CHECK(!t.IsEditing());
    CHECK(t.Snapshot().displayMs == 15 * 60000LL);

    // Cancel digit input leaves previous value intact.
    t.InputDigit(9);
    CHECK(t.IsEditing());
    t.CancelDigitInput();
    CHECK(!t.IsEditing());
    CHECK(t.Snapshot().displayMs == 15 * 60000LL);

    // StartDurationMs switches to Timer, clamps range, and starts immediately.
    t.SetMode(TimerMode::Stopwatch);
    t.StartDurationMs(500);  // clamped to 1000ms
    CHECK(t.Snapshot().mode == TimerMode::Timer);
    CHECK(t.Snapshot().running);
    CHECK(t.Snapshot().displayMs == 1000LL);
    t.StartDurationMs(99LL * 3600LL * 1000LL);  // clamped to 24h
    CHECK(t.Snapshot().displayMs == 24LL * 3600LL * 1000LL);
    t.StartDurationMs(90000LL);
    CHECK(!t.Tick(30000LL));
    CHECK(t.Snapshot().displayMs == 60000LL);
    CHECK(t.Tick(60000LL));
    CHECK(t.Snapshot().alertActive);

    // Preset + AddMinute + countdown + alert + overtime + dismiss.
    t.SetPresetMinutes(1);
    t.AddMinute();
    CHECK(t.Snapshot().displayMs == 120000LL);
    t.ToggleRun();
    CHECK(t.HasActiveIndicator());
    CHECK(!t.Tick(60000LL));
    CHECK(std::fabs(t.Snapshot().progress - 0.5f) < 0.001f);
    CHECK(t.Tick(65000LL));  // triggers alert with 5s overtime
    snap = t.Snapshot();
    CHECK(snap.alertActive && !snap.running);
    CHECK(snap.overtimeMs == 5000LL);
    CHECK(snap.formatted == "+0:05");
    CHECK(!t.Tick(2000LL));
    CHECK(t.Snapshot().overtimeMs == 7000LL);
    t.DismissAlert();
    CHECK(!t.Snapshot().alertActive);
    CHECK(!t.HasActiveIndicator());
    CHECK(!t.IsFocusQuiet());

    // Stopwatch mode
    t.SetMode(TimerMode::Stopwatch);
    t.ToggleRun();
    CHECK(!t.Tick(65400LL));
    CHECK(!t.IsFocusQuiet());
    snap = t.Snapshot();
    CHECK(snap.displayMs == 65400LL);
    CHECK(snap.formatted == "01:05.4");
    t.Reset();
    CHECK(t.Snapshot().displayMs == 0);

    // Focus 4-round Pomodoro cycle
    t.ConfigureFocus(2, 1, 3);
    t.SetMode(TimerMode::Focus);
    CHECK(t.Snapshot().focusPhase == FocusPhase::Work);
    CHECK(t.Snapshot().focusRound == 1);
    CHECK(!t.IsFocusQuiet());
    t.ToggleRun();
    CHECK(t.IsFocusQuiet());
    for (int round = 1; round <= 3; ++round) {
        CHECK(t.Tick(2 * 60000LL));
        CHECK(t.Snapshot().focusPhase == FocusPhase::ShortBreak);
        CHECK(t.Snapshot().focusRound == round);
        CHECK(!t.IsFocusQuiet());
        CHECK(t.Tick(1 * 60000LL));
        CHECK(t.Snapshot().focusPhase == FocusPhase::Work);
        CHECK(t.Snapshot().focusRound == round + 1);
        CHECK(t.IsFocusQuiet());
    }
    // Round 4 work -> Long break -> Session complete
    CHECK(t.Tick(2 * 60000LL));
    CHECK(t.Snapshot().focusPhase == FocusPhase::LongBreak);
    CHECK(t.Snapshot().focusRound == 4);
    CHECK(!t.IsFocusQuiet());
    CHECK(t.Tick(3 * 60000LL));
    snap = t.Snapshot();
    CHECK(!snap.running);
    CHECK(!t.IsFocusQuiet());
    CHECK(snap.focusPhase == FocusPhase::Work && snap.focusRound == 1);
    CHECK(snap.statusLabel == "Session complete");

    // Returning to Timer restores saved 2 min value.
    t.SetMode(TimerMode::Timer);
    CHECK(t.Snapshot().totalMs == 120000LL);
}

void TestFileShelf() {
    TempDirGuard tmp("shelf");
    const fs::path f1 = tmp.path / "hello.txt";
    const fs::path subFile = tmp.path / "folder" / "nested.txt";
    const std::string payload1 = "hello linux mydock shelf";
    const std::string payload2 = "nested file content inside zip";
    WriteTextFile(f1, payload1);
    WriteTextFile(subFile, payload2);

    FileShelf shelf;
    shelf.SetDropLimit(2);
    CHECK(shelf.AddFile(f1.string()));
    CHECK(!shelf.AddFile(f1.string()));  // duplicate ignored
    CHECK(shelf.AddFile((tmp.path / "folder").string()));
    CHECK(shelf.Items().size() == 2);
    const uint32_t id1 = shelf.Items()[0].id;
    const uint32_t id2 = shelf.Items()[1].id;
    CHECK(shelf.Items()[0].sizeBytes == payload1.size());
    CHECK(!shelf.Items()[0].isDir && !shelf.Items()[0].isZip);
    CHECK(shelf.Items()[1].isDir);

    // Selection toggle
    shelf.ToggleSelect(id1);
    CHECK(shelf.Selected().count(id1) == 1);
    shelf.ToggleSelect(id1);
    CHECK(shelf.Selected().empty());

    // Real ZIP creation + miniz reader verification
    const std::string zipPath = shelf.CreateZip("Bundle:Test");
    CHECK(!zipPath.empty());
    CHECK(fs::exists(zipPath));
    CHECK(shelf.Items().size() == 3);
    const ShelfItem& zipItem = shelf.Items().back();
    CHECK(zipItem.isZip && zipItem.isTemp);
    const uint32_t zipId = zipItem.id;

    mz_zip_archive reader{};
    CHECK(mz_zip_reader_init_file(&reader, zipPath.c_str(), 0) == MZ_TRUE);
    const mz_uint count = mz_zip_reader_get_num_files(&reader);
    CHECK(count == 2);

    bool foundHello = false;
    bool foundNested = false;
    for (mz_uint i = 0; i < count; ++i) {
        mz_zip_archive_file_stat st{};
        CHECK(mz_zip_reader_file_stat(&reader, i, &st) == MZ_TRUE);
        std::string extracted(static_cast<size_t>(st.m_uncomp_size), '\0');
        CHECK(mz_zip_reader_extract_to_mem(&reader, i, extracted.data(), extracted.size(), 0) == MZ_TRUE);
        const std::string name(st.m_filename);
        if (name == "hello.txt") {
            CHECK(extracted == payload1);
            foundHello = true;
        } else if (name == "folder/nested.txt") {
            CHECK(extracted == payload2);
            foundNested = true;
        }
    }
    mz_zip_reader_end(&reader);
    CHECK(foundHello && foundNested);

    // Selective zip: CreateZip("", {id1}) zips only id1 and generates default Archive_... name.
    const std::string selZipPath = shelf.CreateZip("", {id1});
    CHECK(!selZipPath.empty());
    CHECK(fs::exists(selZipPath));
    CHECK(fs::path(selZipPath).filename().string().rfind("Archive_", 0) == 0);
    mz_zip_archive selReader{};
    CHECK(mz_zip_reader_init_file(&selReader, selZipPath.c_str(), 0) == MZ_TRUE);
    CHECK(mz_zip_reader_get_num_files(&selReader) == 1);
    mz_zip_archive_file_stat selStat{};
    CHECK(mz_zip_reader_file_stat(&selReader, 0, &selStat) == MZ_TRUE);
    CHECK(std::string(selStat.m_filename) == "hello.txt");
    mz_zip_reader_end(&selReader);
    shelf.Remove(shelf.Items().back().id);
    CHECK(!fs::exists(selZipPath));

    // RenameZip
    CHECK(shelf.RenameZip(zipId, "Renamed Archive"));
    const std::string renamedPath = shelf.Items().back().path;
    CHECK(renamedPath != zipPath);
    CHECK(fs::exists(renamedPath));
    CHECK(shelf.Items().back().name == "Renamed Archive.zip");

    // Multi-drop tracking removes item once dropsLeft reaches 0.
    shelf.RecordDropSuccess({id1});
    CHECK(shelf.Items().size() == 3);
    CHECK(shelf.Items()[0].dropsLeft == 1);
    shelf.RecordDropSuccess({id1});
    CHECK(shelf.Items().size() == 2);

    // Drop limit 0 disables auto-removal.
    shelf.SetDropLimit(0);
    shelf.RecordDropSuccess({id2});
    CHECK(shelf.Items().size() == 2);

    // Clipboard tests: exclusions, pause, dedup, pinning, limits.
    CHECK(!shelf.AddClipText("secret", "KeePassXC", {"keepassxc"}));
    CHECK(!shelf.AddClipText("secret2", "keepassxc.exe", {"keepassxc"}));
    CHECK(!shelf.AddClipText(""));
    CHECK(!shelf.AddClipText(std::string(FileShelf::kClipMaxChars + 1, 'x')));

    shelf.SetClipPaused(true);
    CHECK(shelf.ClipPaused());
    CHECK(!shelf.AddClipText("ignored"));
    shelf.SetClipPaused(false);

    CHECK(shelf.AddClipText("first", "firefox"));
    CHECK(shelf.AddClipText("second", "kitty"));
    CHECK(shelf.Clips().size() == 2);
    CHECK(shelf.Clips()[0].text == "second");

    // Duplicate moves to front.
    CHECK(shelf.AddClipText("first", "firefox"));
    CHECK(shelf.Clips().size() == 2);
    CHECK(shelf.Clips()[0].text == "first");

    // Pinning keeps entry above unpinned and survives ClearClips().
    const uint32_t secondId = shelf.Clips()[1].id;
    shelf.TogglePin(secondId);
    CHECK(shelf.Clips()[0].text == "second" && shelf.Clips()[0].pinned);
    shelf.ClearClips();
    CHECK(shelf.Clips().size() == 1 && shelf.Clips()[0].text == "second");

    // Fill beyond 20 slots: pinned stays, oldest unpinned evicted.
    for (int i = 0; i < 25; ++i) {
        CHECK(shelf.AddClipText("item_" + std::to_string(i)));
    }
    CHECK(shelf.Clips().size() == FileShelf::kClipSlots);
    CHECK(shelf.Clips()[0].text == "second" && shelf.Clips()[0].pinned);

    // Pin limit (10 max).
    for (int i = 0; i < 12; ++i) {
        shelf.TogglePin(shelf.Clips().back().id);
    }
    size_t pinnedCount = 0;
    for (const auto& c : shelf.Clips()) {
        if (c.pinned) ++pinnedCount;
    }
    CHECK(pinnedCount == FileShelf::kClipMaxPinned);

    shelf.DeleteClip(shelf.Clips().front().id);
    CHECK(shelf.Clips().size() == FileShelf::kClipSlots - 1);

    // TempDir exists and ClearShelf removes temp zip file.
    CHECK(fs::is_directory(FileShelf::TempDir()));
    shelf.ClearShelf();
    CHECK(shelf.Items().empty());
    CHECK(!fs::exists(renamedPath));
}

void TestLauncherCore() {
    // Fuzzy scoring
    CHECK(FuzzyScore("Firefox", "firefox") == 1000);
    CHECK(FuzzyScore("Firefox Browser", "fire") > FuzzyScore("My Firefox", "fire"));
    CHECK(FuzzyScore("Visual Studio Code", "vsc") > 0);
    CHECK(FuzzyScore("Visual Studio Code", "code") > 0);
    CHECK(FuzzyScore("Chrome", "chorme") > 0);  // 1 typo on 6+ letters
    CHECK(FuzzyScore("Firefox", "zzzzzz") == 0);

    // Calculator and unit conversions
    std::string res;
    std::string pretty;
    CHECK(EvalCalcOrUnit("12 * 8", res, pretty) && res == "96");
    CHECK(EvalCalcOrUnit("(3 + 4)^2", res, pretty) && res == "49");
    CHECK(EvalCalcOrUnit("10 \xC3\x97 5 \xC3\xB7 2", res, pretty) && res == "25");
    CHECK(EvalCalcOrUnit("15% of 200", res, pretty) && res == "30");
    CHECK(!EvalCalcOrUnit("10 / 0", res, pretty));
    CHECK(!EvalCalcOrUnit("42", res, pretty));

    CHECK(EvalCalcOrUnit("5km in miles", res, pretty) && std::fabs(std::stod(res) - 3.10686) < 0.001);
    CHECK(EvalCalcOrUnit("0c in f", res, pretty) && res == "32");
    CHECK(EvalCalcOrUnit("100\xC2\xB0" "c to k", res, pretty) && std::fabs(std::stod(res) - 373.15) < 0.01);
    CHECK(EvalCalcOrUnit("1024b in kb", res, pretty) && res == "1");
    CHECK(!EvalCalcOrUnit("5kg in miles", res, pretty));

    // Exec field-code stripping
    CHECK(LauncherCore::StripExecFieldCodes("/usr/bin/app %U --flag %f %%") == "/usr/bin/app --flag %");
    CHECK(LauncherCore::StripExecFieldCodes("firefox %u") == "firefox");

    // .desktop scanning
    TempDirGuard tmp("apps");
    WriteTextFile(tmp.path / "mydock-test-app.desktop",
                  "[Desktop Entry]\n"
                  "Type=Application\n"
                  "Name=MyDock Test Editor\n"
                  "Exec=/usr/bin/mydock-editor %F\n"
                  "Icon=accessories-text-editor\n"
                  "Keywords=code;notes;\n"
                  "Terminal=true\n"
                  "[Desktop Action NewWindow]\n"
                  "Name=Should Ignore Action Name\n"
                  "Exec=/usr/bin/wrong\n");
    WriteTextFile(tmp.path / "hidden-app.desktop",
                  "[Desktop Entry]\n"
                  "Type=Application\n"
                  "Name=ShouldStayHidden\n"
                  "Exec=/usr/bin/hidden\n"
                  "NoDisplay=true\n");

    LauncherCore launcher;
    launcher.ScanDesktopEntries({tmp.path.string()});
    launcher.SetWebPrefixes({"rs=https://docs.rs/{q}"});

    auto appHits = launcher.Search("MyDock Test Editor");
    CHECK(!appHits.empty());
    CHECK(appHits[0].kind == LKind::App);
    CHECK(appHits[0].title == "MyDock Test Editor");
    CHECK(appHits[0].target == "/usr/bin/mydock-editor");
    CHECK(appHits[0].terminal);

    auto hiddenHits = launcher.Search("ShouldStayHidden");
    CHECK(std::none_of(hiddenHits.begin(), hiddenHits.end(),
                       [](const LItem& it) { return it.title == "ShouldStayHidden"; }));

    auto webHits = launcher.Search("rs tokio");
    CHECK(!webHits.empty() && webHits[0].kind == LKind::Web);
    CHECK(webHits[0].target == "https://docs.rs/tokio");

    auto timerHits = launcher.Search("timer 1h30");
    CHECK(!timerHits.empty() && timerHits[0].kind == LKind::Command && timerHits[0].cmd == kCmdTimer);
    CHECK(std::fabs(timerHits[0].num - 5400000.0) < 1.0);

    auto calcHits = launcher.Search("6*7");
    CHECK(!calcHits.empty() && calcHits[0].kind == LKind::Calc && calcHits[0].title == "42");

    auto defaults = launcher.DefaultItems({"/usr/bin/mydock-editor"}, {});
    CHECK(!defaults.empty() && defaults[0].title == "MyDock Test Editor");
    CHECK(defaults.size() >= 5);  // pinned/recent + 4 power items
    CHECK(launcher.Search("a", {}, {}, 3).size() <= 3);

    // File indexing and search
    TempDirGuard ftmp("files");
    WriteTextFile(ftmp.path / "quarterly_report.pdf", "pdf");
    WriteTextFile(ftmp.path / "quarterly_report.tmp", "tmp");
    WriteTextFile(ftmp.path / "node_modules" / "quarterly_report.js", "skip");
    WriteTextFile(ftmp.path / ".hidden_report.txt", "skip");
    WriteTextFile(ftmp.path / "deep" / "a" / "b" / "nested_note.md", "md");
    WriteTextFile(ftmp.path / "vanishing_doc.txt", "gone");

    launcher.ScanFiles({ftmp.path.string()}, 100, 1);
    CHECK(launcher.IndexedFileCount() == 5);  // pdf, tmp, vanishing_doc, deep, deep/a (nested_note deeper than maxDepth=1)

    auto reportHits = launcher.Search("quarterly_report");
    CHECK(reportHits.size() >= 2);
    CHECK(reportHits[0].kind == LKind::File && reportHits[0].title == "quarterly_report.pdf");
    CHECK(reportHits[1].kind == LKind::File && reportHits[1].title == "quarterly_report.tmp");
    CHECK(std::none_of(reportHits.begin(), reportHits.end(),
                       [](const LItem& it) { return it.title == "quarterly_report.js"; }));
    CHECK(std::none_of(launcher.Search("hidden_report").begin(),
                       launcher.Search("hidden_report").end(),
                       [](const LItem& it) { return it.title == ".hidden_report.txt"; }));

    // Deleted file is dropped from Search results without rescanning.
    std::error_code rmEc;
    fs::remove(ftmp.path / "vanishing_doc.txt", rmEc);
    auto goneHits = launcher.Search("vanishing_doc");
    CHECK(std::none_of(goneHits.begin(), goneHits.end(),
                       [](const LItem& it) { return it.kind == LKind::File; }));

    // Full depth finds nested_note.md.
    launcher.ScanFiles({ftmp.path.string()}, 100, 6);
    auto nestedHits = launcher.Search("nested_note");
    CHECK(!nestedHits.empty() && nestedHits[0].kind == LKind::File &&
          nestedHits[0].title == "nested_note.md");

    // Duplicate root with trailing slash is deduplicated.
    const size_t uniqueCount = launcher.IndexedFileCount();
    launcher.ScanFiles({ftmp.path.string(), ftmp.path.string() + "/"}, 100, 6);
    CHECK(launcher.IndexedFileCount() == uniqueCount);

    // Word-boundary match ("quarterly_report.pdf") outranks mid-word match ("misreported.pdf").
    WriteTextFile(ftmp.path / "misreported.pdf", "pdf");
    launcher.ScanFiles({ftmp.path.string()}, 100, 6);
    auto sepHits = launcher.Search("report");
    CHECK(sepHits.size() >= 2 && sepHits[0].kind == LKind::File &&
          sepHits[0].title == "quarterly_report.pdf");

    // Pre-cancelled scan preserves previous index.
    const size_t beforeCancel = launcher.IndexedFileCount();
    std::atomic<bool> cancelFlag{true};
    launcher.ScanFiles({ftmp.path.string()}, 100, 6, &cancelFlag);
    CHECK(launcher.IndexedFileCount() == beforeCancel);

    // DefaultSearchFolders returns only existing directories.
    for (const auto& dir : LauncherCore::DefaultSearchFolders()) {
        CHECK(fs::is_directory(dir));
    }
}

void TestLyricsParser() {
    const std::string lrc =
        "[ar:Artist Name]\n"
        "[ti:Song Title]\n"
        "[00:12.50]First line\r\n"
        "[00:25.00][01:05.250]Chorus line\n"
        "[00:30.00]   \n"
        "[00:05.5]Intro line\n";
    const auto lines = ParseLrc(lrc);
    CHECK(lines.size() == 4);
    CHECK(lines[0].timeMs == 5500 && lines[0].text == "Intro line");
    CHECK(lines[1].timeMs == 12500 && lines[1].text == "First line");
    CHECK(lines[2].timeMs == 25000 && lines[2].text == "Chorus line");
    CHECK(lines[3].timeMs == 65250 && lines[3].text == "Chorus line");

    CHECK(ActiveLyricIndex(lines, 0) == -1);
    CHECK(ActiveLyricIndex(lines, 5500) == 0);
    CHECK(ActiveLyricIndex(lines, 24999) == 1);
    CHECK(ActiveLyricIndex(lines, 25000) == 2);
    CHECK(ActiveLyricIndex(lines, 999999) == 3);
    CHECK(ActiveLyricIndex({}, 1000) == -1);

    // Overflowing / malformed timestamps are rejected without UB.
    const auto badTs = ParseLrc(
        "[999999999999999999999:00]bad\n"
        "[00:99999999999999999999]bad\n"
        "[01:02.]bad\n"
        "[00:05.00]ok\n");
    CHECK(badTs.size() == 1 && badTs[0].timeMs == 5000 && badTs[0].text == "ok");

    CHECK(UrlEncode("hello world&a=b") == "hello%20world%26a%3Db");
    CHECK(BuildLrclibGetUrl("Daft Punk", "One More Time", 320) ==
          "https://lrclib.net/api/get?artist_name=Daft%20Punk&track_name=One%20More%20Time&duration=320");
    CHECK(BuildLrclibGetUrl("A", "B", 0) ==
          "https://lrclib.net/api/get?artist_name=A&track_name=B");
    CHECK(BuildLrclibSearchUrl("Radiohead Creep") ==
          "https://lrclib.net/api/search?q=Radiohead%20Creep");

    // Track title cleaning
    CHECK(CleanTrackTitle("Song (Official Video) [HD]") == "Song");
    CHECK(CleanTrackTitle("Track - Live | Topic") == "Track - Live");
    CHECK(CleanTrackTitle("Plain") == "Plain");
    CHECK(CleanTrackTitle("(Leading)") == "(Leading)");

    // LRCLIB JSON selection
    std::string picked;
    bool isSynced = false;
    const std::string getObj =
        R"({"id":1,"duration":200,"syncedLyrics":"[00:01.00]Hello \"world\"\n[00:02.00]Caf\u00E9 \uD83C\uDFB5","plainLyrics":"fallback"})";
    CHECK(PickBestLrclibResult(getObj, 201, picked, isSynced));
    CHECK(isSynced);
    CHECK(picked.find("Hello \"world\"\n") != std::string::npos);
    CHECK(picked.find("Caf\xC3\xA9 \xF0\x9F\x8E\xB5") != std::string::npos);

    // Array response picks closest synced duration within 8s.
    const std::string searchArr =
        R"([{"id":1,"duration":240,"syncedLyrics":"[00:01.00]Far"},
            {"id":2,"duration":184,"syncedLyrics":"[00:01.00]Good"},
            {"id":3,"duration":181,"syncedLyrics":"[00:01.00]Closest"}])";
    CHECK(PickBestLrclibResult(searchArr, 180, picked, isSynced));
    CHECK(isSynced && picked == "[00:01.00]Closest");

    // Rejects synced lyrics whose duration differs by > 8s when no plainLyrics exist.
    const std::string badDur =
        R"([{"id":1,"duration":300,"syncedLyrics":"[00:01.00]Wrong","plainLyrics":null}])";
    CHECK(!PickBestLrclibResult(badDur, 180, picked, isSynced));

    // Falls back to plainLyrics when no valid synced lyrics exist.
    const std::string plainOnly =
        R"([{"id":1,"duration":300,"syncedLyrics":"[00:01.00]Wrong","plainLyrics":"Line A\nLine B"}])";
    CHECK(PickBestLrclibResult(plainOnly, 180, picked, isSynced));
    CHECK(!isSynced && picked == "Line A\nLine B");
}

struct EnvGuard {
    std::string key;
    std::string oldVal;
    bool hadOld = false;
    EnvGuard(const char* k, const std::string& val) : key(k) {
        if (const char* cur = std::getenv(k)) {
            hadOld = true;
            oldVal = cur;
        }
        ::setenv(k, val.c_str(), 1);
    }
    ~EnvGuard() {
        if (hadOld) ::setenv(key.c_str(), oldVal.c_str(), 1);
        else ::unsetenv(key.c_str());
    }
};

void TestIpcServer() {
    const fs::path ipcDir = fs::path("/tmp") / ("md_ipc_" + std::to_string(::getpid()));
    std::error_code ec;
    fs::remove_all(ipcDir, ec);
    fs::create_directories(ipcDir, ec);

    {
        EnvGuard env("XDG_RUNTIME_DIR", ipcDir.string());
        IpcServer server1;
        CHECK(server1.Start());
        CHECK(server1.IsRunning());

        // Second instance must fail to acquire flock.
        IpcServer server2;
        CHECK(!server2.Start());
        CHECK(!server2.IsRunning());

        // Client sends "ping" from another thread while server polls.
        std::atomic<bool> done{false};
        bool sentOk = false;
        std::string reply;
        std::thread client([&] {
            sentOk = IpcClientSend("ping", &reply, 1000);
            done.store(true);
        });

        int polls = 0;
        while (!done.load() && polls < 100) {
            server1.Poll([](const std::string& cmd) {
                return (cmd == "ping") ? std::string("pong") : std::string("unknown");
            });
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            ++polls;
        }
        client.join();
        CHECK(sentOk);
        CHECK(reply == "pong");

        // Stop releases flock and socket so restart succeeds.
        server1.Stop();
        CHECK(!server1.IsRunning());
        CHECK(server2.Start());
        server2.Stop();
    }

    fs::remove_all(ipcDir, ec);
}

void TestSysInfo() {
    SysInfo sys;
    const int cpu1 = sys.CpuPercent();
    const int cpu2 = sys.CpuPercent();
    CHECK(cpu1 == 0);
    CHECK(cpu2 >= 0 && cpu2 <= 100);

    const int ram = sys.RamPercent();
    CHECK(ram >= 0 && ram <= 100);

    const BatteryInfo bat = sys.BatteryStatus();
    CHECK(bat.pct >= 0 && bat.pct <= 100);

    const int br = sys.BrightnessPercent();
    CHECK(br == -1 || (br >= 0 && br <= 100));

    CHECK(!sys.RunPowerCommand(kCmdNone));
}

}  // namespace

int main() {
    TestVersion();
    TestSpring();
    TestConfig();
    TestTimerEngine();
    TestFileShelf();
    TestLauncherCore();
    TestLyricsParser();
    TestIpcServer();
    TestSysInfo();

    std::cout << "mydock_linux_tests: " << gPassed << " passed, " << gFailed << " failed\n";
    return (gFailed == 0) ? 0 : 1;
}
