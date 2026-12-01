"""Exercise production IMU driver against a simulated QMI register/I2C boundary."""
from pathlib import Path
import subprocess
import test_filter

root = Path(__file__).resolve().parents[1]
driver = (root/'src/imu_qmi8658.cpp').read_text()
driver = '\n'.join(line for line in driver.splitlines() if not line.startswith('#include'))
pre = r'''
#include <cassert>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <vector>
#include "attitude_filter.h"
uint32_t clockMs=0;
uint32_t millis(){return clockMs;}
void delay(unsigned ms){clockMs+=ms;}
constexpr int PIN_I2C_SDA=15,PIN_I2C_SCL=14;
struct SerialMock {void println(const char*){} template<class... T> void printf(const char*,T...){} } Serial;
struct Preferences {
 bool begin(const char*,bool){return true;} void end(){}
 size_t getBytesLength(const char*){return 0;}
 size_t getBytes(const char*,void*,size_t){return 0;}
 size_t putBytes(const char*,const void*,size_t n){return n;}
};
struct WireMock {
 uint8_t regs[256]{}; std::vector<uint8_t> tx,rx; size_t pos=0;
 uint8_t pointer=0; unsigned resets=0; bool resetOK=true,torn=false;
 WireMock(){regs[0]=5;}
 void begin(int,int,int){}
 void beginTransmission(uint8_t){tx.clear();}
 void write(uint8_t b){tx.push_back(b);}
 int endTransmission(bool=true){
  pointer=tx[0];
  if(tx.size()==2){regs[pointer]=tx[1]; if(pointer==0x60&&tx[1]==0xB0){
    ++resets; memset(regs,0,sizeof(regs)); regs[0]=5; regs[1]=0x7c; regs[0x4d]=resetOK?0x80:0;
  }} return 0;
 }
 uint8_t requestFrom(uint8_t,uint8_t n){
  rx.clear();pos=0; for(unsigned i=0;i<n;++i)rx.push_back(regs[pointer+i]);
  if(pointer==0x35&&torn)++regs[0x30];
  return n;
 }
 bool available(){return pos<rx.size();} int read(){return rx[pos++];}
 void sample(int16_t ax,int16_t ay,int16_t az,int16_t gx=0){
  regs[0x2e]=3; ++regs[0x30]; int16_t v[]={ax,ay,az,gx,0,0};
  for(unsigned i=0;i<6;++i){regs[0x35+2*i]=uint8_t(v[i]);regs[0x36+2*i]=uint8_t(uint16_t(v[i])>>8);}
 }
} Wire;
'''
post = r'''
int main(){
 assert(imu_begin()); assert(Wire.resets==1);
 clockMs+=300;
 for(int i=0;i<230;++i){clockMs+=10;Wire.sample(0,16384,0);imu_update(clockMs);}
 assert(imu_state().valid); assert(imu_calibrate());
 // A real overload is still rejected; ordinary no-data polls preserve its cause.
 clockMs+=300;Wire.sample(0,16384,0,32767);imu_update(clockMs);
 assert(!imu_state().valid);assert(!imu_calibrate());
 assert(strstr(imu_status(),"GX=32767"));
 clockMs+=10;Wire.regs[0x2e]=0;imu_update(clockMs);
 assert(strstr(imu_status(),"GX=32767"));
 // Sustained invalid data causes a sensor reset, then valid samples recover.
 clockMs+=5000;imu_update(clockMs);assert(Wire.resets==2);
 clockMs+=300;
 for(int i=0;i<230;++i){clockMs+=10;Wire.sample(0,16384,0);imu_update(clockMs);}
 assert(imu_state().valid);
 const auto previous=accepted;
 clockMs+=10;Wire.torn=true;Wire.sample(0,16384,0);imu_update(clockMs);
 assert(accepted==previous);Wire.torn=false;
 // Frozen timestamps cannot keep a stale attitude valid.
 clockMs+=10;Wire.sample(0,16384,0);imu_update(clockMs);
 clockMs+=300;imu_update(clockMs);assert(!imu_state().valid);
 // A failed reset is not accepted merely because WHO_AM_I is present.
 Wire.resetOK=false;assert(!imu_begin());assert(!imu_calibrate());
 puts("IMU: startup/reset, stationary calibration, overload, no-data error retention, recovery, torn/frozen samples passed.");
}
'''
build=root/'build/imu-tests';build.mkdir(parents=True,exist_ok=True)
source=build/'imu_test.cpp'
source.write_text(pre.replace('"attitude_filter.h"','"'+(root/'src/attitude_filter.h').as_posix()+'"')+driver+post)
test_filter.BUILD=build;test_filter.SOURCE=source
subprocess.run([str(test_filter.windows_build())],check=True)
