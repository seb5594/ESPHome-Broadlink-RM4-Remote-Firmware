#include "native_ir_core.h"
#define broadlink_native_ir rc1_reference
#include "rc1-reference.h"
#undef broadlink_native_ir
#include <cassert>
#include <iostream>
#include <random>
using broadlink_native_ir::Capture;
static void frame(Capture &c,uint32_t t=0){c.edge(t,false);for(int i=1;i<=16;++i)c.edge(t+i*600,i%2);c.poll(t+16*600+99990);assert(c.state==Capture::BLIR_DONE);}
int main(){
 // Differential test: identical capture dynamics with no TX or manual gating.
 Capture c; rc1_reference::Capture r; c.arm();r.arm();std::mt19937 gen(12345);uint32_t t=0xffff0000;
 for(int i=0;i<200000;++i){t+=gen()%110000;bool level=gen()%2;
  if(gen()%3){c.edge(t,level);r.edge(t,level);}else{c.poll(t);r.poll(t);}
  assert(int(c.state)==int(r.state)&&c.count==r.count&&c.resets==r.resets&&c.overflows==r.overflows&&c.phase==r.phase&&c.last==r.last);
  for(size_t j=0;j<c.count;++j)assert(c.data[j]==r.data[j]);
  if(c.state==Capture::BLIR_DONE){c.arm();r.arm();}
 }
 Capture x;x.arm();x.edge(0,false);x.edge(30,true);assert(x.glitches==1&&x.state==Capture::BLIR_WAIT);
 x.edge(1000,false);for(int i=1;i<=14;++i)x.edge(1000+i*600,i%2);x.poll(1000+14*600+99990);assert(x.short_frames==1);
 frame(x,200000);assert(x.frames==1&&x.max_frame==17&&x.begin_dispatch());x.pause();x.pause();x.resume();assert(x.tx_depth==1&&x.state==Capture::BLIR_OFF);x.end_dispatch(true);assert(x.state==Capture::BLIR_OFF);x.resume();assert(x.state==Capture::BLIR_WAIT&&x.dispatched==1&&x.tx_callbacks==2);x.resume();assert(x.tx_unmatched==1);
 frame(x,400000);assert(x.begin_dispatch());x.set_listening(false);x.end_dispatch(false);assert(x.payload_drops==1&&x.state==Capture::BLIR_OFF);x.pause();x.set_listening(true);assert(x.state==Capture::BLIR_OFF);x.resume();assert(x.state==Capture::BLIR_WAIT);
 x.edge(700000,false);x.pause();assert(x.interrupted==1&&x.state==Capture::BLIR_OFF);x.resume();x.edge(800000,false);for(unsigned i=1;i<=1201;i++)x.edge(800000+i*600,i%2);assert(x.state==Capture::BLIR_DROP&&x.overflows==1);x.poll(800000+1201*600+99990);assert(x.state==Capture::BLIR_WAIT&&x.recoveries==1);
 Capture y;y.arm();y.edge(0xfffffff0,false);y.edge(0x00000068,true);assert(y.data[0]==4);
 uint16_t a[]={2,255,256,3333};uint8_t b[1204];size_t n;assert(broadlink_native_ir::encode(a,4,b,sizeof b,n)&&n==12);assert(b[0]==38&&b[2]==8&&b[4]==4&&b[5]==255&&b[6]==0&&b[7]==1&&b[8]==0&&b[9]==0&&b[10]==13&&b[11]==5);
 uint16_t big[1200];for(auto &v:big)v=3333;assert(!broadlink_native_ir::encode(big,1200,b,sizeof b,n)&&n==0);
 std::cout<<"PASS: 200000 differential RC1 steps; glitch, short frame, overflow recovery, clock wrap, nested TX, dispatch gating, manual RX, RAW encoding\n";
}
