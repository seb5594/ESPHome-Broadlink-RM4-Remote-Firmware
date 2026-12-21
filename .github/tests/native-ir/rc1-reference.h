#pragma once
#include <stdint.h>
#include <stddef.h>
namespace broadlink_native_ir {
// Portable reference engine. Caller serializes edge/poll/copy/rearm.
class Capture {
 public:
  static constexpr uint32_t TICK_US=30, END=3333, CAPACITY=1200, MIN=15;
  enum State : uint8_t { BLIR_WAIT, BLIR_START, BLIR_DONE, BLIR_DROP, BLIR_OFF };
  State state=BLIR_OFF;
  uint16_t data[CAPACITY]{};
  size_t count=0;
  uint32_t last=0, phase=0, resets=0, overflows=0;
  void arm(){ count=0; state=BLIR_WAIT; phase=0; }
  void stop(){ count=0; state=BLIR_OFF; }
  uint32_t ticks(uint32_t now) const { return (uint64_t(uint32_t(now-last))+phase)/TICK_US; }
  bool append(uint32_t n){ if(count==CAPACITY){++overflows;state=BLIR_DROP;return false;} data[count++]=uint16_t(n);return true; }
  void finish(bool from_edge){
    // Stock edge path counts delimiter before minimum check; poll checks first.
    if(!from_edge && count<MIN){++resets;arm();return;}
    if(!append(END))return;
    if(count<MIN){++resets;arm();return;}
    state=BLIR_DONE;
  }
  void edge(uint32_t now,bool physical_high){
    if(state==BLIR_DROP){last=now;return;}
    if(state==BLIR_WAIT){if(!physical_high){state=BLIR_START;last=now;phase=0;}return;}
    if(state!=BLIR_START)return;
    uint64_t elapsed=uint64_t(uint32_t(now-last))+phase;
    uint32_t n=elapsed/TICK_US; phase=elapsed%TICK_US;last=now;
    if(n<=1){++resets;arm();return;}
    if(n>END){finish(true);return;}
    append(n);
  }
  void poll(uint32_t now){if(state==BLIR_START && ticks(now)>=END)finish(false);else if(state==BLIR_DROP && uint32_t(now-last)>=END*TICK_US)arm();}
};
// Strict encoder: unlike stock, never publish truncated data.
inline bool encode(const uint16_t *d,size_t n,uint8_t *out,size_t cap,size_t &written){
 written=0;if(!d||!out||n>1200||cap<4)return false;size_t p=4;
 for(size_t i=0;i<n;++i){uint16_t v=d[i]<4?4:d[i];size_t k=v>255?3:1;
 if(p+k>cap||p+k-4>1200)return false;
 if(k==3){out[p++]=0;out[p++]=uint8_t(v>>8);}out[p++]=uint8_t(v);}
 out[0]=38;out[1]=0;out[2]=uint8_t(p-4);out[3]=uint8_t((p-4)>>8);written=p;return true;
}
}
