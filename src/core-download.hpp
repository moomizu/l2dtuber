// Downloads Live2D Cubism Core from Live2D's official site (after the user agrees to
// Live2D's licences in the source settings) and puts it where core-loader looks.
#pragma once

#include <string>

enum class CoreDownloadState { Idle, Working, Done, Failed };

// Starts the download on a background thread (does nothing if one is already running).
void core_download_start();
CoreDownloadState core_download_state();
std::string core_download_status(); // plain-English progress / result
void core_download_shutdown();      // waits for the worker (module unload)

// Exposed for tests
std::string sha256_file_hex(const std::string &path);
