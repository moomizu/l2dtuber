#include "vts-config.hpp"
#include "util-files.hpp"

#include <obs-module.h>
#include <cstring>

static std::string get_str(obs_data_t *d, const char *k)
{
	const char *v = obs_data_get_string(d, k);
	return v ? v : "";
}

void vts_hex_to_rgba(const std::string &hex, float out[4])
{
	std::string h = hex;
	if (!h.empty() && h[0] == '#')
		h = h.substr(1);
	for (int i = 0; i < 4; i++) {
		if (h.size() >= (size_t)(i * 2 + 2)) {
			out[i] = (float)strtol(h.substr(i * 2, 2).c_str(), nullptr, 16) / 255.0f;
		} else if (i == 3) {
			out[i] = 1.0f;
		}
	}
}

std::string vts_find_config(const std::string &modelDir, const std::string &model3FileName)
{
	std::string fallback;
	for (const std::string &name : list_dir(modelDir)) {
		if (!ends_with_nocase(name, ".vtube.json"))
			continue;
		std::string full = join_path(modelDir, name);
		obs_data_t *d = load_json_file(full);
		if (!d)
			continue;
		obs_data_t *refs = obs_data_get_obj(d, "FileReferences");
		std::string model = refs ? get_str(refs, "Model") : "";
		obs_data_release(refs);
		obs_data_release(d);
		if (same_name_nocase(model, model3FileName))
			return full;
		if (fallback.empty())
			fallback = full;
	}
	return fallback;
}

VtsConfig vts_load_config(const std::string &path)
{
	VtsConfig cfg;
	if (path.empty())
		return cfg;
	obs_data_t *d = load_json_file(path);
	if (!d)
		return cfg;

	cfg.loaded = true;
	cfg.path = path;
	cfg.modelID = get_str(d, "ModelID");

	obs_data_t *refs = obs_data_get_obj(d, "FileReferences");
	if (refs) {
		cfg.idleAnim = get_str(refs, "IdleAnimation");
		obs_data_release(refs);
	}

	obs_data_t *phys = obs_data_get_obj(d, "PhysicsSettings");
	if (phys) {
		if (obs_data_has_user_value(phys, "Use"))
			cfg.physicsOn = obs_data_get_bool(phys, "Use");
		obs_data_release(phys);
	}

	obs_data_array_t *ps = obs_data_get_array(d, "ParameterSettings");
	size_t n = ps ? obs_data_array_count(ps) : 0;
	for (size_t i = 0; i < n; i++) {
		obs_data_t *p = obs_data_array_item(ps, i);
		VtsMapping m;
		m.input = get_str(p, "Input");
		m.output = get_str(p, "OutputLive2D");
		m.inLo = (float)obs_data_get_double(p, "InputRangeLower");
		m.inHi = (float)obs_data_get_double(p, "InputRangeUpper");
		m.outLo = (float)obs_data_get_double(p, "OutputRangeLower");
		m.outHi = (float)obs_data_get_double(p, "OutputRangeUpper");
		m.clampIn = obs_data_get_bool(p, "ClampInput");
		m.clampOut = obs_data_get_bool(p, "ClampOutput");
		m.useBlink = obs_data_get_bool(p, "UseBlinking");
		m.useBreath = obs_data_get_bool(p, "UseBreathing");
		m.smoothing = (float)obs_data_get_double(p, "Smoothing");
		if (!m.output.empty())
			cfg.mappings.push_back(m);
		obs_data_release(p);
	}
	obs_data_array_release(ps);

	obs_data_t *amd = obs_data_get_obj(d, "ArtMeshDetails");
	if (amd) {
		obs_data_array_t *cols = obs_data_get_array(amd, "ArtMeshMultiplyAndScreenColors");
		size_t cn = cols ? obs_data_array_count(cols) : 0;
		for (size_t i = 0; i < cn; i++) {
			obs_data_t *c = obs_data_array_item(cols, i);
			std::string id = get_str(c, "ID");
			std::string val = get_str(c, "Value");
			if (!id.empty() && !val.empty()) {
				VtsMeshColor mc;
				size_t bar = val.find('|');
				vts_hex_to_rgba(val.substr(0, bar), mc.mul);
				if (bar != std::string::npos)
					vts_hex_to_rgba(val.substr(bar + 1), mc.scr);
				cfg.colors[id] = mc;
			}
			obs_data_release(c);
		}
		obs_data_array_release(cols);
		obs_data_release(amd);
	}

	// Only present when "remember active expressions" is on in VTS. The exact shape isn't
	// documented, so accept plain file names or objects with a file-ish field.
	obs_data_array_t *saved = obs_data_get_array(d, "SavedActiveExpressions");
	size_t sn = saved ? obs_data_array_count(saved) : 0;
	for (size_t i = 0; i < sn; i++) {
		obs_data_t *e = obs_data_array_item(saved, i);
		for (const char *key : {"File", "file", "FileName", "Expression", "value"}) {
			std::string f = get_str(e, key);
			if (!f.empty()) {
				cfg.savedExpressions.push_back(f);
				break;
			}
		}
		obs_data_release(e);
	}
	obs_data_array_release(saved);

	obs_data_release(d);
	return cfg;
}

std::string vts_snapshot_to_json(const VtsSnapshot &s)
{
	if (!s.valid)
		return "";
	obs_data_t *d = obs_data_create();
	obs_data_set_string(d, "modelID", s.modelID.c_str());
	obs_data_set_string(d, "modelName", s.modelName.c_str());
	obs_data_set_string(d, "takenAt", s.takenAt.c_str());
	obs_data_array_t *ex = obs_data_array_create();
	for (const auto &e : s.expressions) {
		obs_data_t *item = obs_data_create();
		obs_data_set_string(item, "file", e.c_str());
		obs_data_array_push_back(ex, item);
		obs_data_release(item);
	}
	obs_data_set_array(d, "expressions", ex);
	obs_data_array_release(ex);
	obs_data_t *params = obs_data_create();
	for (const auto &p : s.params)
		obs_data_set_double(params, p.first.c_str(), p.second);
	obs_data_set_obj(d, "params", params);
	obs_data_release(params);
	std::string out = obs_data_get_json(d);
	obs_data_release(d);
	return out;
}

VtsSnapshot vts_snapshot_from_json(const char *json)
{
	VtsSnapshot s;
	if (!json || !*json)
		return s;
	obs_data_t *d = obs_data_create_from_json(json);
	if (!d)
		return s;
	s.modelID = get_str(d, "modelID");
	s.modelName = get_str(d, "modelName");
	s.takenAt = get_str(d, "takenAt");
	obs_data_array_t *ex = obs_data_get_array(d, "expressions");
	size_t n = ex ? obs_data_array_count(ex) : 0;
	for (size_t i = 0; i < n; i++) {
		obs_data_t *item = obs_data_array_item(ex, i);
		std::string f = get_str(item, "file");
		if (!f.empty())
			s.expressions.push_back(f);
		obs_data_release(item);
	}
	obs_data_array_release(ex);
	obs_data_t *params = obs_data_get_obj(d, "params");
	if (params) {
		for (obs_data_item_t *it = obs_data_first(params); it; obs_data_item_next(&it)) {
			const char *name = obs_data_item_get_name(it);
			if (name)
				s.params[name] = (float)obs_data_item_get_double(it);
		}
		obs_data_release(params);
	}
	obs_data_release(d);
	s.valid = !s.params.empty() || !s.expressions.empty();
	return s;
}
