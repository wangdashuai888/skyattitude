// test_upload.py injects the actual production upload callbacks at the marker.
// Only the HTTP/flash hardware boundary is mocked; no copied upload algorithm.
#include <algorithm>
#include <cassert>
#include <cctype>
#include <cstring>
#include <iostream>
#include <map>
#include <string>
#include <vector>
#include "firmware_upload.h"
class String : public std::string {
public:
    using std::string::string;
    void toLowerCase() { std::transform(begin(), end(), begin(), [](unsigned char c) { return (char)std::tolower(c); }); }
    bool endsWith(const char *tail) const { const size_t n = strlen(tail); return size() >= n && compare(size()-n,n,tail)==0; }
};
enum { UPLOAD_FILE_START, UPLOAD_FILE_WRITE, UPLOAD_FILE_END, UPLOAD_FILE_ABORTED, U_FLASH };
struct HTTPUpload { int status=0; String filename="app.bin", name="firmware"; uint8_t buf[512]={}; size_t currentSize=0,totalSize=0; };
struct Web { HTTPUpload file; std::map<std::string,String> headers; HTTPUpload &upload(){return file;} String header(const char *key){return headers[key];} } web;
struct Flash {
    bool running=false, beginOk=true, writeOk=true, endOk=true;
    int begins=0,writes=0,ends=0,aborts=0; size_t size=0; std::vector<uint8_t> bytes;
    bool isRunning() const{return running;}
    bool begin(size_t n,int){++begins;size=n;running=beginOk;return beginOk;}
    size_t write(uint8_t *p,size_t n){++writes;if(!writeOk)return 0;bytes.insert(bytes.end(),p,p+n);return n;}
    void abort(){++aborts;running=false;}
    bool end(bool remainder){assert(!remainder);++ends;assert(bytes.size()==size);running=false;return endOk;}
} Update;
struct esp_partition_t { size_t size=4096; } mockPartition;
const esp_partition_t *esp_ota_get_next_update_partition(void*) {return &mockPartition;}
struct JsonDocument { String value; String &operator[](const char*){return value;} };
void serializeJson(JsonDocument &doc,String &out){out=doc.value;}
uint32_t rebootAt=0;
bool remoteBusy=false;
bool directInstallBusy(){return remoteBusy;}
uint32_t millis(){return 100;}
char csrf[]="valid-token";
int responseCode=0;
void json(int code,const char*){responseCode=code;}
// INSERT_PRODUCTION_CALLBACKS

std::vector<uint8_t> image(){std::vector<uint8_t> b(320,0);b[0]=0xe9;b[1]=3;b[12]=9;b[32]=0x32;b[33]=0x54;b[34]=0xcd;b[35]=0xab;return b;}
void reset(){web=Web{};Update=Flash{};uploadState=UploadState{};rebootAt=0;responseCode=0;web.headers["X-SkyAttitude-Token"]="valid-token";web.headers["X-Firmware-Size"]="320";}
void event(int status){web.file.status=status;receiveUpload();}
void chunk(const std::vector<uint8_t>&b,size_t at,size_t n){std::copy_n(b.data()+at,n,web.file.buf);web.file.currentSize=n;event(UPLOAD_FILE_WRITE);}
void finish(size_t n=320){web.file.totalSize=n;event(UPLOAD_FILE_END);}
int main(){
    const auto b=image();
    // Header split across chunks; no flash access until all preflight bytes arrive.
    reset();event(UPLOAD_FILE_START);chunk(b,0,12);assert(Update.begins==0);chunk(b,12,24);chunk(b,36,284);finish();assert(Update.ends==0&&rebootAt==0);completeUpload();assert(responseCode==200&&Update.ends==1&&rebootAt==2100&&Update.bytes==b);
    reset();web.headers["X-SkyAttitude-Token"]="wrong";event(UPLOAD_FILE_START);chunk(b,0,320);finish();completeUpload();assert(responseCode==403&&Update.begins==0&&Update.writes==0&&rebootAt==0);
    reset();auto wrong=b;wrong[12]=0;event(UPLOAD_FILE_START);chunk(wrong,0,320);finish();completeUpload();assert(responseCode==400&&Update.begins==0);
    reset();auto merged=b;merged[32]=0;event(UPLOAD_FILE_START);chunk(merged,0,320);finish();completeUpload();assert(responseCode==400&&Update.begins==0);
    reset();event(UPLOAD_FILE_START);chunk(b,0,100);finish(100);completeUpload();assert(responseCode==400&&Update.aborts==1&&Update.ends==0&&rebootAt==0);
    reset();event(UPLOAD_FILE_START);chunk(b,0,100);event(UPLOAD_FILE_ABORTED);assert(Update.aborts==1&&!uploadState.seen&&!Update.running&&rebootAt==0);
    reset();Update.beginOk=false;event(UPLOAD_FILE_START);chunk(b,0,320);finish();completeUpload();assert(responseCode==500&&Update.writes==0&&rebootAt==0);
    reset();Update.writeOk=false;event(UPLOAD_FILE_START);chunk(b,0,320);finish();completeUpload();assert(responseCode==500&&Update.aborts==1&&Update.ends==0&&rebootAt==0);
    reset();Update.endOk=false;event(UPLOAD_FILE_START);chunk(b,0,320);finish();completeUpload();assert(responseCode==400&&Update.ends==1&&rebootAt==0);
    // A second file in one multipart request cannot activate the first file.
    reset();event(UPLOAD_FILE_START);chunk(b,0,320);finish();event(UPLOAD_FILE_START);chunk(b,0,320);finish();completeUpload();assert(responseCode==400&&Update.aborts==1&&Update.ends==0&&rebootAt==0);
    reset();web.headers["X-Firmware-Size"]="99999999999999999999999";event(UPLOAD_FILE_START);chunk(b,0,320);finish();completeUpload();assert(responseCode==400&&Update.begins==0);
    reset();event(UPLOAD_FILE_START);chunk(b,0,320);chunk(b,0,1);finish(321);completeUpload();assert(responseCode==400&&Update.aborts==1&&Update.ends==0);
    reset();completeUpload();assert(responseCode==400&&Update.begins==0&&rebootAt==0);
    reset();remoteBusy=true;event(UPLOAD_FILE_START);chunk(b,0,320);finish();completeUpload();assert(responseCode==409&&Update.begins==0);
    std::cout<<"Firmware upload callback tests passed (14 scenarios).\n";
}
