"""Exercise production style validation and persistence with a mocked NVS/HTTP boundary."""
from pathlib import Path
import subprocess
import test_filter
R=Path(__file__).resolve().parents[1]
s=(R/'src/attitude_web.cpp').read_text(encoding='utf-8')
helpers=s[s.index('bool cardinal('):s.index('void json(')]
load=s[s.index('void loadSettings()'):s.index('void failUpload(')]
a=s.index('web.on("/api/settings", HTTP_POST, []() {')+len('web.on("/api/settings", HTTP_POST, []() {')
handler=s[a:s.index('\n    });',a)]
rotation_save=s[s.index('bool attitude_web_save_rotation('):s.index('void attitude_web_publish(')]
pre=r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <string>
#include <map>
#include "attitude_web.h"
class String: public std::string { public: using std::string::string; bool isEmpty()const{return empty();} };
struct Web { std::map<std::string,String> args; bool hasArg(const char*k){return args.count(k)>0;} String arg(const char*k){return args[k];} } web;
std::map<std::string,unsigned> saved;
bool storageOK=true,auth=true;
struct Preferences {
 bool begin(const char*,bool){return storageOK;} void end(){}
 uint8_t getUChar(const char*k,uint8_t v){return saved.count(k)?uint8_t(saved[k]):v;}
 uint16_t getUShort(const char*k,uint16_t v){return saved.count(k)?uint16_t(saved[k]):v;}
 size_t putUChar(const char*k,uint8_t v){saved[k]=v;return sizeof(v);}
 size_t putUShort(const char*k,uint16_t v){saved[k]=v;return sizeof(v);}
};
AttitudeSettings settings;int code=0;
void json(int c,const char*){code=c;}
bool authorizedMutation(){if(!auth){code=403;return false;}return true;}
'''
post=r'''
void defaults(){web.args={{"brightness","200"},{"rotation","0"},{"demo","0"}};code=0;}
int main(){
 loadSettings();assert(settings.style==0&&!settings.reversePitch&&!settings.reverseRoll);
 for(unsigned i=0;i<8;++i){defaults();web.args["style"]=String(1,char('0'+i));change();assert(code==200&&settings.style==i);settings=AttitudeSettings{};loadSettings();assert(settings.style==i&&!settings.demo);}
 for(const char *bad:{"8","255","-1","1.5","","no","9999"}){defaults();web.args["style"]=bad;change();assert(code==400&&settings.style==7&&saved["style"]==7);}
 defaults();change();assert(code==200&&settings.style==7); // older page preserves selection
 defaults();web.args["style"]="2";auth=false;change();assert(code==403&&settings.style==7);auth=true;
 storageOK=false;change();assert(code==500&&settings.style==7);storageOK=true;
 saved["style"]=255;loadSettings();assert(settings.style==0);
 defaults();web.args["reversePitch"]="1";change();assert(code==200&&settings.reversePitch);
 settings=AttitudeSettings{};loadSettings();assert(settings.reversePitch);
 defaults();change();assert(code==200&&settings.reversePitch);
 defaults();web.args["reversePitch"]="2";change();assert(code==400&&settings.reversePitch&&saved["reversePitch"]==1);
 defaults();web.args["reversePitch"]="0";change();assert(code==200&&!settings.reversePitch&&saved["reversePitch"]==0);
 defaults();web.args["reverseRoll"]="1";change();assert(code==200&&settings.reverseRoll&&!settings.reversePitch);
 settings=AttitudeSettings{};loadSettings();assert(settings.reverseRoll&&!settings.reversePitch);
 defaults();web.args["reversePitch"]="1";change();assert(code==200&&settings.reversePitch&&settings.reverseRoll);
 defaults();web.args["reverseRoll"]="2";change();assert(code==400&&settings.reverseRoll&&saved["reverseRoll"]==1);
 defaults();web.args["reverseRoll"]="0";change();assert(code==200&&!settings.reverseRoll&&settings.reversePitch);
 const uint16_t angles[] = {90, 180, 270, 0};
 for (uint16_t angle : angles) {
   assert(attitude_web_save_rotation(angle)&&settings.rotation==angle);
   settings=AttitudeSettings{};loadSettings();assert(settings.rotation==angle);
 }
 assert(!attitude_web_save_rotation(45)&&settings.rotation==0);
 storageOK=false;assert(!attitude_web_save_rotation(90)&&settings.rotation==0);storageOK=true;
 puts("Display settings: save/reload, migration, invalid input, authorization and storage checks passed.");
}
'''
b=R/'build/tests/settings';b.mkdir(parents=True,exist_ok=True)
p=b/'settings_test.cpp';p.write_text(pre.replace('"attitude_web.h"','"'+(R/'src/attitude_web.h').as_posix()+'"')+helpers+load+rotation_save+'\nvoid change(){'+handler+'}\n'+post)
test_filter.BUILD=b;test_filter.SOURCE=p
subprocess.run([str(test_filter.windows_build())],check=True)
