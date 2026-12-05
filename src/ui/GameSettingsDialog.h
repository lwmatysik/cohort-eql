#pragma once
// File > Back Up Game Settings / Restore Game Settings: the game's own settings (options, each
// character's hot buttons and window layout, the login screen, the address book, custom UI skins)
// into one zip, and back - on this computer or another one, as the same character or another.

#include <string>

class QWidget;

namespace eqb {

// `logPath` is the log being read: the game folder is the one above its Logs folder (else the
// player is asked for it, once).
void backUpGameSettings(QWidget* parent, const std::string& logPath);
void restoreGameSettings(QWidget* parent, const std::string& logPath);

// eqgame.exe is running (under Wine/CrossOver too). It writes its settings when you camp, over
// anything restored meanwhile.
bool gameIsRunning();

}  // namespace eqb
