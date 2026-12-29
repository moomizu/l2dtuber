#include "l2d-model.hpp"
#include "util-files.hpp"
#include "plugin-support.h"

#include <CubismFramework.hpp>
#include <CubismModelSettingJson.hpp>
#include <ICubismAllocator.hpp>
#include <Id/CubismIdManager.hpp>
#include <Model/CubismMoc.hpp>
#include <Model/CubismModel.hpp>
#include <Physics/CubismPhysics.hpp>
#include <Effect/CubismPose.hpp>
#include <Motion/CubismMotion.hpp>
#include <Motion/CubismMotionManager.hpp>

#include <obs-module.h>
#include <util/bmem.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>

using namespace Live2D::Cubism::Framework;

// ---------------------------------------------------------------------------
// Framework start/stop

namespace {

class ObsAllocator : public ICubismAllocator {
public:
	void *Allocate(const csmSizeType size) override { return bmalloc(size); }
	void Deallocate(void *memory) override { bfree(memory); }
	void *AllocateAligned(const csmSizeType size, const csmUint32 alignment) override
	{
		// Over-allocate and stash the original pointer just before the aligned block.
		size_t offset = alignment - 1 + sizeof(void *);
		void *raw = bmalloc(size + offset);
		if (!raw)
			return nullptr;
		uintptr_t aligned = ((uintptr_t)raw + offset) & ~(uintptr_t)(alignment - 1);
		((void **)aligned)[-1] = raw;
		return (void *)aligned;
	}
	void DeallocateAligned(void *alignedMemory) override
	{
		if (alignedMemory)
			bfree(((void **)alignedMemory)[-1]);
	}
};

ObsAllocator g_allocator;
CubismFramework::Option g_option;
bool g_started = false;

void cubism_log(const char *message)
{
	obs_log(LOG_INFO, "[cubism] %s", message);
}

} // namespace

bool l2d_framework_startup()
{
	if (g_started)
		return true;
	g_option.LogFunction = cubism_log;
	g_option.LoggingLevel = CubismFramework::Option::LogLevel_Warning;
	if (!CubismFramework::StartUp(&g_allocator, &g_option))
		return false;
	CubismFramework::Initialize();
	g_started = true;
	return true;
}

void l2d_framework_shutdown()
{
	if (!g_started)
		return;
	CubismFramework::Dispose();
	CubismFramework::CleanUp();
	g_started = false;
}

// ---------------------------------------------------------------------------
// Inputs we can generate (names match VTube Studio's input list)

enum InputId {
	IN_FACE_X,
	IN_FACE_Y,
	IN_FACE_Z,
	IN_EYE_X,
	IN_EYE_Y,
	IN_EYE_OPEN,
	IN_MOUTH_OPEN,
	IN_MOUTH_SMILE,
	IN_MOUTH_FUNNEL,
	IN_MOUTH_PUCKER,
	IN_VOICE_VOLUME,
	IN_VOICE_A,
	IN_VOICE_I,
	IN_VOICE_U,
	IN_VOICE_E,
	IN_VOICE_O,
	IN_VOICE_SILENCE,
	IN_MOUSE_X,
	IN_MOUSE_Y,
};

static int input_id_from_name(const std::string &name)
{
	static const struct {
		const char *name;
		int id;
	} table[] = {
		{"FaceAngleX", IN_FACE_X},
		{"FaceAngleY", IN_FACE_Y},
		{"FaceAngleZ", IN_FACE_Z},
		{"EyeLeftX", IN_EYE_X},
		{"EyeRightX", IN_EYE_X},
		{"EyeLeftY", IN_EYE_Y},
		{"EyeRightY", IN_EYE_Y},
		{"EyeOpenLeft", IN_EYE_OPEN},
		{"EyeOpenRight", IN_EYE_OPEN},
		{"MouthOpen", IN_MOUTH_OPEN},
		{"JawOpen", IN_MOUTH_OPEN},
		{"VoiceVolumePlusMouthOpen", IN_MOUTH_OPEN},
		{"MouthSmile", IN_MOUTH_SMILE},
		{"VoiceFrequencyPlusMouthSmile", IN_MOUTH_SMILE},
		{"MouthFunnel", IN_MOUTH_FUNNEL},
		{"MouthPucker", IN_MOUTH_PUCKER},
		{"VoiceVolume", IN_VOICE_VOLUME},
		{"VoiceA", IN_VOICE_A},
		{"VoiceI", IN_VOICE_I},
		{"VoiceU", IN_VOICE_U},
		{"VoiceE", IN_VOICE_E},
		{"VoiceO", IN_VOICE_O},
		{"VoiceSilence", IN_VOICE_SILENCE},
		{"MousePositionX", IN_MOUSE_X},
		{"MousePositionY", IN_MOUSE_Y},
	};
	for (const auto &t : table)
		if (name == t.name)
			return t.id;
	return -1;
}

float L2DModel::InputValue(int id, const L2DInputs &in) const
{
	switch (id) {
	case IN_FACE_X:
		return in.faceX;
	case IN_FACE_Y:
		return in.faceY;
	case IN_FACE_Z:
		return in.faceZ;
	case IN_EYE_X:
		return in.eyeX;
	case IN_EYE_Y:
		return in.eyeY;
	case IN_EYE_OPEN:
		return eyeNeutral_ * in.blink;
	case IN_MOUTH_OPEN:
		return in.mouthOpen;
	case IN_MOUTH_SMILE:
		return in.mouthSmile;
	case IN_MOUTH_FUNNEL:
		return in.mouthFunnel;
	case IN_MOUTH_PUCKER:
		return in.mouthPucker;
	case IN_VOICE_VOLUME:
		return in.volume;
	case IN_VOICE_A:
	case IN_VOICE_I:
	case IN_VOICE_U:
	case IN_VOICE_E:
	case IN_VOICE_O:
		return in.vowel[id - IN_VOICE_A];
	case IN_VOICE_SILENCE:
		return 1.0f - std::min(1.0f, in.volume);
	case IN_MOUSE_X:
		return in.mouseX;
	case IN_MOUSE_Y:
		return in.mouseY;
	}
	return 0.0f;
}

// Parameter ids every model is expected to use for "live" movement. These are never
// frozen by a snapshot, because a snapshot would otherwise lock the head/eyes/mouth
// in whatever pose VTS had at that moment.
static const char *k_liveParams[] = {
	"ParamAngleX",     "ParamAngleY",     "ParamAngleZ",      "ParamBodyAngleX", "ParamBodyAngleY",
	"ParamBodyAngleZ", "ParamEyeBallX",   "ParamEyeBallY",    "ParamEyeLOpen",   "ParamEyeROpen",
	"ParamMouthOpenY", "ParamMouthForm",  "ParamBreath",      "PARAM_ANGLE_X",   "PARAM_ANGLE_Y",
	"PARAM_ANGLE_Z",   "PARAM_BODY_ANGLE_X", "PARAM_EYE_BALL_X", "PARAM_EYE_BALL_Y", "PARAM_EYE_L_OPEN",
	"PARAM_EYE_R_OPEN", "PARAM_MOUTH_OPEN_Y", "PARAM_MOUTH_FORM", "PARAM_BREATH",
};

static const char *k_vowelNames[5][3] = {
	{"ParamA", "PARAM_A", "ParamMouthA"}, {"ParamI", "PARAM_I", "ParamMouthI"},
	{"ParamU", "PARAM_U", "ParamMouthU"}, {"ParamE", "PARAM_E", "ParamMouthE"},
	{"ParamO", "PARAM_O", "ParamMouthO"},
};

// ---------------------------------------------------------------------------

L2DModel::~L2DModel()
{
	Release();
}

void L2DModel::Release()
{
	ReleaseIdle();
	if (pose_)
		CubismPose::Delete(pose_);
	if (physics_)
		CubismPhysics::Delete(physics_);
	if (moc_ && model_)
		moc_->DeleteModel(model_);
	if (moc_)
		CubismMoc::Delete(moc_);
	pose_ = nullptr;
	physics_ = nullptr;
	model_ = nullptr;
	moc_ = nullptr;
}

int L2DModel::ParamIndex(const std::string &id) const
{
	auto it = paramIndex_.find(id);
	return it == paramIndex_.end() ? -1 : it->second;
}

static void collect_ids_from_json_array(obs_data_t *root, const char *arrayKey, const char *subArray,
					const char *idKey, std::vector<std::string> &out)
{
	// For physics3.json: PhysicsSettings[].Output[].Destination.Id
	obs_data_array_t *arr = obs_data_get_array(root, arrayKey);
	size_t n = arr ? obs_data_array_count(arr) : 0;
	for (size_t i = 0; i < n; i++) {
		obs_data_t *item = obs_data_array_item(arr, i);
		obs_data_array_t *sub = obs_data_get_array(item, subArray);
		size_t m = sub ? obs_data_array_count(sub) : 0;
		for (size_t j = 0; j < m; j++) {
			obs_data_t *o = obs_data_array_item(sub, j);
			obs_data_t *dest = obs_data_get_obj(o, "Destination");
			if (dest) {
				const char *id = obs_data_get_string(dest, idKey);
				if (id && *id)
					out.push_back(id);
				obs_data_release(dest);
			}
			obs_data_release(o);
		}
		obs_data_array_release(sub);
		obs_data_release(item);
	}
	obs_data_array_release(arr);
}

bool L2DModel::Load(const std::string &model3Path, std::string &error)
{
	Release();
	path_ = normalize_slashes(model3Path);
	dir_ = dir_of(path_);

	std::vector<unsigned char> settingBytes;
	if (!read_file_bytes(path_, settingBytes)) {
		error = "Couldn't open the model file.";
		return false;
	}
	CubismModelSettingJson setting(settingBytes.data(), (csmSizeInt)settingBytes.size());

	const char *mocName = setting.GetModelFileName();
	if (!mocName || !*mocName || !read_file_bytes(join_path(dir_, mocName), mocBytes_)) {
		error = "Couldn't open the .moc3 file listed in the model.";
		return false;
	}
	moc_ = CubismMoc::Create(mocBytes_.data(), (csmSizeInt)mocBytes_.size(), true);
	if (!moc_) {
		error = "The .moc3 file is broken or made with a newer Live2D version than this plugin supports.";
		return false;
	}
	model_ = moc_->CreateModel();
	if (!model_) {
		error = "Live2D couldn't create the model.";
		Release();
		return false;
	}

	// Parameter lookup
	paramIndex_.clear();
	paramDefaults_.clear();
	for (int i = 0; i < model_->GetParameterCount(); i++) {
		paramIndex_[model_->GetParameterId(i)->GetString().GetRawString()] = i;
		paramDefaults_.push_back(model_->GetParameterDefaultValue(i));
	}

	// Textures
	textures_.clear();
	for (int i = 0; i < setting.GetTextureCount(); i++) {
		const char *t = setting.GetTextureFileName(i);
		textures_.push_back(t && *t ? join_path(dir_, t) : std::string());
	}

	// Physics (+ which params it writes, so snapshots never freeze them)
	physicsOutputs_.clear();
	const char *physName = setting.GetPhysicsFileName();
	if (physName && *physName) {
		std::string pp = join_path(dir_, physName);
		std::vector<unsigned char> b;
		if (read_file_bytes(pp, b))
			physics_ = CubismPhysics::Create(b.data(), (csmSizeInt)b.size());
		if (obs_data_t *pj = load_json_file(pp)) {
			std::vector<std::string> ids;
			collect_ids_from_json_array(pj, "PhysicsSettings", "Output", "Id", ids);
			for (const auto &id : ids)
				if (ParamIndex(id) >= 0)
					physicsOutputs_.insert(ParamIndex(id));
			obs_data_release(pj);
		}
	}

	// Pose (part groups that switch between each other, e.g. arm A / arm B)
	const char *poseName = setting.GetPoseFileName();
	if (poseName && *poseName) {
		std::vector<unsigned char> b;
		if (read_file_bytes(join_path(dir_, poseName), b))
			pose_ = CubismPose::Create(b.data(), (csmSizeInt)b.size());
	}

	blinkParams_.clear();
	lipParams_.clear();
	for (int i = 0; i < setting.GetEyeBlinkParameterCount(); i++) {
		int p = ParamIndex(setting.GetEyeBlinkParameterId(i)->GetString().GetRawString());
		if (p >= 0)
			blinkParams_.insert(p);
	}
	for (int i = 0; i < setting.GetLipSyncParameterCount(); i++) {
		int p = ParamIndex(setting.GetLipSyncParameterId(i)->GetString().GetRawString());
		if (p >= 0)
			lipParams_.insert(p);
	}

	exprList_.clear();
	for (int i = 0; i < setting.GetExpressionCount(); i++) {
		const char *n = setting.GetExpressionName(i);
		const char *f = setting.GetExpressionFileName(i);
		if (f && *f)
			exprList_.push_back({n ? n : "", join_path(dir_, f)});
	}
	exprFiles_.clear();
	find_files(dir_, ".exp3.json", exprFiles_);

	// The model's own "Idle" motion, used when VTS hasn't set an idle animation.
	idleFallback_.clear();
	for (int g = 0; g < setting.GetMotionGroupCount() && idleFallback_.empty(); g++) {
		const char *group = setting.GetMotionGroupName(g);
		if (group && to_lower(group) == "idle" && setting.GetMotionCount(group) > 0) {
			const char *f = setting.GetMotionFileName(group, 0);
			if (f && *f)
				idleFallback_ = join_path(dir_, f);
		}
	}

	vowelParams_.assign(5, -1);
	for (int v = 0; v < 5; v++)
		for (const char *name : k_vowelNames[v])
			if (vowelParams_[v] < 0)
				vowelParams_[v] = ParamIndex(name);

	model_->SaveParameters(); // defaults; restored at the start of every update

	if (physics_) {
		physics_->Stabilization(model_);
		model_->LoadParameters();
	}
	model_->Update();

	LoadIdleAnimation();
	BuildMappings();
	BuildActiveExpressions();
	BuildFrozen();
	time_ = 0;
	return true;
}

// ---------------------------------------------------------------------------
// Idle animation

std::string L2DModel::FindIdleAnimation() const
{
	if (!cfg_.idleAnim.empty()) {
		std::string p = join_path(dir_, cfg_.idleAnim);
		if (file_mtime(p) != 0)
			return p;
		std::vector<std::string> motions; // VTS sometimes stores just the file name
		find_files(dir_, ".motion3.json", motions);
		for (const auto &f : motions)
			if (same_name_nocase(f, cfg_.idleAnim))
				return f;
	}
	return idleFallback_;
}

void L2DModel::ReleaseIdle()
{
	if (motionMgr_) {
		motionMgr_->StopAllMotions();
		delete motionMgr_;
	}
	if (idleMotion_)
		ACubismMotion::Delete(idleMotion_);
	motionMgr_ = nullptr;
	idleMotion_ = nullptr;
	idleLoadedPath_.clear();
	idleParamList_.clear();
	idlePartCurves_.clear();
	idleAnimParams_.clear();
}

void L2DModel::RestartIdle()
{
	if (!motionMgr_ || !idleMotion_)
		return;
	motionMgr_->StopAllMotions();
	motionMgr_->StartMotionPriority(idleMotion_, false, 1);
}

void L2DModel::LoadIdleAnimation()
{
	std::string path = FindIdleAnimation();
	if (path == idleLoadedPath_ && (idleMotion_ || path.empty()))
		return;
	ReleaseIdle();
	if (path.empty() || !model_)
		return;

	std::vector<unsigned char> bytes;
	if (!read_file_bytes(path, bytes))
		return;
	idleMotion_ = CubismMotion::Create(bytes.data(), (csmSizeInt)bytes.size());
	if (!idleMotion_)
		return;
	// We do the fading ourselves (smooth glide in/out), so the motion itself plays at full strength.
	idleMotion_->SetLoop(true);
	idleMotion_->SetLoopFadeIn(false);
	idleMotion_->SetFadeInTime(0.0f);
	idleMotion_->SetFadeOutTime(0.0f);
	motionMgr_ = new CubismMotionManager();
	// Some motions contain event markers; Live2D crashes if nobody listens for them.
	motionMgr_->SetEventCallback([](const CubismMotionQueueManager *, const csmString &, void *) {}, nullptr);
	idleLoadedPath_ = path;

	if (obs_data_t *mj = load_json_file(path)) {
		obs_data_array_t *curves = obs_data_get_array(mj, "Curves");
		size_t n = curves ? obs_data_array_count(curves) : 0;
		for (size_t i = 0; i < n; i++) {
			obs_data_t *c = obs_data_array_item(curves, i);
			const char *target = obs_data_get_string(c, "Target");
			const char *id = obs_data_get_string(c, "Id");
			if (strcmp(target, "Parameter") == 0) {
				int p = ParamIndex(id);
				if (p >= 0 && !idleAnimParams_.count(p)) {
					idleAnimParams_.insert(p);
					idleParamList_.push_back(p);
				}
			} else if (strcmp(target, "PartOpacity") == 0 && id && *id) {
				// Live2D writes these to a hidden value named after the part; normally the
				// model's pose file turns that into visibility. Without one, we do it.
				for (int part = 0; part < model_->GetPartCount(); part++) {
					if (strcmp(model_->GetPartId(part)->GetString().GetRawString(), id) == 0) {
						int hidden = model_->GetParameterIndex(CubismFramework::GetIdManager()->GetId(id));
						idlePartCurves_.push_back({hidden, part});
						break;
					}
				}
			}
			obs_data_release(c);
		}
		obs_data_array_release(curves);
		obs_data_release(mj);
	}
	idleBase_.assign(idleParamList_.size(), 0.0f);
	idleAtStart_ = false;
	RestartIdle();
	idleAtStart_ = true;
}

void L2DModel::SetVtsConfig(const VtsConfig &cfg)
{
	cfg_ = cfg;
	if (!model_)
		return;

	// Idle animation (VTS's, or the model's own). Its params are also kept out of snapshots.
	LoadIdleAnimation();

	// Colour edits per drawable
	colorList_.clear();
	drawableColors_.assign(model_->GetDrawableCount(), -1);
	if (!cfg_.colors.empty()) {
		for (int i = 0; i < model_->GetDrawableCount(); i++) {
			auto it = cfg_.colors.find(model_->GetDrawableId(i)->GetString().GetRawString());
			if (it != cfg_.colors.end()) {
				drawableColors_[i] = (int)colorList_.size();
				colorList_.push_back(it->second);
			}
		}
	}

	BuildMappings();
	BuildActiveExpressions();
	BuildFrozen();
}

void L2DModel::SetSnapshot(const VtsSnapshot &snap)
{
	snap_ = snap;
	if (!model_)
		return;
	BuildActiveExpressions();
	BuildFrozen();
}

void L2DModel::BuildMappings()
{
	mappings_.clear();
	if (!model_)
		return;

	std::vector<VtsMapping> src = cfg_.mappings;
	if (src.empty()) {
		// No VTS settings next to the model: use the standard Live2D parameter names.
		auto add = [&](const char *input, const char *out, float il, float ih, float ol, float oh, float smooth,
			       bool breath = false) {
			VtsMapping m;
			m.input = input;
			m.output = out;
			m.inLo = il;
			m.inHi = ih;
			m.outLo = ol;
			m.outHi = oh;
			m.smoothing = smooth;
			m.useBreath = breath;
			src.push_back(m);
		};
		add("FaceAngleX", "ParamAngleX", -30, 30, -30, 30, 10);
		add("FaceAngleY", "ParamAngleY", -30, 30, -30, 30, 10);
		add("FaceAngleZ", "ParamAngleZ", -30, 30, -30, 30, 10);
		add("FaceAngleX", "ParamBodyAngleX", -30, 30, -10, 10, 20);
		add("EyeRightX", "ParamEyeBallX", -1, 1, -1, 1, 5);
		add("EyeRightY", "ParamEyeBallY", -1, 1, -1, 1, 5);
		add("", "ParamBreath", 0, 1, 0, 1, 0, true);
		add("MouthSmile", "ParamMouthForm", 0, 1, -1, 1, 5);
		add("FaceAngleX", "PARAM_ANGLE_X", -30, 30, -30, 30, 10);
		add("FaceAngleY", "PARAM_ANGLE_Y", -30, 30, -30, 30, 10);
		add("FaceAngleZ", "PARAM_ANGLE_Z", -30, 30, -30, 30, 10);
		add("FaceAngleX", "PARAM_BODY_ANGLE_X", -30, 30, -10, 10, 20);
		add("EyeRightX", "PARAM_EYE_BALL_X", -1, 1, -1, 1, 5);
		add("EyeRightY", "PARAM_EYE_BALL_Y", -1, 1, -1, 1, 5);
		add("", "PARAM_BREATH", 0, 1, 0, 1, 0, true);
		add("MouthSmile", "PARAM_MOUTH_FORM", 0, 1, -1, 1, 5);
		// Blink + mouth use the model's own groups (falls back to the usual names).
		std::set<int> blink = blinkParams_, lip = lipParams_;
		for (const char *n : {"ParamEyeLOpen", "ParamEyeROpen", "PARAM_EYE_L_OPEN", "PARAM_EYE_R_OPEN"})
			if (blink.empty() && ParamIndex(n) >= 0)
				add("EyeOpenLeft", n, 0, 1, 0, 1, 0);
		for (int p : blink)
			add("EyeOpenLeft", model_->GetParameterId(p)->GetString().GetRawString(), 0, 1, 0, 1, 0);
		for (const char *n : {"ParamMouthOpenY", "PARAM_MOUTH_OPEN_Y"})
			if (lip.empty() && ParamIndex(n) >= 0)
				add("MouthOpen", n, 0, 1, 0, 1, 0);
		for (int p : lip)
			add("MouthOpen", model_->GetParameterId(p)->GetString().GetRawString(), 0, 1, 0, 1, 0);
	}

	std::set<int> used;
	for (const VtsMapping &m : src) {
		int p = ParamIndex(m.output);
		if (p < 0 || used.count(p))
			continue;
		int in = m.input.empty() ? -1 : input_id_from_name(m.input);
		// Only drive params we can actually generate something for.
		if (in < 0 && !m.useBreath && !m.useBlink)
			continue;
		used.insert(p);
		Mapping mm;
		mm.m = m;
		mm.param = p;
		mm.inputId = in;
		mappings_.push_back(mm);
	}
	ComputeEyeNeutral();
}

// With face tracking, relaxed open eyes are well below 100% "eye open"; 100% means wide
// eyes, and many models show a surprised/startled look there. So instead of feeding 1.0 we
// find the highest eye-open input where:
//  * the main eye params (blink group / ParamEyeL/ROpen) don't go past their normal value, and
//  * anything else driven by eye openness (startled eyes, etc.) is still at its normal value.
void L2DModel::ComputeEyeNeutral()
{
	eyeNeutral_ = 1.0f;
	std::set<int> mainEye = blinkParams_;
	for (const char *n : {"ParamEyeLOpen", "ParamEyeROpen", "PARAM_EYE_L_OPEN", "PARAM_EYE_R_OPEN"})
		if (ParamIndex(n) >= 0)
			mainEye.insert(ParamIndex(n));

	for (const Mapping &mp : mappings_) {
		if (mp.inputId != IN_EYE_OPEN)
			continue;
		const VtsMapping &m = mp.m;
		float d = paramDefaults_[mp.param];
		float span = m.outHi - m.outLo, ispan = m.inHi - m.inLo;
		if (std::fabs(span) < 1e-6f || std::fabs(ispan) < 1e-6f)
			continue;
		float t = (d - m.outLo) / span; // where the param's normal value sits in the output range
		if (mainEye.count(mp.param)) {
			// Main eye: "normal open" is the param default (usually 1). Only limit if it sits
			// inside the range (e.g. 0..1 -> 0..1.9 means 1.9 is wide-eyed).
			if (t > 0.02f && t < 0.98f)
				eyeNeutral_ = std::min(eyeNeutral_, m.inLo + t * ispan);
		} else {
			// Something else (startled eyes...). Stay where it's still at its normal value.
			float bound;
			if (t <= 0.02f) // normal value at the low end: anything up to the low input is fine
				bound = ispan > 0 ? m.inLo : m.inHi;
			else if (t >= 0.98f)
				bound = ispan > 0 ? 1.0f : m.inLo;
			else
				bound = m.inLo + t * ispan;
			eyeNeutral_ = std::min(eyeNeutral_, bound);
		}
	}
	eyeNeutral_ = std::clamp(eyeNeutral_, 0.3f, 1.0f); // never leave the eyes half shut
}

void L2DModel::BuildFrozen()
{
	frozen_.clear();
	if (!model_ || !snap_.valid)
		return;

	std::set<int> live;
	for (const char *n : k_liveParams)
		if (ParamIndex(n) >= 0)
			live.insert(ParamIndex(n));
	// Anything VTS drives from tracking / auto-blink / auto-breath.
	for (const VtsMapping &m : cfg_.mappings) {
		int p = ParamIndex(m.output);
		if (p >= 0 && (!m.input.empty() || m.useBlink || m.useBreath))
			live.insert(p);
	}
	for (const Mapping &m : mappings_)
		live.insert(m.param);
	live.insert(physicsOutputs_.begin(), physicsOutputs_.end());
	live.insert(blinkParams_.begin(), blinkParams_.end());
	live.insert(lipParams_.begin(), lipParams_.end());
	live.insert(idleAnimParams_.begin(), idleAnimParams_.end());
	for (int v : vowelParams_)
		if (v >= 0)
			live.insert(v);
	// Toggles are re-applied from their files, so don't also copy their result.
	for (const Expression &e : active_)
		for (const ExprParam &ep : e.params)
			live.insert(ep.param);

	for (const auto &kv : snap_.params) {
		int p = ParamIndex(kv.first);
		if (p < 0 || live.count(p))
			continue;
		// Unchanged from default -> nothing to copy.
		if (std::fabs(kv.second - paramDefaults_[p]) < 1e-4f)
			continue;
		frozen_.push_back({p, kv.second});
	}
}

std::string L2DModel::FindExpressionFile(const std::string &file)
{
	std::string want = normalize_slashes(file);
	// 1) exact relative path
	std::string direct = join_path(dir_, want);
	if (file_mtime(direct) != 0)
		return direct;
	// 2) model3 expression list by file or name
	for (const auto &e : exprList_)
		if (same_name_nocase(e.second, want) || e.first == file)
			return e.second;
	// 3) any exp3 in the folder with that name
	for (const auto &f : exprFiles_)
		if (same_name_nocase(f, want))
			return f;
	return "";
}

bool L2DModel::LoadExpression(const std::string &file, Expression &out)
{
	std::string path = FindExpressionFile(file);
	if (path.empty())
		return false;
	obs_data_t *d = load_json_file(path);
	if (!d)
		return false;
	out.file = file;
	out.params.clear();
	obs_data_array_t *ps = obs_data_get_array(d, "Parameters");
	size_t n = ps ? obs_data_array_count(ps) : 0;
	for (size_t i = 0; i < n; i++) {
		obs_data_t *p = obs_data_array_item(ps, i);
		int idx = ParamIndex(obs_data_get_string(p, "Id"));
		if (idx >= 0) {
			ExprParam ep;
			ep.param = idx;
			ep.value = (float)obs_data_get_double(p, "Value");
			std::string blend = obs_data_get_string(p, "Blend");
			ep.blend = blend == "Multiply" ? 1 : blend == "Overwrite" ? 2 : 0;
			out.params.push_back(ep);
		}
		obs_data_release(p);
	}
	obs_data_array_release(ps);
	obs_data_release(d);
	return true;
}

void L2DModel::BuildActiveExpressions()
{
	active_.clear();
	missingExpr_.clear();
	if (!model_)
		return;
	const std::vector<std::string> &files = snap_.valid ? snap_.expressions : cfg_.savedExpressions;
	for (const auto &f : files) {
		Expression e;
		if (LoadExpression(f, e))
			active_.push_back(e);
		else
			missingExpr_.push_back(f);
	}
}

void L2DModel::Update(float dt, const L2DInputs &in)
{
	if (!model_)
		return;
	if (dt <= 0)
		dt = 1.0f / 30.0f;
	if (dt > 0.25f)
		dt = 0.25f;
	time_ += dt;

	model_->LoadParameters(); // back to defaults

	// 1) Customisation copied from VTS
	for (const auto &f : frozen_)
		model_->SetParameterValue(f.first, f.second);

	// 2) Our "virtual tracking" through the model's VTS parameter mappings
	for (Mapping &mp : mappings_) {
		const VtsMapping &m = mp.m;
		float out;
		if (m.useBreath) {
			out = m.outLo + (m.outHi - m.outLo) * in.breath;
		} else {
			float v = mp.inputId >= 0 ? InputValue(mp.inputId, in) : m.inHi;
			float span = m.inHi - m.inLo;
			float t = std::fabs(span) < 1e-6f ? 0.0f : (v - m.inLo) / span;
			if (m.clampIn)
				t = std::clamp(t, 0.0f, 1.0f);
			out = m.outLo + (m.outHi - m.outLo) * t;
			if (m.useBlink && mp.inputId != IN_EYE_OPEN)
				out *= in.blink;
		}
		if (m.clampOut) {
			float lo = std::min(m.outLo, m.outHi), hi = std::max(m.outLo, m.outHi);
			out = std::clamp(out, lo, hi);
		}
		// VTS-style smoothing (0 = none, 100 = very slow)
		float k = std::clamp(m.smoothing / 100.0f, 0.0f, 1.0f) * 0.92f;
		if (mp.hasValue && k > 0.0f) {
			float a = 1.0f - std::pow(k, dt * 60.0f);
			mp.value += (out - mp.value) * a;
		} else {
			mp.value = out;
			mp.hasValue = true;
		}
		model_->SetParameterValue(mp.param, mp.value);
	}

	// 2b) Idle animation, faded in/out by in.idleWeight. Parts it shows/hides (e.g. a model's
	// spare arms) always follow the animation's first frame while idle is off.
	if (motionMgr_ && idleMotion_) {
		for (size_t i = 0; i < idleParamList_.size(); i++)
			idleBase_[i] = model_->GetParameterValue(idleParamList_[i]);
		float w = std::clamp(in.idleWeight, 0.0f, 1.0f);
		if (w <= 0.0f) {
			if (!idleAtStart_) {
				RestartIdle(); // next time it begins from the start
				idleAtStart_ = true;
			}
			motionMgr_->UpdateMotion(model_, 0.0f);
		} else {
			idleAtStart_ = false;
			motionMgr_->UpdateMotion(model_, dt);
		}
		for (size_t i = 0; i < idleParamList_.size(); i++) {
			int p = idleParamList_[i];
			float anim = model_->GetParameterValue(p);
			model_->SetParameterValue(p, idleBase_[i] + (anim - idleBase_[i]) * w);
		}
		if (!pose_)
			for (const auto &pc : idlePartCurves_)
				model_->SetPartOpacity(pc.second, std::clamp(model_->GetParameterValue(pc.first), 0.0f, 1.0f));
	}

	// 3) Vowel parameters, if the model has them and VTS doesn't already drive them
	for (int v = 0; v < 5; v++) {
		int p = vowelParams_[v];
		if (p < 0)
			continue;
		bool mapped = false;
		for (const Mapping &mp : mappings_)
			if (mp.param == p)
				mapped = true;
		if (!mapped)
			model_->SetParameterValue(p, in.vowel[v]);
	}

	// 4) Active expressions (toggles) on top, the same way VTS layers them
	for (const Expression &e : active_) {
		for (const ExprParam &ep : e.params) {
			switch (ep.blend) {
			case 0:
				model_->AddParameterValue(ep.param, ep.value);
				break;
			case 1:
				model_->MultiplyParameterValue(ep.param, ep.value);
				break;
			default:
				model_->SetParameterValue(ep.param, ep.value);
				break;
			}
		}
	}

	if (pose_)
		pose_->UpdateParameters(model_, dt);
	if (physics_ && cfg_.physicsOn)
		physics_->Evaluate(model_, dt);

	model_->Update();
}
