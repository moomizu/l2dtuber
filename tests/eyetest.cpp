#include "l2d-model.hpp"
#include "vts-config.hpp"
#include "util-files.hpp"
#include <Model/CubismModel.hpp>
#include <cstdio>
extern "C" void obs_log(int, const char*, ...) {}
int main(int c, char**v){ base_set_log_handler([](int,const char*,va_list,void*){},nullptr); l2d_framework_startup();
 L2DModel m; std::string e; m.Load(v[1],e); VtsConfig cfg=vts_load_config(v[2]);
 if (c>3) { VtsMapping x; x.input="EyeOpenLeft"; x.output=v[3]; x.inLo=0.85f; x.inHi=1; x.outLo=0; x.outHi=1; x.clampIn=true; x.clampOut=true; cfg.mappings.push_back(x); }
 m.SetVtsConfig(cfg); L2DInputs in; in.blink=1; for(int i=0;i<30;i++) m.Update(1/30.f,in);
 auto*M=m.Model(); int L=m.ParamIndex("ParamEyeLOpen");
 printf("eye neutral input=%.2f  ParamEyeLOpen=%.2f (default %.2f, max %.2f)", m.EyeNeutral(), M->GetParameterValue(L), M->GetParameterDefaultValue(L), M->GetParameterMaximumValue(L));
 if(c>3){int s=m.ParamIndex(v[3]); printf("  startle(%s)=%.2f", v[3], M->GetParameterValue(s));} printf("\n");
 in.blink=0; for(int i=0;i<5;i++) m.Update(1/30.f,in); printf("  while blinking: ParamEyeLOpen=%.2f\n", M->GetParameterValue(L)); }
