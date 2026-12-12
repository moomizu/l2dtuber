// One loaded Live2D model plus everything that moves it (no drawing in here).
#pragma once

#include "vts-config.hpp"

#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace Live2D { namespace Cubism { namespace Framework {
class CubismMoc;
class CubismModel;
class CubismPhysics;
class CubismPose;
}}}

bool l2d_framework_startup();
void l2d_framework_shutdown();

// The "virtual face tracking" values we generate (same names VTS uses for its inputs).
struct L2DInputs {
	float faceX = 0, faceY = 0, faceZ = 0; // head angles, degrees
	float eyeX = 0, eyeY = 0;              // where the eyes look, -1..1
	float blink = 1;                       // 1 = eyes open, 0 = closed
	float breath = 0.5f;                   // 0..1 breathing wave
	float mouthOpen = 0;                   // 0..1
	float mouthSmile = 0.5f;               // 0..1, 0.5 = neutral
	float mouthFunnel = 0, mouthPucker = 0; // 0..1 (from vowels)
	float vowel[5] = {0, 0, 0, 0, 0};      // A I U E O, 0..1 (already scaled by loudness)
	float volume = 0;                      // mic loudness 0..1
	float mouseX = 0, mouseY = 0;          // cursor, -1..1 (right / up = +)
};

class L2DModel {
public:
	L2DModel() = default;
	~L2DModel();
	L2DModel(const L2DModel &) = delete;
	L2DModel &operator=(const L2DModel &) = delete;

	bool Load(const std::string &model3Path, std::string &error);

	// Applies VTS settings / snapshot. Safe to call any time after Load.
	void SetVtsConfig(const VtsConfig &cfg);
	void SetSnapshot(const VtsSnapshot &snap);

	void Update(float dt, const L2DInputs &in);

	Live2D::Cubism::Framework::CubismModel *Model() const { return model_; }
	const std::vector<std::string> &TexturePaths() const { return textures_; }
	const std::string &ModelDir() const { return dir_; }
	const std::string &Model3Path() const { return path_; }
	const VtsConfig &Config() const { return cfg_; }

	// VTS colour edit for a drawable, or nullptr if none.
	const VtsMeshColor *DrawableColor(int drawableIndex) const
	{
		if (drawableIndex < 0 || drawableIndex >= (int)drawableColors_.size())
			return nullptr;
		int c = drawableColors_[drawableIndex];
		return c < 0 ? nullptr : &colorList_[c];
	}

	// Info for the status line in OBS.
	int ActiveExpressionCount() const { return (int)active_.size(); }
	int FrozenParamCount() const { return (int)frozen_.size(); }
	std::vector<std::string> MissingExpressions() const { return missingExpr_; }

	int ParamIndex(const std::string &id) const;

private:
	struct Mapping {
		VtsMapping m;
		int param = -1;
		int inputId = -1; // which of our inputs feeds it (-1 = none)
		float value = 0;
		bool hasValue = false;
	};
	struct ExprParam {
		int param;
		float value;
		int blend; // 0 add, 1 multiply, 2 overwrite
	};
	struct Expression {
		std::string file;
		std::vector<ExprParam> params;
	};

	void Release();
	void BuildMappings();
	void BuildFrozen();
	void BuildActiveExpressions();
	bool LoadExpression(const std::string &file, Expression &out);
	std::string FindExpressionFile(const std::string &file);
	float InputValue(int inputId, const L2DInputs &in) const;

	std::string path_, dir_;
	std::vector<unsigned char> mocBytes_;
	Live2D::Cubism::Framework::CubismMoc *moc_ = nullptr;
	Live2D::Cubism::Framework::CubismModel *model_ = nullptr;
	Live2D::Cubism::Framework::CubismPhysics *physics_ = nullptr;
	Live2D::Cubism::Framework::CubismPose *pose_ = nullptr;

	std::vector<std::string> textures_;
	std::unordered_map<std::string, int> paramIndex_;
	std::vector<float> paramDefaults_;
	std::set<int> physicsOutputs_, blinkParams_, lipParams_, idleAnimParams_;
	std::vector<std::pair<std::string, std::string>> exprList_; // model3 expressions (name, file)
	std::vector<std::string> exprFiles_;                        // all exp3 files in the folder
	std::vector<int> vowelParams_;                              // A I U E O direct params (-1 if none)

	VtsConfig cfg_;
	VtsSnapshot snap_;
	std::vector<Mapping> mappings_;
	std::vector<std::pair<int, float>> frozen_;
	std::vector<Expression> active_;
	std::vector<std::string> missingExpr_;
	std::vector<VtsMeshColor> colorList_;
	std::vector<int> drawableColors_;
	float time_ = 0;
};
