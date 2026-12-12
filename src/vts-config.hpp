// Reads the settings VTube Studio saves next to a model (<model>.vtube.json)
// and the snapshot we take from VTube Studio's API.
#pragma once

#include <map>
#include <string>
#include <vector>

// One row from VTS's "parameter settings" list: an input (like FaceAngleX)
// mapped onto a Live2D parameter, with VTS's ranges and smoothing.
struct VtsMapping {
	std::string input;  // VTS input name, "" = no input
	std::string output; // Live2D parameter id
	float inLo = 0, inHi = 1, outLo = 0, outHi = 1;
	bool clampIn = false, clampOut = true;
	bool useBlink = false, useBreath = false;
	float smoothing = 0; // 0..100
};

// A per-ArtMesh colour edit from VTS ("multiply" and "screen" colours, RGBA 0..1).
struct VtsMeshColor {
	float mul[4] = {1, 1, 1, 1};
	float scr[4] = {0, 0, 0, 1};
};

struct VtsConfig {
	bool loaded = false;
	std::string path;     // full path of the .vtube.json
	std::string modelID;  // VTS's id for this model
	std::string idleAnim; // idle animation file (only used to know which params it moves)
	bool physicsOn = true;
	std::vector<VtsMapping> mappings;
	std::map<std::string, VtsMeshColor> colors; // ArtMesh id -> colour
	std::vector<std::string> savedExpressions;  // "remember active expressions" (if the user turned it on)
};

// What we copied out of VTube Studio when the user pressed the snapshot button.
struct VtsSnapshot {
	bool valid = false;
	std::string modelID;
	std::string modelName;
	std::string takenAt;
	std::vector<std::string> expressions;  // active expression files
	std::map<std::string, float> params;    // every parameter's value at that moment
};

// Finds "<something>.vtube.json" in modelDir whose FileReferences.Model is model3FileName.
std::string vts_find_config(const std::string &modelDir, const std::string &model3FileName);

// Parses a .vtube.json file. Returns cfg.loaded=false if missing/broken.
VtsConfig vts_load_config(const std::string &path);

// Snapshot <-> JSON text (stored inside the OBS source settings).
std::string vts_snapshot_to_json(const VtsSnapshot &s);
VtsSnapshot vts_snapshot_from_json(const char *json);

// "RRGGBBAA" -> 0..1 floats
void vts_hex_to_rgba(const std::string &hex, float out[4]);
