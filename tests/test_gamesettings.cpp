#include <filesystem>
#include <fstream>

#include "check.h"
#include "core/GameSettings.h"

using namespace eqb;
using namespace eqb::gamesettings;

namespace {
void write(const std::filesystem::path& p, const std::string& text) {
    std::filesystem::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}
}  // namespace

TEST(game_settings_know_their_files) {
    Entry e;
    CHECK(classify("eqclient.ini", e) && e.group == Group::Options);
    CHECK(classify("UI_Brannock_freeport_LO1.ini", e) && e.group == Group::Character);
    CHECK_EQ(e.character, "Brannock");
    CHECK_EQ(e.server, "freeport");
    CHECK(classify("Brannock_freeport.ini", e) && e.character == "Brannock");
    CHECK(classify("userdata/LF_Brannock_freeport.ini", e) && e.group == Group::Character);
    CHECK(classify("userdata/AddressBook.txt", e) && e.group == Group::Contacts);
    CHECK(classify("eqlsPlayerData.ini", e) && e.group == Group::Login);
    CHECK(classify("uifiles/mySkin/EQUI_Inventory.xml", e) && e.group == Group::Skin && e.skin == "mySkin");
    // The game's own files, and anything that would land outside the game folder.
    for (const char* no : {"defaults.ini", "eqlsClient.ini", "LaunchPad-user.ini", "_characters.ini", "ves_characters.ini",
                           "Logs/eqlog_Brannock_freeport.txt", "uifiles/default/EQUI.xml", "maps/qeynos.txt",
                           "../eqclient.ini", "userdata/../../x.ini", "/etc/eqclient.ini", "C:/eqclient.ini",
                           "uifiles\\mine\\x.xml", "./eqclient.ini", "uifiles/mine"})
        CHECK(!classify(no, e));
}

TEST(game_settings_rename_for_another_character) {
    Entry e;
    CHECK(classify("UI_Brannock_freeport_LO1.ini", e));
    CHECK_EQ(renamedFor(e, "Tolvanar", "oasis"), "UI_Tolvanar_oasis_LO1.ini");
    CHECK(classify("userdata/LF_Brannock_freeport.ini", e));
    CHECK_EQ(renamedFor(e, "Tolvanar", "oasis"), "userdata/LF_Tolvanar_oasis.ini");
}

TEST(game_settings_keep_this_computers_screen) {
    const std::string theirs =
        "[Defaults]\r\nSound=1\r\nMaxFPS=60\r\nUIScale=1.000000\r\nChatFontSize=4\r\n"
        "[VideoMode]\r\nWidth=1920\r\nHeight=1080\r\n[Options]\r\nTextureQuality=0\r\n";
    const std::string mine = "[Defaults]\nMaxFPS=144\nUIScale=1.500000\nSound=0\n[VideoMode]\nWidth=3840\nHeight=2160\nFullscreen=1\n";
    const std::string out = keepLocalDisplay(theirs, mine);
    CHECK_EQ(out,
             "[Defaults]\r\nSound=1\r\nMaxFPS=144\r\nUIScale=1.500000\r\nChatFontSize=4\r\n"
             "[VideoMode]\r\nWidth=3840\r\nHeight=2160\r\nFullscreen=1\r\n[Options]\r\nTextureQuality=0\r\n");
    // Nothing of this computer's to keep: theirs as it was.
    CHECK_EQ(keepLocalDisplay(theirs, ""), theirs);
}

TEST(game_settings_zip_round_trip) {
    const auto dir = std::filesystem::temp_directory_path() / "eqb_test_gamesettings";
    std::filesystem::remove_all(dir);
    const auto game = dir / "EverQuest Legends";
    write(game / "eqgame.exe", "MZ");
    write(game / "eqclient.ini", "[Defaults]\r\nSound=1\r\n");
    write(game / "UI_Brannock_freeport_LO1.ini", "[Main]\r\nXPos=10\r\n");
    write(game / "defaults.ini", "game's own");
    write(game / "userdata" / "IgnoreList.txt", "Spammer\r\n");
    write(game / "uifiles" / "default" / "EQUI.xml", "<stock/>");
    write(game / "uifiles" / "Slim" / "EQUI.xml", "<mine/>");
    write(game / "Logs" / "eqlog_Brannock_freeport.txt", "[Sat Dec 05 02:05:42 2026] Welcome!\r\n");

    CHECK_EQ(gameDirFromLog((game / "Logs" / "eqlog_Brannock_freeport.txt").string()), game.string());
    const auto found = find(game.string());
    std::vector<std::string> paths;
    for (const auto& e : found) paths.push_back(e.path);
    CHECK_EQ(paths.size(), size_t(4));
    CHECK(paths == (std::vector<std::string>{"UI_Brannock_freeport_LO1.ini", "eqclient.ini", "uifiles/Slim/EQUI.xml",
                                              "userdata/IgnoreList.txt"}));

    std::vector<ZipFile> files;
    for (const auto& e : found) {
        std::ifstream in(game / e.path, std::ios::binary);
        files.push_back({e.path, std::string(std::istreambuf_iterator<char>(in), {})});
    }
    std::string err;
    const auto zip = (dir / "backup.zip").string();
    CHECK(writeZip(zip, files, 1796450000, err));
    std::vector<ZipFile> back;
    CHECK(readZip(zip, back, err));
    CHECK_EQ(back.size(), files.size());
    for (size_t i = 0; i < back.size() && i < files.size(); ++i) {
        CHECK_EQ(back[i].name, files[i].name);
        CHECK_EQ(back[i].data, files[i].data);
    }
    // Damaged: one byte of a file changed.
    {
        std::fstream f(zip, std::ios::binary | std::ios::in | std::ios::out);
        f.seekp(30 + static_cast<std::streamoff>(files[0].name.size()));
        f.put('#');
    }
    CHECK(!readZip(zip, back, err));
    CHECK(err.find("damaged") != std::string::npos);
    write(dir / "not.zip", "hello");
    CHECK(!readZip((dir / "not.zip").string(), back, err));
    std::filesystem::remove_all(dir);
}

TEST(game_settings_crc_matches_zip) {
    CHECK_EQ(crc32("123456789"), 0xCBF43926u);  // the standard check value
}

TEST(game_settings_keep_local_keys_missing_from_the_backup) {
    const std::string mine = "[Defaults]\nMaxFPS=144\nUIScale=1.5\nSound=0\n[Options]\nTextureQuality=2\n";
    const std::string backup = "[defaults]\r\nSound=1\r\n[Chat]\r\nSize=4\r\n";
    const std::string restored = keepLocalDisplay(backup, mine);
    CHECK_EQ(restored, "[defaults]\r\nSound=1\r\nMaxFPS=144\r\nUIScale=1.5\r\n[Chat]\r\nSize=4\r\n"
                       "[Options]\r\nTextureQuality=2\r\n");
    CHECK_EQ(keepLocalDisplay(restored, mine), restored);
}
