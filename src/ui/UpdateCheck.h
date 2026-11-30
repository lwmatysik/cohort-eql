#pragma once
#include <QList>
#include <QString>

#include <functional>

#include "ui/UpdateWire.h"

class QObject;
class QWidget;

namespace eqb::ui {

// Help > Check for Updates. Asks first, every time; only then makes one HTTPS request to GitHub's
// list of releases (certificate checked, no redirects followed, size capped), closes the connection,
// and shows what changed since this version with the download's SHA-256. It never downloads or
// installs anything: the release page opens in your browser for you to do that yourself.
void checkForUpdates(QWidget* parent);

// The request itself, with no asking: `done` gets the releases or an error ("cancelled" when the
// returned function cancelled it). The connection is closed and the network objects deleted as
// `done` is called (deleted on the next pass of the event loop).
std::function<void()> fetchReleases(QObject* owner, std::function<void(QList<update::Release>, QString)> done);

}  // namespace eqb::ui
