#pragma once
// The game's own settings - options, each character's hot buttons and window layout, the login
// screen, the address book, custom UI skins - backed up into one zip and restored on this computer
// or another. The zip mirrors the game folder (eqclient.ini, UI_Name_server.ini, userdata/...,
// uifiles/<skin>/...), so it can also be unpacked into the folder by hand.

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace eqb::gamesettings {

enum class Group {
    Options,    // eqclient.ini: the game's options window
    Character,  // Name_server*.ini, UI_Name_server*.ini, userdata/LF_Name_server.ini
    Login,      // eqlsPlayerData.ini, eqlsUIConfig.ini: last server, login-screen chat colours
    Contacts,   // userdata/AddressBook.txt, userdata/IgnoreList.txt
    Skin,       // uifiles/<skin>/...: a UI skin that isn't one of the game's own
};

struct Entry {
    std::string path;  // relative to the game folder, '/' between folders
    Group group = Group::Options;
    std::string character, server;  // Group::Character
    std::string skin;                // Group::Skin
};

// Whether `rel` (a path relative to the game folder, as a zip names it) is a settings file this
// carries, and what it is. Anything else - the game's own files, logs, odd or unsafe paths
// ("../x", "C:/x", "/x") - is false: a restore writes nothing it wouldn't have backed up.
bool classify(const std::string& rel, Entry& out);

// Every settings file in `gameDir`, sorted by path.
std::vector<Entry> find(const std::string& gameDir);

// The game folder a log lives in (".../EverQuest Legends/Logs/eqlog_X_y.txt" -> ".../EverQuest
// Legends"), or "" when the folder above Logs doesn't look like one.
std::string gameDirFromLog(const std::string& logPath);
bool looksLikeGameDir(const std::string& dir);

// `rel` for another character: UI_Old_server_LO1.ini -> UI_New_other_LO1.ini.
std::string renamedFor(const Entry& e, const std::string& character, const std::string& server);

// eqclient.ini from another computer, keeping this one's screen and graphics settings: the
// [VideoMode] section (resolution, full screen), window placement, graphics quality, frame caps
// and UI scale come from `current`; everything else from `incoming`. Line endings follow `incoming`.
std::string keepLocalDisplay(const std::string& incoming, const std::string& current);

// A plain zip (stored, not compressed: settings are small) - no library needed to write or read it.
struct ZipFile {
    std::string name;
    std::string data;
};
bool writeZip(const std::string& path, const std::vector<ZipFile>& files, int64_t when, std::string& err);
// Reads stored entries; one compressed by another program is an error naming it.
bool readZip(const std::string& path, std::vector<ZipFile>& files, std::string& err);

uint32_t crc32(std::string_view data);

}  // namespace eqb::gamesettings
