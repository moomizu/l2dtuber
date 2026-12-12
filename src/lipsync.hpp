// Turns microphone audio into "how open is the mouth" + "which vowel is it".
#pragma once

#include <mutex>
#include <vector>

struct LipSyncResult {
	float volume = 0;                      // 0..1, after sensitivity + noise gate
	float vowel[5] = {0, 0, 0, 0, 0};      // A I U E O weights (sum to 1 while talking)
};

class LipSync {
public:
	// sensitivity: extra gain in dB (0..40). gate: below this loudness (dBFS) the mouth stays shut.
	void SetOptions(float sensitivityDb, float gateDb, bool vowels);

	// Audio thread: mono float samples.
	void Push(const float *samples, size_t count, unsigned sampleRate);

	// Video thread: latest result, with smooth attack/release applied over `dt` seconds.
	LipSyncResult Get(float dt);

	void Reset();

	// Exposed for tests: classify one block (1024 samples) -> vowel weights.
	static void AnalyzeVowel(const float *block, unsigned sampleRate, float outWeights[5], float *f1 = nullptr,
				 float *f2 = nullptr);

private:
	void ProcessBlock(const float *block, unsigned sampleRate);

	std::mutex lock_;
	std::vector<float> buf_;
	float sensDb_ = 10, gateDb_ = -50;
	bool vowels_ = true;

	// written by the audio thread
	float rawVolume_ = 0;
	float rawVowel_[5] = {1, 0, 0, 0, 0};

	// smoothed (video thread)
	LipSyncResult smooth_;
};
