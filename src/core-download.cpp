#include "core-download.hpp"
#include "core-loader.hpp"
#include "util-files.hpp"
#include "plugin-support.h"

#include <obs-module.h>
#include <util/platform.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

// ===================== where Live2D's files come from =====================
// Official Cubism SDK for Native from Live2D's own website. Pinned to the release this
// plugin is built against, and checked by SHA-256 so a damaged download is never used.
static const char *SDK_URL = "https://cubism.live2d.com/sdk-native/bin/CubismSdkForNative-5-r.5.zip";
static const char *SDK_SHA256 = "7ff3a4bbc19c0a8728965aa522ab77eb11b252916453e68a8a78d3b71188bb12";
static const char *SDK_SIZE_TEXT = "27 MB";
#ifdef _WIN32
static const char *CORE_IN_ZIP = "CubismSdkForNative-5-r.5/Core/dll/windows/x86_64/Live2DCubismCore.dll";
#else
static const char *CORE_IN_ZIP = "CubismSdkForNative-5-r.5/Core/dll/linux/x86_64/libLive2DCubismCore.so";
#endif
// ==========================================================================

#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#endif

namespace {
std::mutex g_lock;
std::thread g_worker;
std::atomic<CoreDownloadState> g_state{CoreDownloadState::Idle};
std::string g_status;

void set_status(const std::string &s)
{
	std::lock_guard<std::mutex> g(g_lock);
	g_status = s;
}

// Lets the automated tests point at a local copy instead of Live2D's server.
std::string setting(const char *env, const char *fallback)
{
	const char *v = getenv(env);
	return v && *v ? v : fallback;
}

// ---- SHA-256 (small, self-contained) ----
struct Sha256 {
	uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
	uint8_t buf[64];
	size_t used = 0;
	uint64_t total = 0;
	static uint32_t ror(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
	void block(const uint8_t *p)
	{
		static const uint32_t k[64] = {
			0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
			0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
			0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
			0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
			0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
			0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
			0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
			0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
		uint32_t w[64];
		for (int i = 0; i < 16; i++)
			w[i] = (uint32_t)p[i * 4] << 24 | (uint32_t)p[i * 4 + 1] << 16 | (uint32_t)p[i * 4 + 2] << 8 | p[i * 4 + 3];
		for (int i = 16; i < 64; i++) {
			uint32_t s0 = ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ (w[i - 15] >> 3);
			uint32_t s1 = ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ (w[i - 2] >> 10);
			w[i] = w[i - 16] + s0 + w[i - 7] + s1;
		}
		uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
		for (int i = 0; i < 64; i++) {
			uint32_t t1 = hh + (ror(e, 6) ^ ror(e, 11) ^ ror(e, 25)) + ((e & f) ^ (~e & g)) + k[i] + w[i];
			uint32_t t2 = (ror(a, 2) ^ ror(a, 13) ^ ror(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
			hh = g;
			g = f;
			f = e;
			e = d + t1;
			d = c;
			c = b;
			b = a;
			a = t1 + t2;
		}
		h[0] += a;
		h[1] += b;
		h[2] += c;
		h[3] += d;
		h[4] += e;
		h[5] += f;
		h[6] += g;
		h[7] += hh;
	}
	void add(const uint8_t *p, size_t n)
	{
		total += n;
		while (n) {
			size_t take = std::min(n, 64 - used);
			memcpy(buf + used, p, take);
			used += take;
			p += take;
			n -= take;
			if (used == 64) {
				block(buf);
				used = 0;
			}
		}
	}
	std::string hex()
	{
		uint64_t bits = total * 8;
		uint8_t pad = 0x80;
		add(&pad, 1);
		uint8_t zero = 0;
		while (used != 56)
			add(&zero, 1);
		uint8_t len[8];
		for (int i = 0; i < 8; i++)
			len[i] = (uint8_t)(bits >> (56 - 8 * i));
		add(len, 8);
		char out[65];
		for (int i = 0; i < 8; i++)
			snprintf(out + i * 8, 9, "%08x", h[i]);
		return out;
	}
};

// ---- download ----
#ifdef _WIN32
std::wstring widen(const std::string &s)
{
	wchar_t *w = nullptr;
	os_utf8_to_wcs_ptr(s.c_str(), 0, &w);
	std::wstring out = w ? w : L"";
	bfree(w);
	return out;
}

bool http_download(const std::string &url, const std::string &dest, std::string &err)
{
	std::wstring wurl = widen(url);
	URL_COMPONENTS uc = {};
	uc.dwStructSize = sizeof(uc);
	wchar_t host[256], path[2048];
	uc.lpszHostName = host;
	uc.dwHostNameLength = 256;
	uc.lpszUrlPath = path;
	uc.dwUrlPathLength = 2048;
	if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc)) {
		err = "Bad download address.";
		return false;
	}
	HINTERNET s = WinHttpOpen(L"L2DTuber", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
				  WINHTTP_NO_PROXY_BYPASS, 0);
	HINTERNET c = s ? WinHttpConnect(s, host, uc.nPort, 0) : nullptr;
	HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
					     uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0)
			: nullptr;
	bool ok = r && WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
		  WinHttpReceiveResponse(r, nullptr);
	DWORD code = 0, size = sizeof(code);
	if (ok)
		WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
				    &code, &size, WINHTTP_NO_HEADER_INDEX);
	if (!ok || code != 200) {
		err = ok ? "Live2D's server answered with error " + std::to_string(code) + "."
			 : "Couldn't reach Live2D's website. Check your internet connection.";
		if (r)
			WinHttpCloseHandle(r);
		if (c)
			WinHttpCloseHandle(c);
		if (s)
			WinHttpCloseHandle(s);
		return false;
	}
	DWORD total = 0;
	size = sizeof(total);
	WinHttpQueryHeaders(r, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
			    &total, &size, WINHTTP_NO_HEADER_INDEX);
	FILE *f = os_fopen(dest.c_str(), "wb");
	if (!f) {
		err = "Couldn't save the download.";
		WinHttpCloseHandle(r);
		WinHttpCloseHandle(c);
		WinHttpCloseHandle(s);
		return false;
	}
	std::vector<char> buf(64 * 1024);
	uint64_t got = 0;
	int lastPct = -1;
	for (;;) {
		DWORD n = 0;
		if (!WinHttpReadData(r, buf.data(), (DWORD)buf.size(), &n)) {
			err = "The download was interrupted.";
			ok = false;
			break;
		}
		if (n == 0)
			break;
		fwrite(buf.data(), 1, n, f);
		got += n;
		if (total) {
			int pct = (int)(got * 100 / total);
			if (pct / 5 != lastPct / 5) {
				lastPct = pct;
				set_status("⏳ Downloading from Live2D… " + std::to_string(pct) + "%");
			}
		}
	}
	fclose(f);
	WinHttpCloseHandle(r);
	WinHttpCloseHandle(c);
	WinHttpCloseHandle(s);
	return ok;
}

bool run_hidden(const std::wstring &cmd)
{
	STARTUPINFOW si = {sizeof(si)};
	PROCESS_INFORMATION pi = {};
	std::wstring mutableCmd = cmd;
	if (!CreateProcessW(nullptr, &mutableCmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si,
			    &pi))
		return false;
	WaitForSingleObject(pi.hProcess, 120000);
	DWORD code = 1;
	GetExitCodeProcess(pi.hProcess, &code);
	CloseHandle(pi.hThread);
	CloseHandle(pi.hProcess);
	return code == 0;
}

bool extract(const std::string &zip, const std::string &dir)
{
	// Windows 10/11 include tar.exe, which can read zip files.
	std::wstring cmd = L"tar.exe -xf \"" + widen(zip) + L"\" -C \"" + widen(dir) + L"\" \"" + widen(CORE_IN_ZIP) + L"\"";
	if (run_hidden(cmd))
		return true;
	// Fallback: PowerShell
	std::wstring ps = L"powershell.exe -NoProfile -NonInteractive -Command \"Add-Type -A System.IO.Compression.FileSystem;"
			  L"$z=[IO.Compression.ZipFile]::OpenRead('" +
			  widen(zip) + L"');$e=$z.GetEntry('" + widen(CORE_IN_ZIP) +
			  L"');$d=Join-Path '" + widen(dir) + L"' '" + widen(CORE_IN_ZIP) +
			  L"';New-Item -Force -ItemType Directory (Split-Path $d)|Out-Null;"
			  L"[IO.Compression.ZipFileExtensions]::ExtractToFile($e,$d,$true);$z.Dispose()\"";
	return run_hidden(ps);
}
#else
bool http_download(const std::string &url, const std::string &dest, std::string &err)
{
	set_status("⏳ Downloading from Live2D…");
	std::string cmd = "curl -fsSL -o '" + dest + "' '" + url + "'";
	if (system(cmd.c_str()) != 0) {
		err = "Couldn't download from Live2D's website.";
		return false;
	}
	return true;
}

bool extract(const std::string &zip, const std::string &dir)
{
	std::string cmd = "unzip -o -q '" + zip + "' '" + std::string(CORE_IN_ZIP) + "' -d '" + dir + "'";
	return system(cmd.c_str()) == 0;
}
#endif

// Deletes our own temporary unpack folder (and only that).
void remove_tree(const std::string &dir)
{
	for (const auto &f : list_dir(dir, false))
		os_unlink(join_path(dir, f).c_str());
	for (const auto &d : list_dir(dir, true))
		remove_tree(join_path(dir, d));
	os_rmdir(dir.c_str());
}

void work()
{
	std::string err;
	std::string target = l2d_core_path();
	std::string dir = dir_of(target);
	os_mkdirs(dir.c_str());
	std::string zip = join_path(dir, "cubism-sdk-download.zip");
	std::string tmp = join_path(dir, "extract-tmp");
	std::string url = setting("L2D_CORE_URL", SDK_URL);
	std::string want = setting("L2D_CORE_SHA256", SDK_SHA256);

	set_status("⏳ Downloading from Live2D…");
	bool ok = http_download(url, zip, err);
	if (ok) {
		set_status("⏳ Checking the download…");
		if (sha256_file_hex(zip) != want) {
			ok = false;
			err = "The download didn't match Live2D's official file, so it wasn't used. Try again.";
		}
	}
	if (ok) {
		set_status("⏳ Unpacking…");
		os_mkdirs(tmp.c_str());
		std::string extracted = join_path(tmp, CORE_IN_ZIP);
		if (!extract(zip, tmp) || !os_file_exists(extracted.c_str())) {
			ok = false;
			err = "Couldn't unpack Live2D's download.";
		} else {
			os_unlink(target.c_str());
			if (os_rename(extracted.c_str(), target.c_str()) != 0) {
				ok = false;
				err = "Couldn't save Live2D Cubism Core. If OBS is using an old copy, restart OBS and try again.";
			}
		}
	}
	os_unlink(zip.c_str());
	remove_tree(tmp);

	if (ok && !l2d_core_ensure_loaded()) {
		ok = false;
		err = l2d_core_last_error();
	}
	if (ok) {
		set_status("✅ Live2D Cubism Core " + l2d_core_version_text() + " installed.");
		obs_log(LOG_INFO, "Installed Live2D Cubism Core to %s", target.c_str());
		g_state = CoreDownloadState::Done;
	} else {
		set_status("⚠️ " + err);
		obs_log(LOG_WARNING, "Cubism Core download failed: %s", err.c_str());
		g_state = CoreDownloadState::Failed;
	}
}
} // namespace

std::string sha256_file_hex(const std::string &path)
{
	FILE *f = os_fopen(path.c_str(), "rb");
	if (!f)
		return "";
	Sha256 h;
	std::vector<uint8_t> buf(64 * 1024);
	size_t n;
	while ((n = fread(buf.data(), 1, buf.size(), f)) > 0)
		h.add(buf.data(), n);
	fclose(f);
	return h.hex();
}

void core_download_start()
{
	if (g_state == CoreDownloadState::Working)
		return;
	if (g_worker.joinable())
		g_worker.join();
	g_state = CoreDownloadState::Working;
	set_status(std::string("⏳ Starting download (") + SDK_SIZE_TEXT + ")…");
	g_worker = std::thread(work);
}

CoreDownloadState core_download_state()
{
	return g_state;
}

std::string core_download_status()
{
	std::lock_guard<std::mutex> g(g_lock);
	return g_status;
}

void core_download_shutdown()
{
	if (g_worker.joinable())
		g_worker.join();
}
