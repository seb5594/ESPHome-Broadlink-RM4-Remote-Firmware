#pragma once
#include <stdint.h>
#include <stddef.h>
namespace broadlink_native_ir {
// RC1 capture timing retained. Caller serializes all access with ISR.
class Capture {
 public:
  static constexpr uint32_t TICK_US=30, END=3333, CAPACITY=1200, MIN=15;
  enum State : uint8_t { BLIR_WAIT, BLIR_START, BLIR_DONE, BLIR_DROP, BLIR_OFF };
  State state=BLIR_OFF;
  uint16_t data[CAPACITY]{};
  size_t count=0;
  uint32_t last=0, phase=0, resets=0, overflows=0;
  uint32_t frames=0, dispatched=0, short_frames=0, glitches=0, payload_drops=0;
  uint32_t recoveries=0, interrupted=0, max_frame=0, tx_started=0, tx_callbacks=0, tx_unmatched=0;
  uint32_t tx_depth=0;
  bool listening=true, dispatching=false;
  void arm(){ count=0; state=BLIR_WAIT; phase=0; }
  void stop(){ count=0; state=BLIR_OFF; }
  void rearm_if_idle(){ if(listening && tx_depth==0 && !dispatching) arm(); else stop(); }
  void pause(){ ++tx_started; if(tx_depth++==0){ if(state==BLIR_START || state==BLIR_DONE) ++interrupted; stop(); } }
  void resume(){ ++tx_callbacks; if(!tx_depth){++tx_unmatched;return;} if(--tx_depth==0 && !dispatching) rearm_if_idle(); }
  void set_listening(bool on){ if(on==listening)return; listening=on; if(!on){if(state==BLIR_START || state==BLIR_DONE)++interrupted;stop();} else if(!dispatching) rearm_if_idle(); }
  bool begin_dispatch(){if(state!=BLIR_DONE || dispatching || tx_depth || !listening)return false;dispatching=true;state=BLIR_OFF;return true;}
  void end_dispatch(bool delivered){if(delivered)++dispatched;else ++payload_drops;dispatching=false;rearm_if_idle();}
  uint32_t ticks(uint32_t now) const { return (uint64_t(uint32_t(now-last))+phase)/TICK_US; }
  bool append(uint32_t n){ if(count==CAPACITY){++overflows;state=BLIR_DROP;return false;} data[count++]=uint16_t(n);return true; }
  void finish(bool from_edge){
    if(!from_edge && count<MIN){++resets;++short_frames;arm();return;}
    if(!append(END))return;
    if(count<MIN){++resets;++short_frames;arm();return;}
    ++frames; if(count>max_frame)max_frame=uint32_t(count); state=BLIR_DONE;
  }
  void edge(uint32_t now,bool physical_high){
    if(state==BLIR_DROP){last=now;return;}
    if(state==BLIR_WAIT){if(!physical_high){state=BLIR_START;last=now;phase=0;}return;}
    if(state!=BLIR_START)return;
    uint64_t elapsed=uint64_t(uint32_t(now-last))+phase;
    uint32_t n=elapsed/TICK_US; phase=elapsed%TICK_US;last=now;
    if(n<=1){++resets;++glitches;arm();return;}
    if(n>END){finish(true);return;}
    append(n);
  }
  void poll(uint32_t now){if(state==BLIR_START && ticks(now)>=END)finish(false);else if(state==BLIR_DROP && uint32_t(now-last)>=END*TICK_US){++recoveries;arm();}}
  uint32_t metric(unsigned i) const {
    switch(i){case 0:return frames;case 1:return dispatched;case 2:return glitches;case 3:return short_frames;case 4:return overflows;case 5:return payload_drops;case 6:return recoveries;case 7:return interrupted;case 8:return max_frame;case 9:return tx_started;case 10:return tx_callbacks;case 11:return tx_unmatched;case 12:return tx_depth;case 13:return state;case 14:return listening;default:return 0;}
  }
};
// Stock RAW type 0, nominal 30us ticks; strict encoder, never truncated.
inline bool encode(const uint16_t *d,size_t n,uint8_t *out,size_t cap,size_t &written){
 written=0;if(!d||!out||!n||n>1200||cap<4)return false;size_t p=4;
 for(size_t i=0;i<n;++i){uint16_t v=d[i]<4?4:d[i];if(v>16665)return false;size_t k=v>255?3:1;
 if(p+k>cap||p+k-4>1200)return false;
 if(k==3){out[p++]=0;out[p++]=uint8_t(v>>8);}out[p++]=uint8_t(v);}
 out[0]=38;out[1]=0;out[2]=uint8_t(p-4);out[3]=uint8_t((p-4)>>8);written=p;return true;
}
}
