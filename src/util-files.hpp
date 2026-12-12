// Small file helpers. Everything uses OBS's UTF-8 file functions so paths with
// Japanese/Chinese characters work on Windows.
#pragma once

#include <obs-module.h>
#include <util/platform.h>
#include <util/bmem.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <sys/stat.h>
#include <string>
#include <vector>

inline std::string to_lower(std::string s)
{
	std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
	return s;
}

inline bool ends_with_nocase(const std::string &s, const std::string &suffix)
{
	if (s.size() < suffix.size())
		return false;
	return to_lower(s.substr(s.size() - suffix.size())) == to_lower(suffix);
}

inline std::string normalize_slashes(std::string p)
{
	std::replace(p.begin(), p.end(), '\\', '/');
	return p;
}

inline std::string dir_of(const std::string &path)
{
	std::string p = normalize_slashes(path);
	size_t s = p.find_last_of('/');
	return s == std::string::npos ? std::string(".") : p.substr(0, s);
}

inline std::string file_name(const std::string &path)
{
	std::string p = normalize_slashes(path);
	size_t s = p.find_last_of('/');
	return s == std::string::npos ? p : p.substr(s + 1);
}

inline bool same_name_nocase(const std::string &a, const std::string &b)
{
	return to_lower(file_name(a)) == to_lower(file_name(b));
}

inline std::string join_path(const std::string &dir, const std::string &rel)
{
	std::string r = normalize_slashes(rel);
	if (r.empty())
		return dir;
	if (r[0] == '/' || (r.size() > 1 && r[1] == ':'))
		return r;
	std::string d = normalize_slashes(dir);
	if (!d.empty() && d.back() != '/')
		d += '/';
	return d + r;
}

inline std::vector<std::string> list_dir(const std::string &dir, bool wantDirs = false)
{
	std::vector<std::string> out;
	os_dir_t *d = os_opendir(dir.c_str());
	if (!d)
		return out;
	while (struct os_dirent *e = os_readdir(d)) {
		if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0)
			continue;
		if (e->directory == wantDirs)
			out.push_back(e->d_name);
	}
	os_closedir(d);
	return out;
}

// Recursively collects files ending in `suffix` (max depth keeps it quick).
inline void find_files(const std::string &dir, const std::string &suffix, std::vector<std::string> &out, int depth = 0)
{
	if (depth > 4)
		return;
	for (const auto &f : list_dir(dir, false))
		if (ends_with_nocase(f, suffix))
			out.push_back(join_path(dir, f));
	for (const auto &sub : list_dir(dir, true))
		find_files(join_path(dir, sub), suffix, out, depth + 1);
}

inline bool read_file_bytes(const std::string &path, std::vector<unsigned char> &out)
{
	FILE *f = os_fopen(path.c_str(), "rb");
	if (!f)
		return false;
	int64_t size = os_fgetsize(f);
	if (size <= 0) {
		fclose(f);
		return false;
	}
	out.resize((size_t)size);
	size_t got = fread(out.data(), 1, (size_t)size, f);
	fclose(f);
	return got == (size_t)size;
}

// Loads a JSON file into obs_data (strips the UTF-8 BOM that many Live2D/VTS files have).
inline obs_data_t *load_json_file(const std::string &path)
{
	std::vector<unsigned char> bytes;
	if (!read_file_bytes(path, bytes))
		return nullptr;
	std::string text(bytes.begin(), bytes.end());
	if (text.size() >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB &&
	    (unsigned char)text[2] == 0xBF)
		text = text.substr(3);
	return obs_data_create_from_json(text.c_str());
}

inline int64_t file_mtime(const std::string &path)
{
	struct stat st;
	if (path.empty() || os_stat(path.c_str(), &st) != 0)
		return 0;
	return (int64_t)st.st_mtime;
}
