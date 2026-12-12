#include "lipsync.hpp"
#include <cmath>
#include <cstdio>
#include <vector>
// simple formant synth: impulse train -> cascade of resonators
static std::vector<float> synth(float f0, float F1, float F2, float F3, unsigned sr, size_t n){
  std::vector<float> x(n,0); float period=sr/f0; for(float t=0;t<n;t+=period) x[(size_t)t]=1;
  auto res=[&](std::vector<float>&s,float F,float bw){ float r=std::exp(-M_PI*bw/sr), th=2*M_PI*F/sr;
    float a1=2*r*std::cos(th), a2=-r*r; float y1=0,y2=0; for(auto&v:s){float y=v+a1*y1+a2*y2;y2=y1;y1=y;v=y;} };
  res(x,F1,80);res(x,F2,100);res(x,F3,150);
  float m=0; for(float v:x) m=std::max(m,std::fabs(v)); for(auto&v:x) v=v/m*0.3f; return x; }
int main(){
  const char* names="AIUEO"; unsigned sr=48000; int ok=0,total=0;
  float male[5][2]={{800,1200},{300,2300},{350,1300},{500,1900},{500,800}};
  float fem[5][2]={{900,1450},{350,2700},{400,1600},{560,2250},{560,950}};
  for(int set=0;set<2;set++) for(float f0: {set?210.f:115.f, set?250.f:140.f}) for(int v=0;v<5;v++){
    auto&F=(set?fem:male)[v]; auto s=synth(f0,F[0],F[1],2800,sr,4096);
    float w[5],f1,f2; LipSync::AnalyzeVowel(s.data()+2048,sr,w,&f1,&f2);
    int best=0; for(int i=1;i<5;i++) if(w[i]>w[best]) best=i;
    total++; ok+= best==v;
    printf("%s f0=%3.0f want %c got %c  F1=%4.0f F2=%4.0f  [%.2f %.2f %.2f %.2f %.2f]\n", set?"F":"M", f0, names[v], names[best], f1,f2,w[0],w[1],w[2],w[3],w[4]);
  }
  printf("correct %d/%d\n",ok,total);
  // loudness test
  LipSync ls; ls.SetOptions(10,-50,true); std::vector<float> quiet(4800,0.0005f), loud=synth(120,800,1200,2800,sr,4800);
  ls.Push(quiet.data(),quiet.size(),sr); auto r1=ls.Get(0.5f); ls.Push(loud.data(),loud.size(),sr); auto r2=ls.Get(0.5f);
  printf("quiet vol %.2f  loud vol %.2f\n", r1.volume, r2.volume);
}
