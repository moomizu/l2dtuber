// Takes a snapshot of the current model's customisation from a running VTube Studio.
#pragma once

#include "vts-config.hpp"

#include <string>

struct VtsSnapshotResult {
	bool ok = false;
	std::string message;  // plain-English result / error for the status line
	std::string newToken; // set if VTS gave us a (new) token to remember
	std::string vtsModelFile; // model3.json file name VTS has loaded
	VtsSnapshot snapshot;
};

// Blocking (run it on a worker thread). `token` may be empty the first time: VTS will
// then pop up an "allow plugin?" box, and we wait up to `allowWaitMs` for the click.
VtsSnapshotResult vts_take_snapshot(int port, const std::string &token, int allowWaitMs = 60000);
