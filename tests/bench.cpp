#include "l2d-model.hpp"
#include "vts-config.hpp"
#include "util-files.hpp"
#include <obs.h>
#include <chrono>
#include <cstdio>
#include <cmath>
#include <Model/CubismModel.hpp>
extern "C" void obs_log(int, const char*, ...) {}
int main(int c, char**v){ base_set_log_handler([](int,const char*,va_list,void*){},nullptr); l2d_framework_startup();
 for(int a=1;a<c;a++){ L2DModel m; std::string e; if(!m.Load(v[a],e)){printf("fail %s\n",e.c_str());continue;}
  m.SetVtsConfig(vts_load_config(vts_find_config(m.ModelDir(), file_name(v[a]))));
  L2DInputs in; int N=600; auto t0=std::chrono::steady_clock::now();
  for(int i=0;i<N;i++){ in.faceX=10*sin(i*0.1); in.mouthOpen=0.5+0.5*sin(i*0.3); m.Update(1/30.f,in);} 
  double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t0).count()/N;
  printf("%-14s %.3f ms per update  (%d meshes, %d params)\n", file_name(v[a]).c_str(), ms, m.Model()->GetDrawableCount(), m.Model()->GetParameterCount()); }
}
