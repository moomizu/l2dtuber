// The OBS source: "L2DTuber".
#include "l2d-model.hpp"
#include "l2d-renderer.hpp"
#include "lipsync.hpp"
#include "vts-api.hpp"
#include "vts-config.hpp"
#include "cursor.hpp"
#include "gamepad.hpp"
#include "core-loader.hpp"
#include "core-download.hpp"
#include "util-files.hpp"
#include "plugin-support.h"

#include <obs-module.h>
#include <media-io/audio-io.h>
#include <util/platform.h>

#include <atomic>
#include <cmath>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <thread>

// ===================== settings (tweak defaults here) =====================
static const int DEFAULT_FPS = 30;              // model updates per second
static const int DEFAULT_HEIGHT = 1080;         // render height in pixels
static const double DEFAULT_MASK_QUALITY = 0.5; // clipping-mask resolution vs output
static const int DEFAULT_FOLLOW = 60;           // % how strongly head/eyes follow the mouse
static const int DEFAULT_FOLLOW_SMOOTH = 50;    // % smoothing of the follow
static const int DEFAULT_MIC_SENS = 12;         // dB boost before the mouth reacts
static const int DEFAULT_MIC_GATE = -50;        // dBFS, quieter than this = mouth closed
static const int DEFAULT_VTS_PORT = 8001;
static const float MAX_HEAD_ANGLE = 30.0f;      // degrees at full follow
static const float PAD_RETURN_DELAY = 0.4f;     // seconds after letting go of the stick before looking ahead again
static const int DEFAULT_IDLE_DELAY = 10;       // seconds without mouse/voice before idle starts
static const float IDLE_FADE_IN = 1.5f;         // seconds to glide into the idle animation
static const float IDLE_FADE_OUT = 0.6f;        // seconds to glide back out
static const float IDLE_VOICE_LEVEL = 0.08f;    // mic level that counts as talking
static const uint32_t MESSAGE_WIDTH = 900;      // size of the source while it's showing a message
static const uint32_t MESSAGE_HEIGHT = 220;
// =========================================================================

#define S_MODEL "model_path"
#define S_SNAPSHOT "vts_snapshot"
#define S_TOKEN "vts_token"
#define S_PORT "vts_port"
#define S_AUDIO "audio_source"
#define S_SENS "mic_sensitivity"
#define S_GATE "mic_gate"
#define S_VOWELS "vowels"
#define S_FOLLOW "follow_mouse"
#define S_FOLLOW_SMOOTH "follow_smooth"
#define S_MIRROR_EYES "mirror_eyes"
#define S_PAD "follow_pad"
#define S_PAD_STICK "follow_pad_stick"
#define S_IDLE "idle_anim"
#define S_IDLE_DELAY "idle_delay"
#define S_BLINK "auto_blink"
#define S_BREATH "auto_breath"
#define S_FPS "fps"
#define S_HEIGHT "render_height"
#define S_MASKQ "mask_quality"

#define T(x) obs_module_text(x)

struct L2DSource {
	obs_source_t *source = nullptr;

	// settings (copied in update(), read on the video thread)
	std::mutex settingsLock;
	std::string modelPath;
	std::string audioName;
	int fps = DEFAULT_FPS;
	int height = DEFAULT_HEIGHT;
	float maskQuality = (float)DEFAULT_MASK_QUALITY;
	float follow = DEFAULT_FOLLOW / 100.0f;
	float followSmooth = DEFAULT_FOLLOW_SMOOTH / 100.0f;
	bool blinkOn = true, breathOn = true;
	bool mirrorEyes = false;
	bool padOn = true;
	int padStick = 0; // 0 auto, 1 left, 2 right
	bool idleOn = true;
	int idleDelay = DEFAULT_IDLE_DELAY;
	int vtsPort = DEFAULT_VTS_PORT;
	std::string tokenFromSettings;
	std::string snapshotJson;
	bool snapshotChanged = false;

	// model (video/graphics thread only)
	std::string loadedPath;
	std::unique_ptr<L2DModel> model;
	std::unique_ptr<L2DRenderer> renderer;
	gs_effect_t *effect = nullptr;
	std::string vtsConfigPath;
	int64_t vtsConfigMtime = 0;
	float configCheck = 0;
	std::string loadError;

	// animation state
	float accum = 0;
	bool dirty = true;
	float time = 0;
	float lookX = 0, lookY = 0;
	float blinkTimer = 3, blinkPhase = -1;
	float idleTimer = 0, idleProgress = 0;
	float lastMouseX = 0, lastMouseY = 0;
	bool usingPad = false;   // true when the controller was used more recently than the mouse
	float padIdleTime = 0;   // seconds since the chosen stick was last pushed
	float padX = 0, padY = 0; // where the stick last pointed
	std::mt19937 rng{std::random_device{}()};

	// audio
	LipSync lip;
	obs_weak_source_t *audioWeak = nullptr;
	std::string attachedAudio;
	float audioCheck = 0;

	// VTS snapshot worker
	std::thread worker;
	std::atomic<bool> working{false};
	std::mutex resultLock;
	bool resultReady = false;
	VtsSnapshotResult result;

	std::mutex statusLock;
	std::string vtsStatus;

	// on-screen message (shown instead of the model when something's missing)
	obs_source_t *msgSource = nullptr;
	std::string msgText;
	std::string lastCoreStatus;
};

// ---------------------------------------------------------------------------
// VTube Studio "pass" (token): one for the whole plugin, kept in its settings folder,
// so VTS only asks for permission once.

static std::mutex g_tokenLock;

static std::string token_file()
{
	char *p = obs_module_config_path("vts-token.txt");
	std::string out = p ? p : "";
	bfree(p);
	return out;
}

static std::string load_vts_token()
{
	std::lock_guard<std::mutex> g(g_tokenLock);
	std::string path = token_file();
	char *text = path.empty() ? nullptr : os_quick_read_utf8_file(path.c_str());
	std::string tok = text ? text : "";
	bfree(text);
	while (!tok.empty() && (tok.back() == '\n' || tok.back() == '\r' || tok.back() == ' '))
		tok.pop_back();
	return tok;
}

static void save_vts_token(const std::string &tok)
{
	std::lock_guard<std::mutex> g(g_tokenLock);
	std::string path = token_file();
	if (path.empty())
		return;
	os_mkdirs(dir_of(path).c_str());
	os_quick_write_utf8_file(path.c_str(), tok.c_str(), tok.size(), false);
}

// ---------------------------------------------------------------------------
// audio

static void audio_cb(void *param, obs_source_t *, const struct audio_data *audio, bool muted)
{
	L2DSource *s = (L2DSource *)param;
	if (!audio || !audio->frames)
		return;
	size_t channels = audio_output_get_channels(obs_get_audio());
	unsigned rate = audio_output_get_sample_rate(obs_get_audio());
	std::vector<float> mono(audio->frames, 0.0f);
	if (!muted) {
		size_t used = 0;
		for (size_t c = 0; c < channels && c < MAX_AV_PLANES; c++) {
			const float *d = (const float *)audio->data[c];
			if (!d)
				continue;
			for (size_t i = 0; i < audio->frames; i++)
				mono[i] += d[i];
			used++;
		}
		if (used > 1)
			for (auto &v : mono)
				v /= (float)used;
	}
	s->lip.Push(mono.data(), mono.size(), rate);
}

static void detach_audio(L2DSource *s)
{
	if (s->audioWeak) {
		obs_source_t *a = obs_weak_source_get_source(s->audioWeak);
		if (a) {
			obs_source_remove_audio_capture_callback(a, audio_cb, s);
			obs_source_release(a);
		}
		obs_weak_source_release(s->audioWeak);
		s->audioWeak = nullptr;
	}
	if (!s->attachedAudio.empty())
		obs_log(LOG_INFO, "Stopped listening to '%s'", s->attachedAudio.c_str());
	s->attachedAudio.clear();
	s->lip.Reset();
}

static void check_audio(L2DSource *s, const std::string &want)
{
	// Re-attach if the chosen mic changed or the old one went away.
	if (s->audioWeak) {
		obs_source_t *a = obs_weak_source_get_source(s->audioWeak);
		bool alive = a != nullptr;
		obs_source_release(a);
		if (alive && s->attachedAudio == want)
			return;
		detach_audio(s);
	}
	if (want.empty())
		return;
	obs_source_t *a = obs_get_source_by_name(want.c_str());
	if (!a)
		return;
	obs_source_add_audio_capture_callback(a, audio_cb, s);
	s->audioWeak = obs_source_get_weak_source(a);
	s->attachedAudio = want;
	obs_log(LOG_INFO, "Listening to '%s' for lip sync", want.c_str());
	obs_source_release(a);
}

// ---------------------------------------------------------------------------
// model loading (video thread)

static void set_vts_status(L2DSource *s, const std::string &text)
{
	std::lock_guard<std::mutex> g(s->statusLock);
	s->vtsStatus = text;
}

static void load_model(L2DSource *s, const std::string &path)
{
	obs_enter_graphics();
	s->renderer.reset();
	obs_leave_graphics();
	s->model.reset();
	s->loadedPath = path;
	s->loadError.clear();
	s->vtsConfigPath.clear();
	s->vtsConfigMtime = 0;
	if (path.empty())
		return;

	auto model = std::make_unique<L2DModel>();
	std::string err;
	if (!model->Load(path, err)) {
		s->loadError = err;
		obs_log(LOG_WARNING, "Couldn't load '%s': %s", path.c_str(), err.c_str());
		return;
	}

	s->vtsConfigPath = vts_find_config(model->ModelDir(), file_name(path));
	s->vtsConfigMtime = file_mtime(s->vtsConfigPath);
	model->SetVtsConfig(vts_load_config(s->vtsConfigPath));
	{
		std::lock_guard<std::mutex> g(s->settingsLock);
		model->SetSnapshot(vts_snapshot_from_json(s->snapshotJson.c_str()));
		s->snapshotChanged = false;
	}

	obs_enter_graphics();
	if (!s->effect) {
		char *file = obs_module_file("live2d.effect");
		char *errors = nullptr;
		s->effect = gs_effect_create_from_file(file, &errors);
		if (!s->effect)
			obs_log(LOG_ERROR, "Effect failed: %s", errors ? errors : "?");
		bfree(errors);
		bfree(file);
	}
	auto renderer = std::make_unique<L2DRenderer>();
	bool ok = s->effect && renderer->Init(*model, s->effect, err);
	obs_leave_graphics();
	if (!ok) {
		s->loadError = err.empty() ? "Graphics setup failed." : err;
		obs_log(LOG_WARNING, "Couldn't prepare '%s' for drawing: %s", path.c_str(), s->loadError.c_str());
		obs_enter_graphics();
		renderer.reset();
		obs_leave_graphics();
		return;
	}
	s->model = std::move(model);
	s->renderer = std::move(renderer);
	s->dirty = true;
	obs_log(LOG_INFO, "Loaded '%s' (VTS settings: %s, toggles on: %d, copied settings: %d)", path.c_str(),
		s->vtsConfigPath.empty() ? "none" : s->vtsConfigPath.c_str(), s->model->ActiveExpressionCount(),
		s->model->FrozenParamCount());
	for (const auto &m : s->model->MissingExpressions())
		obs_log(LOG_WARNING, "Expression file not found in model folder: %s", m.c_str());
}

// ---------------------------------------------------------------------------
// OBS callbacks

static const char *l2d_get_name(void *)
{
	return T("SourceName");
}

static void l2d_update(void *data, obs_data_t *settings)
{
	L2DSource *s = (L2DSource *)data;
	std::lock_guard<std::mutex> g(s->settingsLock);
	s->modelPath = obs_data_get_string(settings, S_MODEL);
	s->audioName = obs_data_get_string(settings, S_AUDIO);
	s->fps = (int)obs_data_get_int(settings, S_FPS);
	if (s->fps < 5)
		s->fps = DEFAULT_FPS;
	s->height = (int)obs_data_get_int(settings, S_HEIGHT);
	if (s->height < 64)
		s->height = DEFAULT_HEIGHT;
	s->maskQuality = (float)obs_data_get_double(settings, S_MASKQ);
	if (s->maskQuality <= 0)
		s->maskQuality = (float)DEFAULT_MASK_QUALITY;
	s->follow = (float)obs_data_get_int(settings, S_FOLLOW) / 100.0f;
	s->followSmooth = (float)obs_data_get_int(settings, S_FOLLOW_SMOOTH) / 100.0f;
	s->mirrorEyes = obs_data_get_bool(settings, S_MIRROR_EYES);
	s->padOn = obs_data_get_bool(settings, S_PAD);
	s->padStick = (int)obs_data_get_int(settings, S_PAD_STICK);
	s->idleOn = obs_data_get_bool(settings, S_IDLE);
	s->idleDelay = (int)obs_data_get_int(settings, S_IDLE_DELAY);
	s->blinkOn = obs_data_get_bool(settings, S_BLINK);
	s->breathOn = obs_data_get_bool(settings, S_BREATH);
	s->vtsPort = (int)obs_data_get_int(settings, S_PORT);
	s->tokenFromSettings = obs_data_get_string(settings, S_TOKEN);
	std::string snap = obs_data_get_string(settings, S_SNAPSHOT);
	if (snap != s->snapshotJson) {
		s->snapshotJson = snap;
		s->snapshotChanged = true;
	}
	s->lip.SetOptions((float)obs_data_get_int(settings, S_SENS), (float)obs_data_get_int(settings, S_GATE),
			  obs_data_get_bool(settings, S_VOWELS));
	s->dirty = true;
}

static void *l2d_create(obs_data_t *settings, obs_source_t *source)
{
	L2DSource *s = new L2DSource();
	s->source = source;
	l2d_update(s, settings);
	return s;
}

static void l2d_destroy(void *data)
{
	L2DSource *s = (L2DSource *)data;
	if (s->worker.joinable())
		s->worker.join();
	detach_audio(s);
	if (s->msgSource)
		obs_source_release(s->msgSource);
	obs_enter_graphics();
	s->renderer.reset();
	if (s->effect)
		gs_effect_destroy(s->effect);
	obs_leave_graphics();
	s->model.reset();
	delete s;
}

static void l2d_defaults(obs_data_t *settings)
{
	obs_data_set_default_string(settings, S_AUDIO, "Mic/Aux");
	obs_data_set_default_int(settings, S_SENS, DEFAULT_MIC_SENS);
	obs_data_set_default_int(settings, S_GATE, DEFAULT_MIC_GATE);
	obs_data_set_default_bool(settings, S_VOWELS, true);
	obs_data_set_default_int(settings, S_FOLLOW, DEFAULT_FOLLOW);
	obs_data_set_default_int(settings, S_FOLLOW_SMOOTH, DEFAULT_FOLLOW_SMOOTH);
	obs_data_set_default_bool(settings, S_MIRROR_EYES, false);
	obs_data_set_default_bool(settings, S_PAD, true);
	obs_data_set_default_int(settings, S_PAD_STICK, 0);
	obs_data_set_default_bool(settings, S_IDLE, true);
	obs_data_set_default_int(settings, S_IDLE_DELAY, DEFAULT_IDLE_DELAY);
	obs_data_set_default_bool(settings, S_BLINK, true);
	obs_data_set_default_bool(settings, S_BREATH, true);
	obs_data_set_default_int(settings, S_FPS, DEFAULT_FPS);
	obs_data_set_default_int(settings, S_HEIGHT, DEFAULT_HEIGHT);
	obs_data_set_default_double(settings, S_MASKQ, DEFAULT_MASK_QUALITY);
	obs_data_set_default_int(settings, S_PORT, DEFAULT_VTS_PORT);
}

// Uses one of OBS's own text sources to draw the message.
static void set_message(L2DSource *s, const std::string &text)
{
	if (text == s->msgText)
		return;
	s->msgText = text;
	if (text.empty())
		return;
	if (!s->msgSource) {
		for (const char *id : {"text_gdiplus_v3", "text_gdiplus_v2", "text_gdiplus", "text_ft2_source_v2",
				       "text_ft2_source"}) {
			if (obs_source_get_display_name(id)) {
				s->msgSource = obs_source_create_private(id, "l2dtuber-message", nullptr);
				break;
			}
		}
		if (!s->msgSource)
			return;
	}
	obs_data_t *st = obs_data_create();
	obs_data_t *font = obs_data_create();
	obs_data_set_string(font, "face", "Arial");
	obs_data_set_int(font, "size", 40);
	obs_data_set_string(font, "style", "Bold");
	obs_data_set_obj(st, "font", font);
	obs_data_release(font);
	obs_data_set_string(st, "text", text.c_str());
	obs_data_set_string(st, "align", "center");
	obs_data_set_int(st, "color", 0xFFFFFFFF);
	obs_data_set_int(st, "color1", 0xFFFFFFFF);
	obs_data_set_int(st, "color2", 0xFFFFFFFF);
	obs_data_set_bool(st, "outline", true);
	obs_data_set_int(st, "outline_size", 4);
	obs_data_set_int(st, "outline_color", 0xFF000000);
	obs_source_update(s->msgSource, st);
	obs_data_release(st);
}

static bool showing_message(L2DSource *s)
{
	return !s->renderer && !s->msgText.empty();
}

static uint32_t l2d_width(void *data)
{
	L2DSource *s = (L2DSource *)data;
	if (showing_message(s))
		return MESSAGE_WIDTH;
	if (!s->renderer)
		return 0;
	return (uint32_t)std::lround(s->height * s->renderer->CanvasAspect());
}

static uint32_t l2d_height(void *data)
{
	L2DSource *s = (L2DSource *)data;
	if (showing_message(s))
		return MESSAGE_HEIGHT;
	return s->renderer ? (uint32_t)s->height : 0;
}

// Fake "face tracking" from mouse + timers + mic.
static L2DInputs make_inputs(L2DSource *s, float dt, float follow, float followSmooth, bool mirrorEyes, bool padOn,
			     int padStick, bool blinkOn, bool breathOn, bool idleOn, int idleDelay)
{
	L2DInputs in;

	float rawX = 0, rawY = 0;
	bool haveMouse = cursor_get_normalized(&rawX, &rawY);
	bool mouseMoved = haveMouse && (std::fabs(rawX - s->lastMouseX) > 0.002f || std::fabs(rawY - s->lastMouseY) > 0.002f);
	if (haveMouse) {
		s->lastMouseX = rawX;
		s->lastMouseY = rawY;
	}
	if (mouseMoved)
		s->usingPad = false;

	// Controller: follows the chosen stick (Auto = whichever stick is pushed further).
	bool padMoved = false;
	float lx, ly, rx, ry;
	if (padOn && gamepad_read(&lx, &ly, &rx, &ry)) {
		float lm = lx * lx + ly * ly, rm = rx * rx + ry * ry;
		bool useRight = padStick == 2 || (padStick == 0 && rm > lm);
		float sx = useRight ? rx : lx, sy = useRight ? ry : ly;
		if (sx != 0 || sy != 0) {
			padMoved = true;
			s->usingPad = true;
			s->padIdleTime = 0;
			s->padX = sx;
			s->padY = sy;
		}
	}
	if (!padOn)
		s->usingPad = false;
	if (!padMoved)
		s->padIdleTime += dt;

	float mx = 0, my = 0;
	if (follow > 0 && s->usingPad) {
		if (s->padIdleTime < PAD_RETURN_DELAY) { // stick let go: glide back to looking ahead
			mx = s->padX;
			my = s->padY;
		}
	} else if (follow > 0 && haveMouse) {
		mx = std::clamp(rawX, -1.0f, 1.0f);
		my = std::clamp(rawY, -1.0f, 1.0f);
	}
	float tau = 0.03f + followSmooth * 0.5f; // seconds
	float a = 1.0f - std::exp(-dt / tau);
	s->lookX += (mx * follow - s->lookX) * a;
	s->lookY += (my * follow - s->lookY) * a;
	in.mouseX = mx;
	in.mouseY = my;
	in.faceX = s->lookX * MAX_HEAD_ANGLE;
	in.faceY = s->lookY * MAX_HEAD_ANGLE;
	in.faceZ = -s->lookX * s->lookY * 8.0f; // slight curious head tilt
	in.eyeX = std::clamp(s->lookX * 1.2f, -1.0f, 1.0f);
	if (mirrorEyes) // for models whose eyes are rigged the opposite way round
		in.eyeX = -in.eyeX;
	in.eyeY = std::clamp(s->lookY * 1.2f, -1.0f, 1.0f);

	// Blinking: random gap 2-6 s, close 0.08 s, hold 0.04 s, open 0.12 s
	if (blinkOn) {
		if (s->blinkPhase < 0) {
			s->blinkTimer -= dt;
			if (s->blinkTimer <= 0)
				s->blinkPhase = 0;
		}
		if (s->blinkPhase >= 0) {
			s->blinkPhase += dt;
			float p = s->blinkPhase;
			if (p < 0.08f)
				in.blink = 1.0f - p / 0.08f;
			else if (p < 0.12f)
				in.blink = 0.0f;
			else if (p < 0.24f)
				in.blink = (p - 0.12f) / 0.12f;
			else {
				in.blink = 1.0f;
				s->blinkPhase = -1;
				std::uniform_real_distribution<float> gap(2.0f, 6.0f);
				s->blinkTimer = gap(s->rng);
			}
		}
	}

	in.breath = breathOn ? 0.5f + 0.5f * std::sin(s->time * 2.0f * 3.14159265f / 3.6f) : 0.0f;

	// Mouth from the mic
	LipSyncResult lr = s->lip.Get(dt);
	static const float openScale[5] = {1.0f, 0.45f, 0.4f, 0.7f, 0.8f};
	static const float smile[5] = {0.5f, 0.95f, 0.3f, 0.8f, 0.3f};
	static const float funnel[5] = {0.0f, 0.0f, 0.2f, 0.0f, 0.85f};
	static const float pucker[5] = {0.0f, 0.0f, 0.75f, 0.0f, 0.2f};
	float open = 0, sm = 0, fu = 0, pu = 0;
	for (int v = 0; v < 5; v++) {
		open += lr.vowel[v] * openScale[v];
		sm += lr.vowel[v] * (smile[v] - 0.5f);
		fu += lr.vowel[v] * funnel[v];
		pu += lr.vowel[v] * pucker[v];
		in.vowel[v] = lr.vowel[v] * lr.volume;
	}
	in.volume = lr.volume;
	in.mouthOpen = std::clamp(lr.volume * open, 0.0f, 1.0f);
	in.mouthSmile = 0.5f + sm * lr.volume;
	in.mouthFunnel = fu * lr.volume;
	in.mouthPucker = pu * lr.volume;

	// Idle animation: starts after idleDelay seconds with no mouse/stick movement and no talking,
	// glides in and out smoothly.
	if (mouseMoved || padMoved || lr.volume > IDLE_VOICE_LEVEL)
		s->idleTimer = 0;
	else
		s->idleTimer += dt;
	bool idle = idleOn && s->idleTimer >= (float)idleDelay;
	if (idle)
		s->idleProgress = std::min(1.0f, s->idleProgress + dt / IDLE_FADE_IN);
	else
		s->idleProgress = std::max(0.0f, s->idleProgress - dt / IDLE_FADE_OUT);
	float t = s->idleProgress;
	in.idleWeight = t * t * (3.0f - 2.0f * t); // ease in/out
	return in;
}

static void apply_snapshot_result(L2DSource *s)
{
	VtsSnapshotResult r;
	{
		std::lock_guard<std::mutex> g(s->resultLock);
		if (!s->resultReady)
			return;
		r = s->result;
		s->resultReady = false;
	}

	obs_data_t *settings = obs_source_get_settings(s->source);
	if (!r.newToken.empty())
		save_vts_token(r.newToken);

	if (r.ok && s->model) {
		// Make sure VTS has the same model loaded as OBS.
		const VtsConfig &cfg = s->model->Config();
		bool sameModel = same_name_nocase(r.vtsModelFile, s->model->Model3Path()) ||
				 (!cfg.modelID.empty() && cfg.modelID == r.snapshot.modelID);
		if (!sameModel) {
			r.ok = false;
			r.message = "VTube Studio has a different model loaded (" + r.vtsModelFile +
				    "). Load the same model in VTS, then try again.";
		}
	}
	if (r.ok) {
		std::string json = vts_snapshot_to_json(r.snapshot);
		obs_data_set_string(settings, S_SNAPSHOT, json.c_str());
		{
			std::lock_guard<std::mutex> g(s->settingsLock);
			s->snapshotJson = json;
			s->snapshotChanged = true;
		}
		set_vts_status(s, "✅ Copied your look from VTube Studio (" + r.snapshot.takenAt + "). You can close VTS now.");
	} else {
		set_vts_status(s, "⚠️ " + r.message);
	}
	obs_data_release(settings);
	obs_source_update_properties(s->source);
}

static void l2d_tick(void *data, float seconds)
{
	L2DSource *s = (L2DSource *)data;

	std::string path, audio;
	int fps;
	float follow, followSmooth;
	bool mirrorEyes, padOn, blinkOn, breathOn, idleOn, snapChanged;
	int padStick;
	int idleDelay;
	std::string snapJson;
	{
		std::lock_guard<std::mutex> g(s->settingsLock);
		path = s->modelPath;
		audio = s->audioName;
		fps = s->fps;
		follow = s->follow;
		followSmooth = s->followSmooth;
		mirrorEyes = s->mirrorEyes;
		padOn = s->padOn;
		padStick = s->padStick;
		idleOn = s->idleOn;
		idleDelay = s->idleDelay;
		blinkOn = s->blinkOn;
		breathOn = s->breathOn;
		snapChanged = s->snapshotChanged;
		snapJson = s->snapshotJson;
		s->snapshotChanged = false;
	}

	// Live2D Cubism Core is a separate download. Until it's there, show a message instead.
	bool core = l2d_core_loaded();
	std::string coreStatus = core_download_status();
	if (coreStatus != s->lastCoreStatus) { // keep the settings window's download progress fresh
		s->lastCoreStatus = coreStatus;
		obs_source_update_properties(s->source);
	}
	if (core && path != s->loadedPath)
		load_model(s, path);
	if (!core)
		set_message(s, "L2DTuber needs Live2D Cubism Core.\nOpen this source's properties and click\n\"Download Live2D Cubism Core\".");
	else if (!s->model)
		set_message(s, path.empty() ? "L2DTuber: open this source's properties\nand pick your model's .model3.json file."
					    : "L2DTuber couldn't load this model.\n" + s->loadError);
	else
		set_message(s, "");

	apply_snapshot_result(s);

	if (s->model && snapChanged) {
		s->model->SetSnapshot(vts_snapshot_from_json(snapJson.c_str()));
		s->dirty = true;
	}

	// While the source isn't on screen: no mic, no file checks, no animation, no drawing.
	if (!obs_source_showing(s->source)) {
		if (s->audioWeak)
			detach_audio(s);
		s->audioCheck = 0;  // re-attach the mic straight away when shown again
		s->configCheck = 0; // and re-check VTS's settings file
		return;
	}

	s->audioCheck -= seconds;
	if (s->audioCheck <= 0) {
		check_audio(s, audio);
		s->audioCheck = 1.0f;
	}

	if (!s->model)
		return;

	// Pick up colour edits / saved toggles if VTS rewrites its settings file.
	s->configCheck -= seconds;
	if (s->configCheck <= 0) {
		s->configCheck = 2.0f;
		if (s->vtsConfigPath.empty())
			s->vtsConfigPath = vts_find_config(s->model->ModelDir(), file_name(s->model->Model3Path()));
		int64_t mt = file_mtime(s->vtsConfigPath);
		if (mt != s->vtsConfigMtime) {
			s->vtsConfigMtime = mt;
			s->model->SetVtsConfig(vts_load_config(s->vtsConfigPath));
			s->dirty = true;
		}
	}

	s->accum += seconds;
	float step = 1.0f / (float)fps;
	if (s->accum < step && !s->dirty)
		return;
	float dt = std::min(s->accum, 0.25f);
	s->accum = s->accum >= step ? std::fmod(s->accum, step) : 0.0f;
	s->time += dt;

	L2DInputs in = make_inputs(s, dt, follow, followSmooth, mirrorEyes, padOn, padStick, blinkOn, breathOn, idleOn, idleDelay);
	s->model->Update(dt, in);
	static const bool debugInputs = getenv("L2D_DEBUG_INPUTS") != nullptr;
	if (debugInputs)
		obs_log(LOG_INFO, "inputs t=%.2f mouth=%.2f vowel=[%.2f %.2f %.2f %.2f %.2f] blink=%.2f face=%.1f,%.1f eye=%.2f,%.2f",
			s->time, in.mouthOpen, in.vowel[0], in.vowel[1], in.vowel[2], in.vowel[3], in.vowel[4], in.blink,
			in.faceX, in.faceY, in.eyeX, in.eyeY);
	if (debugInputs)
		obs_log(LOG_INFO, "idle weight=%.2f timer=%.1f", in.idleWeight, s->idleTimer);
	s->dirty = true;
}

static void l2d_render(void *data, gs_effect_t *)
{
	L2DSource *s = (L2DSource *)data;
	if (showing_message(s)) {
		if (s->msgSource) {
			uint32_t tw = obs_source_get_width(s->msgSource), th = obs_source_get_height(s->msgSource);
			gs_matrix_push();
			gs_matrix_translate3f((float)((int)MESSAGE_WIDTH - (int)tw) / 2.0f,
					      (float)((int)MESSAGE_HEIGHT - (int)th) / 2.0f, 0.0f);
			obs_source_video_render(s->msgSource);
			gs_matrix_pop();
		}
		return;
	}
	if (!s->model || !s->renderer)
		return;
	uint32_t cx = l2d_width(s), cy = l2d_height(s);
	if (!cx || !cy)
		return;

	float maskQ;
	{
		std::lock_guard<std::mutex> g(s->settingsLock);
		maskQ = s->maskQuality;
	}
	if (s->dirty || !s->renderer->Texture()) {
		s->renderer->Render(*s->model, cx, cy, maskQ);
		s->dirty = false;
	}

	gs_texture_t *tex = s->renderer->Texture();
	if (!tex)
		return;
	// Our texture is premultiplied; this effect turns it back into normal alpha, which is what
	// OBS's standard blending (and any filters on the source) expect.
	gs_effect_t *def = obs_get_base_effect(OBS_EFFECT_PREMULTIPLIED_ALPHA);
	gs_eparam_t *img = gs_effect_get_param_by_name(def, "image");
	gs_effect_set_texture(img, tex);
	while (gs_effect_loop(def, "Draw"))
		gs_draw_sprite(tex, 0, cx, cy);
}

// ---------------------------------------------------------------------------
// properties (the settings window)

static bool snapshot_clicked(obs_properties_t *, obs_property_t *, void *data)
{
	L2DSource *s = (L2DSource *)data;
	if (s->working)
		return false;
	if (s->worker.joinable())
		s->worker.join();
	int port;
	std::string token;
	{
		std::lock_guard<std::mutex> g(s->settingsLock);
		port = s->vtsPort;
	}
	token = load_vts_token();
	if (token.empty()) // older versions kept it in the source's settings
		token = s->tokenFromSettings;
	set_vts_status(s, token.empty() ? "⏳ Connecting… click \"Allow\" in VTube Studio when it asks."
					: "⏳ Copying from VTube Studio…");
	s->working = true;
	s->worker = std::thread([s, port, token]() {
		VtsSnapshotResult r = vts_take_snapshot(port, token);
		{
			std::lock_guard<std::mutex> g(s->resultLock);
			s->result = r;
			s->resultReady = true;
		}
		s->working = false;
	});
	return true;
}

static bool clear_clicked(obs_properties_t *, obs_property_t *, void *data)
{
	L2DSource *s = (L2DSource *)data;
	obs_data_t *settings = obs_source_get_settings(s->source);
	obs_data_set_string(settings, S_SNAPSHOT, "");
	obs_data_release(settings);
	{
		std::lock_guard<std::mutex> g(s->settingsLock);
		s->snapshotJson.clear();
		s->snapshotChanged = true;
	}
	set_vts_status(s, "Snapshot removed. Using only what VTS saved in the model's .vtube.json file.");
	return true;
}

static bool add_audio_source(void *param, obs_source_t *src)
{
	obs_property_t *list = (obs_property_t *)param;
	uint32_t flags = obs_source_get_output_flags(src);
	if (flags & OBS_SOURCE_AUDIO) {
		const char *name = obs_source_get_name(src);
		if (name && *name)
			obs_property_list_add_string(list, name, name);
	}
	return true;
}

static std::string describe_state(L2DSource *s)
{
	std::string out;
	if (!s->loadError.empty())
		return "⚠️ " + s->loadError;
	if (!s->model)
		return "Pick your model's .model3.json file (it's in VTube Studio's Live2DModels folder).";
	const VtsConfig &cfg = s->model->Config();
	out += cfg.loaded ? "Found VTube Studio settings for this model." : "No VTube Studio settings found next to this model.";
	if (cfg.loaded && !cfg.colors.empty())
		out += " Colour edits: " + std::to_string(cfg.colors.size()) + ".";
	out += " Toggles on: " + std::to_string(s->model->ActiveExpressionCount()) + ".";
	out += " Copied settings: " + std::to_string(s->model->FrozenParamCount()) + ".";
	auto missing = s->model->MissingExpressions();
	if (!missing.empty())
		out += " Missing toggle files: " + std::to_string(missing.size()) + " (see OBS log).";
	return out;
}

static obs_properties_t *l2d_properties(void *data)
{
	L2DSource *s = (L2DSource *)data;
	obs_properties_t *props = obs_properties_create();

	std::string dir;
	{
		std::lock_guard<std::mutex> g(s->settingsLock);
		if (!s->modelPath.empty())
			dir = dir_of(s->modelPath);
	}
	// Live2D Cubism Core (separate download from Live2D)
	if (!l2d_core_loaded() || core_download_state() == CoreDownloadState::Done) {
		obs_properties_t *core = obs_properties_create();
		std::string st = core_download_status();
		if (l2d_core_loaded()) {
			obs_properties_add_text(core, "core_status", st.c_str(), OBS_TEXT_INFO);
		} else {
			obs_property_t *t = obs_properties_add_text(core, "core_help", T("CoreHelp"), OBS_TEXT_INFO);
			obs_property_text_set_info_word_wrap(t, true);
			obs_property_t *l1 = obs_properties_add_button2(core, "core_lic1", T("CoreLicenseProprietary"), nullptr, nullptr);
			obs_property_button_set_type(l1, OBS_BUTTON_URL);
			obs_property_button_set_url(l1, (char *)"https://www.live2d.com/eula/live2d-proprietary-software-license-agreement_en.html");
			obs_property_t *l2 = obs_properties_add_button2(core, "core_lic2", T("CoreLicenseOpen"), nullptr, nullptr);
			obs_property_button_set_type(l2, OBS_BUTTON_URL);
			obs_property_button_set_url(l2, (char *)"https://www.live2d.com/eula/live2d-open-software-license-agreement_en.html");
			obs_properties_add_button2(
				core, "core_download", T("CoreDownload"),
				[](obs_properties_t *, obs_property_t *, void *) {
					core_download_start();
					return true;
				},
				nullptr);
			if (!st.empty()) {
				obs_property_t *p = obs_properties_add_text(core, "core_status", st.c_str(), OBS_TEXT_INFO);
				obs_property_text_set_info_word_wrap(p, true);
			}
		}
		obs_properties_add_group(props, "grp_core", T("GroupCore"), OBS_GROUP_NORMAL, core);
	}

	obs_properties_add_path(props, S_MODEL, T("Model"), OBS_PATH_FILE, "Live2D model (*.model3.json)",
				dir.empty() ? nullptr : dir.c_str());

	// VTube Studio
	obs_properties_t *vts = obs_properties_create();
	obs_property_t *info = obs_properties_add_text(vts, "vts_help", T("VtsHelp"), OBS_TEXT_INFO);
	obs_property_text_set_info_word_wrap(info, true);
	obs_properties_add_button2(vts, "vts_snapshot_btn", T("TakeSnapshot"), snapshot_clicked, s);
	obs_properties_add_button2(vts, "vts_clear_btn", T("ClearSnapshot"), clear_clicked, s);
	std::string status;
	{
		std::lock_guard<std::mutex> g(s->statusLock);
		status = s->vtsStatus;
	}
	std::string snapInfo;
	{
		std::lock_guard<std::mutex> g(s->settingsLock);
		VtsSnapshot snap = vts_snapshot_from_json(s->snapshotJson.c_str());
		snapInfo = snap.valid ? "Snapshot from " + snap.takenAt + " (" + snap.modelName + ")."
				      : "No snapshot yet.";
	}
	std::string full = (status.empty() ? "" : status + "\n") + snapInfo + "\n" + describe_state(s);
	obs_property_t *st = obs_properties_add_text(vts, "vts_status", full.c_str(), OBS_TEXT_INFO);
	obs_property_text_set_info_word_wrap(st, true);
	obs_properties_add_int(vts, S_PORT, T("VtsPort"), 1, 65535, 1);
	obs_properties_add_group(props, "grp_vts", T("GroupVts"), OBS_GROUP_NORMAL, vts);

	// Mic
	obs_properties_t *mic = obs_properties_create();
	obs_property_t *list = obs_properties_add_list(mic, S_AUDIO, T("AudioSource"), OBS_COMBO_TYPE_LIST,
						       OBS_COMBO_FORMAT_STRING);
	obs_property_list_add_string(list, T("None"), "");
	for (int ch = 1; ch < MAX_CHANNELS; ch++) {
		obs_source_t *g = obs_get_output_source(ch);
		if (g) {
			add_audio_source(list, g);
			obs_source_release(g);
		}
	}
	obs_enum_sources(add_audio_source, list);
	obs_properties_add_int_slider(mic, S_SENS, T("MicSensitivity"), 0, 40, 1);
	obs_properties_add_int_slider(mic, S_GATE, T("MicGate"), -80, -20, 1);
	obs_properties_add_bool(mic, S_VOWELS, T("Vowels"));
	obs_properties_add_group(props, "grp_mic", T("GroupMic"), OBS_GROUP_NORMAL, mic);

	// Movement
	obs_properties_t *mv = obs_properties_create();
	obs_properties_add_int_slider(mv, S_FOLLOW, T("FollowMouse"), 0, 100, 1);
	obs_properties_add_int_slider(mv, S_FOLLOW_SMOOTH, T("FollowSmooth"), 0, 100, 1);
	obs_properties_add_bool(mv, S_MIRROR_EYES, T("MirrorEyes"));
	obs_property_t *pad = obs_properties_add_bool(mv, S_PAD, T("FollowPad"));
	obs_property_t *stick =
		obs_properties_add_list(mv, S_PAD_STICK, T("PadStick"), OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);
	obs_property_list_add_int(stick, T("StickAuto"), 0);
	obs_property_list_add_int(stick, T("StickLeft"), 1);
	obs_property_list_add_int(stick, T("StickRight"), 2);
	obs_property_set_modified_callback(pad, [](obs_properties_t *ps, obs_property_t *, obs_data_t *st) {
		obs_property_set_visible(obs_properties_get(ps, S_PAD_STICK), obs_data_get_bool(st, S_PAD));
		return true;
	});
	obs_properties_add_bool(mv, S_IDLE, T("IdleAnim"));
	obs_properties_add_int_slider(mv, S_IDLE_DELAY, T("IdleDelay"), 0, 120, 1);
	obs_properties_add_bool(mv, S_BLINK, T("AutoBlink"));
	obs_properties_add_bool(mv, S_BREATH, T("AutoBreath"));
	obs_properties_add_group(props, "grp_move", T("GroupMove"), OBS_GROUP_NORMAL, mv);

	// Performance
	obs_properties_t *pf = obs_properties_create();
	obs_property_t *fps = obs_properties_add_list(pf, S_FPS, T("Fps"), OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);
	for (int f : {15, 24, 30, 60})
		obs_property_list_add_int(fps, std::to_string(f).c_str(), f);
	obs_properties_add_int(pf, S_HEIGHT, T("RenderHeight"), 256, 4096, 2);
	obs_property_t *mq = obs_properties_add_list(pf, S_MASKQ, T("MaskQuality"), OBS_COMBO_TYPE_LIST,
						     OBS_COMBO_FORMAT_FLOAT);
	obs_property_list_add_float(mq, T("Low"), 0.25);
	obs_property_list_add_float(mq, T("Medium"), 0.5);
	obs_property_list_add_float(mq, T("High"), 1.0);
	obs_properties_add_group(props, "grp_perf", T("GroupPerf"), OBS_GROUP_NORMAL, pf);

	return props;
}

struct obs_source_info live2d_source_info = [] {
	struct obs_source_info i = {};
	i.id = "l2dtuber_source";
	i.type = OBS_SOURCE_TYPE_INPUT;
	i.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW;
	i.get_name = l2d_get_name;
	i.create = l2d_create;
	i.destroy = l2d_destroy;
	i.update = l2d_update;
	i.get_defaults = l2d_defaults;
	i.get_properties = l2d_properties;
	i.get_width = l2d_width;
	i.get_height = l2d_height;
	i.video_tick = l2d_tick;
	i.video_render = l2d_render;
	i.icon_type = OBS_ICON_TYPE_CUSTOM;
	return i;
}();
