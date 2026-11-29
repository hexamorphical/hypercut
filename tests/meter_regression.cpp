#include "DistrhoPluginInternal.hpp"
#include "DistrhoVST3TimePosition.hpp"
#include "BBCutter.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <vector>
using namespace DISTRHO;

static int failures = 0;
static void check(bool ok, const char* text) {
 if(!ok) { std::fprintf(stderr,"FAIL: %s\n",text); ++failures; }
}
static bool near(double a,double b) { return std::fabs(a-b)<1.e-7; }
static v3_process_context context(int n,int d,double q,double start) {
 v3_process_context c={};
 c.state=V3_PROCESS_CTX_PROJECT_TIME_VALID|V3_PROCESS_CTX_TIME_SIG_VALID|V3_PROCESS_CTX_BAR_POSITION_VALID|V3_PROCESS_CTX_TEMPO_VALID|V3_PROCESS_CTX_PLAYING;
 c.time_sig_numerator=n;c.time_sig_denom=d;
 c.project_time_quarters=q;c.bar_position_quarters=start;c.bpm=190.;
 return c;
}
static void timingTests() {
 TimePosition::BarBeatTick b;
 fillVST3BarBeatTick(context(19,16,4.75,4.75),b);
 check(b.valid&&b.bar==2&&b.beat==1&&near(b.tick,0.),"19/16 bar boundary");
 fillVST3BarBeatTick(context(19,16,4.875,4.75),b);
 check(b.beat==1&&near(b.tick,960.),"19/16 fractional beat");
 fillVST3BarBeatTick(context(1,16,.25,.25),b);
 check(b.valid&&b.bar==2&&b.beat==1,"1/16 bar boundary");
 fillVST3BarBeatTick(context(17,32,2.125,2.125),b);
 check(b.valid&&b.bar==2&&b.beat==1,"17/32 bar boundary");
 fillVST3BarBeatTick(context(7,8,4.25,4.),b);
 check(b.beat==1&&near(b.tick,960.)&&near(b.barStartTick,15360.),"host bar start after meter change");
 fillVST3BarBeatTick(context(19,16,-.125,-4.75),b);
 check(b.valid&&b.bar==0&&b.beat==19&&near(b.tick,960.),"negative count-in");
 auto c=context(19,16,4.75,0.);
 c.state&=~V3_PROCESS_CTX_BAR_POSITION_VALID;
 fillVST3BarBeatTick(c,b);
 check(b.bar==2&&b.beat==1,"fallback without host bar start");
 c=context(19,0,0.,0.);fillVST3BarBeatTick(c,b);
 check(!b.valid,"invalid denominator");
 c=context(19,16,std::numeric_limits<double>::quiet_NaN(),0.);
 fillVST3BarBeatTick(c,b);check(!b.valid,"non-finite position");
 c=context(4,4,0.,0.);c.state=0;fillVST3BarBeatTick(c,b);
 check(!b.valid,"missing timing flags");
 LivePlayer player;BBCutter cutter(player);
 cutter.SetTimeInfos(190.,19.,16.,48000.);
 check(near(cutter.SamplesPerBar(),48000.*60./190.*4.75),"19/16 capture duration");
 cutter.SetTimeInfos(190.,7.,8.,48000.);
 check(near(cutter.SamplesPerBar(),48000.*60./190.*3.5),"changed capture duration");
}
static void set(PluginExporter& p,const char* symbol,float value) {
 for(uint32_t i=0;i<p.getParameterCount();++i)
  if(p.getParameterSymbol(i)==symbol){p.setParameterValue(i,value);return;}
 std::fprintf(stderr,"Missing parameter: %s\n",symbol);
 check(false,"parameter symbol exists");
}
struct Meter { int n,d; };

static double audioTest(const std::vector<Meter>& meters,int subdiv,bool loop,
 double sr=8000.,int frames=8,int algo=3,int warp=-1,int seed=42,int bars=8) {
 d_nextBufferSize=frames;d_nextSampleRate=sr;
 PluginExporter p(nullptr,nullptr,nullptr,nullptr);
 const float values[]={0.f,1.f,2.f,.5f,1.5f,0.f};
 set(p,"livecut_cutproc",values[algo]);
 set(p,"livecut_subdiv",float(subdiv));
 set(p,"livecut_seed",float(seed));
 set(p,"livecut_mix",1.f);set(p,"livecut_slicer",1.f);
 set(p,"livecut_minamp",1.f);set(p,"livecut_maxamp",1.f);
 set(p,"livecut_duty",1.f);set(p,"livecut_fillduty",1.f);
 set(p,"livecut_minpitch",0.f);set(p,"livecut_maxpitch",0.f);
 set(p,"livecut_fade",.01f);
 for(const char* sym:{"livecut_crusher","livecut_comb","livecut_filter",
  "livecut_reverb","livecut_chroma","livecut_transient","livecut_freeze",
  "livecut_limiter","livecut_fillmode"})set(p,sym,0.f);
 set(p,"livecut_gate",algo==5?1.f:0.f);
 set(p,"livecut_gatemode",1.f);
 set(p,"livecut_gatepat1",65535.f);set(p,"livecut_gatepat2",65535.f);
 if(warp>=0){
  set(p,"livecut_straight",warp==0?1.f:0.f);
  set(p,"livecut_regular",warp==1?1.f:0.f);
  set(p,"livecut_ritard",warp==3?1.f:0.f);
  set(p,"livecut_speed",.9f);
 }
 const double bpm=190.;
 std::vector<double> starts(1,0.);
 double longestBar=0.;
 for(const auto& m:meters){
  double len=m.n*4./m.d;
  starts.push_back(starts.back()+len*bars);
  longestBar=std::max(longestBar,len*60./bpm);
 }
 const double duration=starts.back()*60./bpm;
 const double warmup=meters[0].n*4./meters[0].d*60./bpm+2.*frames/sr;
 const int divisions[]={6,8,12,16,18,24,32};
 // SQPusher rounds fractional-beat fills to its integer unit grid.
 const double allowance=.008+2.*frames/sr+
  (algo==2?.6*longestBar/divisions[subdiv]:0.);
 std::vector<float> a(frames),b(frames),l(frames),r(frames);
 const float* in[]={a.data(),b.data()};
 float* out[]={l.data(),r.data()};
 long zero=0,longest=0;bool finite=true;
 for(long f=0;f<long(duration*sr);f+=frames){
  double q=f/sr*bpm/60.;
  size_t seg=0;
  while(seg+1<meters.size()&&q>=starts[seg+1])++seg;
  const Meter m=meters[seg];
  const double barLength=m.n*4./m.d;
  double local=q-starts[seg];
  if(loop)local=std::fmod(local,barLength*4.);
  const double pos=starts[seg]+local;
  const double barStart=starts[seg]+std::floor(local/barLength)*barLength;
  auto c=context(m.n,m.d,pos,barStart);
  TimePosition t;t.clear();t.playing=true;t.frame=f;
  t.bbt.beatsPerMinute=bpm;
  fillVST3BarBeatTick(c,t.bbt);p.setTimePosition(t);
  for(int i=0;i<frames;++i)a[i]=b[i]=.2f*std::sin(float(f+i)*.11f);
  p.run(in,out,frames);
  for(int i=0;i<frames;++i){
   finite=finite&&std::isfinite(l[i])&&std::isfinite(r[i]);
   if((f+i)/sr>=warmup&&std::fabs(l[i])+std::fabs(r[i])<1.e-8)++zero;
   else zero=0;
   longest=std::max(longest,zero);
  }
 }
 check(finite,"audio has no NaN/Inf");
 double silence=longest/sr;
 // Startup grace is never reapplied at meter changes.
 if(silence>allowance){
  std::fprintf(stderr,
   "FAIL: AUDIO algo=%d warp=%d subdiv=%d loop=%d seed=%d sr=%.0f buffer=%d silence=%.5fs allowed=%.5fs\n",
   algo,warp,subdiv,loop,seed,sr,frames,silence,allowance);
  ++failures;
 }
 return silence;
}
static void resyncTests() {
 const int divs[]={6,8,12,16,18,24,32};
 for(int algo=0;algo<6;++algo)
 for(int div:divs)
 for(int sd=0;sd<div;++sd){
  LivePlayer player;BBCutter cutter(player);
  cutter.SetCutProc(algo);cutter.SetSubdiv(div);
  cutter.SetMinAmp(1.f);cutter.SetMaxAmp(1.f);
  cutter.SetDutyCycle(1.f);cutter.SetFillDutyCycle(1.f);
  cutter.SetGateMode(1);cutter.SetGatePattern(0xfffffffful);
  cutter.SetTimeInfos(190.,9.,16.,48000.);cutter.SetPosition(0,0);
  cutter.SetTimeInfos(190.,12.,16.,48000.);
  check(cutter.NeedsResync(),"meter change requests immediate dispatch");
  cutter.SetPosition(1,sd);
  check(!cutter.NeedsResync()&&cutter.GetUnitsDone()==sd+1&&
   cutter.GetUnitsInsideBlock()==1,"immediate block at every host unit");
  check(player.GetNumCuts()>0&&player.GetBufferSize()>0,"playable cuts after resync");
  cutter.SetTimeInfos(190.,12.,16.,48000.);
  check(!cutter.NeedsResync(),"unchanged meter preserves phrase");
 }
}
int main(int argc,char**) {
 const std::vector<Meter> user={
  {4,4},{4,4},{9,16},{12,16},{7,16},{9,16},{12,16},
  {9,16},{12,16},{7,16},{9,16},{12,16}};
 if(argc>1){
  audioTest(user,3,false,48000.,256,1,0,42,1);
  return failures?1:0;
 }
 timingTests();resyncTests();int cases=0;
 const Meter meters[]={
  {4,4},{3,4},{5,4},{6,8},{7,8},{5,8},{19,16},{1,16},{17,32}};
 const std::vector<Meter> mixed={
  {4,4},{4,4},{19,16},{7,8},{5,16},{17,32},{3,4},{9,16},{12,16}};
 const char* names[]={"CutProc11","WarpCut","SQPusher","Euclid","Ratchet","Gate"};
 for(int algo=0;algo<6;++algo){
  const int before=failures;
  for(const auto& m:meters)for(int div=0;div<7;++div)
  for(bool loop:{false,true}){
   audioTest({m},div,loop,8000.,8,algo);++cases;
  }
  for(int div=0;div<7;++div)for(int buffer:{64,256})for(int seed:{1,42}){
   audioTest(user,div,false,48000.,buffer,algo,-1,seed,1);++cases;
   audioTest(mixed,div,false,44100.,buffer,algo,-1,seed,1);++cases;
  }
  std::printf("%s: %s\n",failures==before?"PASS":"FAIL",names[algo]);
  std::fflush(stdout);
 }
 for(int warp=0;warp<4;++warp){
  const int before=failures;
  for(int div=0;div<7;++div)for(int buffer:{64,256})for(int seed:{1,42}){
   audioTest(user,div,false,48000.,buffer,1,warp,seed,1);++cases;
  }
  std::printf("%s: WarpCut mode %d\n",failures==before?"PASS":"FAIL",warp);
  std::fflush(stdout);
 }
 std::printf(
  "%s: timing + resync checks + %d audio cases; all 6 algorithms and 4 WarpCut modes.\n",
  failures?"FAILED":"PASS",cases);
 return failures?1:0;
}
