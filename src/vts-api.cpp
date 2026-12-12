#include "vts-api.hpp"
#include "mini-ws.hpp"

#include <obs-module.h>
#include <util/platform.h>

#include <cstring>
#include <ctime>

static const char *kPluginName = "OBS Live2D VT";
static const char *kPluginDev = "moomizu";

namespace {

struct Session {
	MiniWs ws;
	int counter = 0;

	// Sends a request and waits for the reply with the same requestID.
	obs_data_t *Request(const char *type, obs_data_t *data, int timeoutMs, std::string &error)
	{
		std::string id = "obsl2d-" + std::to_string(++counter);
		obs_data_t *req = obs_data_create();
		obs_data_set_string(req, "apiName", "VTubeStudioPublicAPI");
		obs_data_set_string(req, "apiVersion", "1.0");
		obs_data_set_string(req, "requestID", id.c_str());
		obs_data_set_string(req, "messageType", type);
		if (data)
			obs_data_set_obj(req, "data", data);
		std::string text = obs_data_get_json(req);
		obs_data_release(req);

		if (!ws.SendText(text)) {
			error = "Lost the connection to VTube Studio.";
			return nullptr;
		}
		uint64_t end = os_gettime_ns() / 1000000 + (uint64_t)timeoutMs;
		for (;;) {
			int64_t left = (int64_t)(end - os_gettime_ns() / 1000000);
			std::string msg;
			if (left <= 0 || !ws.ReceiveText(msg, (int)left)) {
				error = "VTube Studio didn't reply in time.";
				return nullptr;
			}
			obs_data_t *resp = obs_data_create_from_json(msg.c_str());
			if (!resp)
				continue;
			if (id != obs_data_get_string(resp, "requestID")) {
				obs_data_release(resp);
				continue; // some other message (event etc.)
			}
			if (strcmp(obs_data_get_string(resp, "messageType"), "APIError") == 0) {
				obs_data_t *d = obs_data_get_obj(resp, "data");
				error = std::string("VTube Studio said: ") + (d ? obs_data_get_string(d, "message") : "error");
				obs_data_release(d);
				obs_data_release(resp);
				return nullptr;
			}
			return resp;
		}
	}
};

std::string now_text()
{
	time_t t = time(nullptr);
	char buf[64];
	strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M", localtime(&t));
	return buf;
}

bool authenticate(Session &s, const std::string &token, std::string &error)
{
	obs_data_t *d = obs_data_create();
	obs_data_set_string(d, "pluginName", kPluginName);
	obs_data_set_string(d, "pluginDeveloper", kPluginDev);
	obs_data_set_string(d, "authenticationToken", token.c_str());
	obs_data_t *r = s.Request("AuthenticationRequest", d, 5000, error);
	obs_data_release(d);
	if (!r)
		return false;
	obs_data_t *rd = obs_data_get_obj(r, "data");
	bool ok = rd && obs_data_get_bool(rd, "authenticated");
	obs_data_release(rd);
	obs_data_release(r);
	return ok;
}

} // namespace

VtsSnapshotResult vts_take_snapshot(int port, const std::string &token, int allowWaitMs)
{
	VtsSnapshotResult res;
	Session s;
	std::string err;
	if (!s.ws.Connect("127.0.0.1", port, 3000, err)) {
		res.message = err;
		return res;
	}

	bool authed = !token.empty() && authenticate(s, token, err);
	if (!authed) {
		err.clear();
		obs_data_t *d = obs_data_create();
		obs_data_set_string(d, "pluginName", kPluginName);
		obs_data_set_string(d, "pluginDeveloper", kPluginDev);
		obs_data_t *r = s.Request("AuthenticationTokenRequest", d, allowWaitMs, err);
		obs_data_release(d);
		if (!r) {
			res.message = err.empty() ? "VTube Studio didn't give permission." : err;
			if (err == "VTube Studio didn't reply in time.")
				res.message = "Timed out waiting for you to click \"Allow\" in VTube Studio.";
			return res;
		}
		obs_data_t *rd = obs_data_get_obj(r, "data");
		res.newToken = rd ? obs_data_get_string(rd, "authenticationToken") : "";
		obs_data_release(rd);
		obs_data_release(r);
		if (res.newToken.empty() || !authenticate(s, res.newToken, err)) {
			res.message = err.empty() ? "VTube Studio didn't accept the plugin." : err;
			return res;
		}
	}

	// Which model is loaded?
	obs_data_t *cm = s.Request("CurrentModelRequest", nullptr, 5000, err);
	if (!cm) {
		res.message = err;
		return res;
	}
	obs_data_t *cmd = obs_data_get_obj(cm, "data");
	bool loaded = cmd && obs_data_get_bool(cmd, "modelLoaded");
	if (cmd) {
		res.snapshot.modelID = obs_data_get_string(cmd, "modelID");
		res.snapshot.modelName = obs_data_get_string(cmd, "modelName");
		res.vtsModelFile = obs_data_get_string(cmd, "live2DModelName");
	}
	obs_data_release(cmd);
	obs_data_release(cm);
	if (!loaded) {
		res.message = "No model is loaded in VTube Studio.";
		return res;
	}

	// Which toggles (expressions) are on?
	obs_data_t *ed = obs_data_create();
	obs_data_set_bool(ed, "details", false);
	obs_data_t *er = s.Request("ExpressionStateRequest", ed, 5000, err);
	obs_data_release(ed);
	if (!er) {
		res.message = err;
		return res;
	}
	obs_data_t *erd = obs_data_get_obj(er, "data");
	obs_data_array_t *exps = erd ? obs_data_get_array(erd, "expressions") : nullptr;
	for (size_t i = 0, n = exps ? obs_data_array_count(exps) : 0; i < n; i++) {
		obs_data_t *e = obs_data_array_item(exps, i);
		if (obs_data_get_bool(e, "active"))
			res.snapshot.expressions.push_back(obs_data_get_string(e, "file"));
		obs_data_release(e);
	}
	obs_data_array_release(exps);
	obs_data_release(erd);
	obs_data_release(er);

	// Every parameter's current value
	obs_data_t *pr = s.Request("Live2DParameterListRequest", nullptr, 5000, err);
	if (!pr) {
		res.message = err;
		return res;
	}
	obs_data_t *prd = obs_data_get_obj(pr, "data");
	obs_data_array_t *params = prd ? obs_data_get_array(prd, "parameters") : nullptr;
	for (size_t i = 0, n = params ? obs_data_array_count(params) : 0; i < n; i++) {
		obs_data_t *p = obs_data_array_item(params, i);
		const char *name = obs_data_get_string(p, "name");
		if (name && *name)
			res.snapshot.params[name] = (float)obs_data_get_double(p, "value");
		obs_data_release(p);
	}
	obs_data_array_release(params);
	obs_data_release(prd);
	obs_data_release(pr);

	res.snapshot.takenAt = now_text();
	res.snapshot.valid = true;
	res.ok = true;
	res.message = "Copied from VTube Studio";
	return res;
}
