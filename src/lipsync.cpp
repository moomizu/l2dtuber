#include "lipsync.hpp"

#include <algorithm>
#include <cmath>

static const size_t kBlock = 1024;
static const size_t kHop = 512;
static const float kPi = 3.14159265358979f;

void LipSync::SetOptions(float sensitivityDb, float gateDb, bool vowels)
{
	std::lock_guard<std::mutex> g(lock_);
	sensDb_ = sensitivityDb;
	gateDb_ = gateDb;
	vowels_ = vowels;
}

void LipSync::Reset()
{
	std::lock_guard<std::mutex> g(lock_);
	buf_.clear();
	rawVolume_ = 0;
	smooth_ = LipSyncResult();
}

void LipSync::Push(const float *samples, size_t count, unsigned sampleRate)
{
	std::lock_guard<std::mutex> g(lock_);
	buf_.insert(buf_.end(), samples, samples + count);
	while (buf_.size() >= kBlock) {
		ProcessBlock(buf_.data(), sampleRate);
		buf_.erase(buf_.begin(), buf_.begin() + kHop);
	}
	// Never let the buffer grow if something odd happens.
	if (buf_.size() > kBlock * 8)
		buf_.clear();
}

void LipSync::ProcessBlock(const float *block, unsigned sampleRate)
{
	double sum = 0;
	for (size_t i = 0; i < kBlock; i++)
		sum += (double)block[i] * block[i];
	float rms = (float)std::sqrt(sum / kBlock);
	float db = 20.0f * std::log10(std::max(rms, 1e-7f)) + sensDb_;

	// gate .. gate+40 dB  ->  0 .. 1
	float vol = (db - gateDb_) / 40.0f;
	rawVolume_ = std::clamp(vol, 0.0f, 1.0f);

	if (vowels_ && rawVolume_ > 0.02f) {
		float w[5];
		AnalyzeVowel(block, sampleRate, w);
		for (int i = 0; i < 5; i++)
			rawVowel_[i] = w[i];
	} else if (!vowels_) {
		rawVowel_[0] = 1;
		for (int i = 1; i < 5; i++)
			rawVowel_[i] = 0;
	}
}

LipSyncResult LipSync::Get(float dt)
{
	float vol, vw[5];
	{
		std::lock_guard<std::mutex> g(lock_);
		vol = rawVolume_;
		for (int i = 0; i < 5; i++)
			vw[i] = rawVowel_[i];
	}
	// Quick to open, a little slower to close, so it doesn't flicker.
	float attack = 1.0f - std::exp(-dt / 0.035f);
	float release = 1.0f - std::exp(-dt / 0.09f);
	float a = vol > smooth_.volume ? attack : release;
	smooth_.volume += (vol - smooth_.volume) * a;
	float vb = 1.0f - std::exp(-dt / 0.06f);
	for (int i = 0; i < 5; i++)
		smooth_.vowel[i] += (vw[i] - smooth_.vowel[i]) * vb;
	return smooth_;
}

// ---------------------------------------------------------------------------
// Vowel guess from the two lowest resonances of the voice (formants F1, F2).

void LipSync::AnalyzeVowel(const float *block, unsigned sampleRate, float out[5], float *f1Out, float *f2Out)
{
	// Linear prediction (LPC): models the voice as a filter and reads its resonances.
	// 1) downsample to ~12 kHz (box filter is fine for this)
	int dec = std::max(1, (int)std::lround((float)sampleRate / 12000.0f));
	float sr = (float)sampleRate / (float)dec;
	size_t n = kBlock / (size_t)dec;
	std::vector<float> x(n);
	float prev = 0;
	for (size_t i = 0; i < n; i++) {
		float s = 0;
		for (int k = 0; k < dec; k++)
			s += block[i * dec + k];
		s /= (float)dec;
		float e = s - 0.94f * prev; // pre-emphasis
		prev = s;
		x[i] = e * (0.54f - 0.46f * std::cos(2 * kPi * (float)i / (float)(n - 1)));
	}

	// 2) autocorrelation + Levinson-Durbin, order 12
	const int order = 12;
	double r[order + 1];
	for (int k = 0; k <= order; k++) {
		double acc = 0;
		for (size_t i = (size_t)k; i < n; i++)
			acc += (double)x[i] * x[i - k];
		r[k] = acc;
	}
	r[0] *= 1.0001; // tiny bit of noise floor for stability
	double a[order + 1] = {1.0}, tmp[order + 1];
	double err = r[0];
	if (err <= 1e-12) {
		out[0] = 1;
		for (int v = 1; v < 5; v++)
			out[v] = 0;
		return;
	}
	for (int i = 1; i <= order; i++) {
		double acc = r[i];
		for (int j = 1; j < i; j++)
			acc += a[j] * r[i - j];
		double k = -acc / err;
		for (int j = 0; j <= i; j++)
			tmp[j] = a[j];
		for (int j = 1; j < i; j++)
			a[j] = tmp[j] + k * tmp[i - j];
		a[i] = k;
		err *= (1 - k * k);
		if (err <= 0)
			break;
	}

	// 3) spectral envelope 1/|A(f)| from 150 to 3500 Hz, pick the first two peaks
	const float step = 10.0f;
	std::vector<float> env;
	for (float f = 150; f <= 3500; f += step) {
		double w = 2 * 3.14159265358979 * f / sr, re = 0, im = 0;
		for (int j = 0; j <= order; j++) {
			re += a[j] * std::cos(w * j);
			im -= a[j] * std::sin(w * j);
		}
		env.push_back((float)(-std::log(re * re + im * im + 1e-12)));
	}
	std::vector<float> peaks;
	for (size_t i = 1; i + 1 < env.size(); i++)
		if (env[i] > env[i - 1] && env[i] >= env[i + 1])
			peaks.push_back(150 + step * (float)i);
	float f1 = peaks.size() > 0 ? peaks[0] : 500;
	float f2 = peaks.size() > 1 ? peaks[1] : 1500;
	if (f1 < 220 && peaks.size() > 2) { // ignore a very low "voice bar" peak
		f1 = peaks[1];
		f2 = peaks[2];
	}
	if (f1Out)
		*f1Out = f1;
	if (f2Out)
		*f2Out = f2;

	// Typical (F1, F2) for Japanese-style vowels A I U E O: a lower and a higher voice.
	// Each vowel scores as its best match among the two voice types.
	static const float c1[2][5] = {{780, 320, 360, 500, 510}, {920, 380, 420, 580, 580}};
	static const float c2[2][5] = {{1220, 2280, 1320, 1900, 830}, {1460, 2800, 1650, 2280, 980}};
	float l1 = std::log(f1), l2 = std::log(f2);
	float total = 0;
	for (int v = 0; v < 5; v++) {
		float best = 0;
		for (int t = 0; t < 2; t++) {
			float d1 = (l1 - std::log(c1[t][v])) / 0.22f;
			float d2 = (l2 - std::log(c2[t][v])) / 0.18f;
			best = std::max(best, std::exp(-(d1 * d1 + d2 * d2)));
		}
		out[v] = best;
		total += out[v];
	}
	if (total < 1e-6f) {
		out[0] = 1;
		for (int v = 1; v < 5; v++)
			out[v] = 0;
		return;
	}
	for (int v = 0; v < 5; v++)
		out[v] /= total;
}
