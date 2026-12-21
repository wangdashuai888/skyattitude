// Network/settings shell adapted from SkyGlass's main.cpp. Independent product,
// NVS namespace, hostname and release feed.
#include "attitude_web.h"
#include "imu_qmi8658.h"
#include "display.h"
#include "config.h"
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiManager.h>
#include <WebServer.h>
#include <Preferences.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>
#include <ArduinoJson.h>
#include <Update.h>
#include <esp_ota_ops.h>
#include "firmware_upload.h"
#include "release_check.h"
#include <esp_system.h>
#include <math.h>

// Define privately in build flags to enable password-protected Arduino OTA.
// An empty/short password leaves OTA disabled; USB flashing always remains usable.
#ifndef SKYATTITUDE_OTA_PASSWORD
#define SKYATTITUDE_OTA_PASSWORD ""
#endif

namespace {
WiFiManager wm;
WebServer web(80);
AttitudeSettings settings;
bool (*calibrateCb)() = nullptr;
float pitch = 0, roll = 0, turnRate = 0, slip = 0;
bool valid = false, calibrating = false;
int battery = -1;
uint32_t publishedAt = 0, disconnectedAt = 0, rebootAt = 0;
bool webUp = false, portalUp = false, otaUp = false, mdnsUp = false;
char statusText[100] = "Connecting Wi-Fi";
char sensorStatus[192] = "Starting sensor";
char csrf[33] = {};
struct UploadState {
    bool seen = false, active = false, complete = false, rejected = false;
    uint32_t lastActivity = 0;
    size_t expected = 0, received = 0, prefixSize = 0;
    uint8_t prefix[36] = {};
    int code = 400;
    const char *error = "Choose an application firmware .bin file.";
} uploadState;
constexpr uint32_t CONNECT_GRACE_MS = 15000;
const bool otaEnabled = sizeof(SKYATTITUDE_OTA_PASSWORD) - 1 >= 12;

static const char PAGE[] PROGMEM = R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>SkyAttitude</title><style>
:root{color-scheme:dark}*{box-sizing:border-box}body{margin:0;background:#071018;color:#e6edf5;font:16px system-ui,sans-serif}main{max-width:760px;margin:auto;padding:26px 20px 50px}h1{margin:0;color:#6ad5ff}p{line-height:1.5;color:#aabbcb}.card{background:#101f2c;border:1px solid #294052;border-radius:16px;padding:20px;margin:18px 0}canvas{display:block;width:min(100%,330px);height:auto;margin:0 auto 16px;border-radius:50%;background:#071018}.readings{display:flex;justify-content:space-around;gap:16px;text-align:center}.number{display:block;font-size:30px;font-variant-numeric:tabular-nums}label{display:block;margin:20px 0 8px}input[type=range]{width:100%;accent-color:#6ad5ff}select,button{font:inherit;border-radius:8px;padding:11px 15px;border:1px solid #3c5c72;background:#172c3c;color:#e6edf5}button{cursor:pointer;background:#6ad5ff;color:#071018;font-weight:700;margin:14px 8px 0 0}button:disabled{opacity:.45;cursor:default}select{width:100%}.notice{color:#ffc267;font-weight:700}#result{min-height:24px}small{color:#9eafbe}.check{display:flex;align-items:center;gap:10px}a{color:#6ad5ff}
</style></head><body><main><h1>SkyAttitude</h1><p>Round-screen attitude indicator · <span id="version"></span></p>
<section class="card"><canvas id="horizon" width="360" height="360" aria-label="Live attitude preview"></canvas><div class="readings"><div><span id="label1">Pitch</span><strong class="number" id="pitch">—</strong></div><div><span id="label2">Roll</span><strong class="number" id="roll">—</strong></div></div><p id="state" class="notice">Connecting…</p><small id="battery"></small></section>
<section class="card"><h2>Display and mounting</h2><form id="settings"><label for="style">Instrument style</label><select name="style" id="style"><option value="0">Classic attitude</option><option value="1">Glass cockpit</option><option value="2">Vintage attitude</option><option value="3">Night attitude</option><option value="4">Tilt indicator</option><option value="5">Boeing inspired</option><option value="6">Airbus inspired</option><option value="7">Cessna inspired</option></select><small>Swipe left or right on the device to change faces. Tilt indicator: the aircraft follows roll, and the ball shows sideways tilt. Aircraft themes are visual interpretations, not manufacturer instruments.</small><label for="brightness">Brightness <output id="brightnessValue">200</output> / 255</label><input id="brightness" name="brightness" type="range" min="10" max="255" value="200"><label for="rotation">Mounting rotation</label><select name="rotation" id="rotation"><option value="0">0°</option><option value="90">90° clockwise</option><option value="180">180°</option><option value="270">270° clockwise</option></select><small>Rotates the display and sensor axes together. Calibrate again after changing the mount.</small><label class="check"><input type="checkbox" id="reversePitch" name="reversePitch"> Reverse pitch direction</label><label class="check"><input type="checkbox" id="reverseRoll" name="reverseRoll"> Reverse roll direction</label><label class="check"><input type="checkbox" id="demo" name="demo"> Demo mode — generated motion, not sensor readings</label><button type="submit">Save settings</button></form><p id="result" role="status" aria-live="polite"></p></section>
<section class="card"><h2>Level calibration</h2><p>Place the device in any orientation you want to use as zero, and keep it still. Calibration measures gyro bias and sets this position as level. Successful calibration is saved and restored after power-on. Recalibrate if you change the mounting position.</p><button id="calibrate" disabled>Calibrate level</button><p><small>You can also hold the instrument screen for one second, then release when prompted.</small></p></section>
<section class="card"><h2>Connection and updates</h2><p id="network"></p><p><a href="/update">Upload firmware from this browser</a></p><p id="updateStatus" role="status"></p><button id="installUpdate" type="button" hidden>Install update</button><p id="installError" role="status" hidden></p><p id="releaseLink" hidden><a href="https://github.com/wangdashuai888/skyattitude/releases/latest">Download the latest release</a></p><small>Built from SkyGlass display, touch, battery and web setup code. Prototype for demonstration; not a flight instrument.</small></section>
</main><script>
const token='%TOKEN%';let sample=null,loaded=false,receivedAt=0;const $=id=>document.getElementById(id);const canvas=$('horizon'),ctx=canvas.getContext('2d');
const palettes=[['#17669e','#87522f','#ffffff','#ffe56b'],['#0879c2','#49362c','#ffffff','#ff62de'],['#456b76','#66513d','#f5e9c8','#ffc86a'],['#071b17','#10110b','#83c595','#b5ff86'],['#10151b','#10151b','#f2f3ed','#ffffff'],['#1274bc','#754728','#ffffff','#ffe343'],['#1687c9','#81502f','#ffffff','#ffff00'],['#367a9b','#79543c','#fff3d4','#ffb640']];
function stroke(x1,y1,x2,y2,color,width=2){ctx.strokeStyle=color;ctx.lineWidth=width;ctx.beginPath();ctx.moveTo(x1,y1);ctx.lineTo(x2,y2);ctx.stroke()}
function label(value,x,y,color,size=13){ctx.fillStyle=color;ctx.font=size+'px system-ui';ctx.textAlign='center';ctx.fillText(value,x,y)}
function draw(){
 const good=sample&&sample.valid&&Date.now()-receivedAt<2000,style=sample?.style??0,turn=style===4,p=palettes[style]||palettes[0];
 ctx.clearRect(0,0,360,360);ctx.save();ctx.beginPath();ctx.arc(180,180,175,0,Math.PI*2);ctx.clip();ctx.fillStyle=turn?p[0]:'#12202c';ctx.fillRect(0,0,360,360);
 if(turn){
  label('TILT INDICATOR',180,65,p[2],18);
  for(const side of [-1,1])for(const deg of [0,30]){const a=deg*Math.PI/180;stroke(180+side*Math.cos(a)*120,175+Math.sin(a)*120,180+side*Math.cos(a)*135,175+Math.sin(a)*135,p[2],3)}
  label('L',43,235,p[2]);label('R',317,235,p[2]);
  if(good){ctx.save();ctx.translate(180,175);ctx.scale(0.8,0.8);ctx.rotate(sample.roll*Math.PI/180);
   function polygon(points){ctx.fillStyle=p[2];ctx.beginPath();points.forEach(([x,y],i)=>i?ctx.lineTo(x,y):ctx.moveTo(x,y));ctx.closePath();ctx.fill()}
   for(const side of [-1,1]){polygon([[side*6,0],[side*107,-12],[side*107,-5],[side*6,11]]);polygon([[side*3,-19],[side*35,-24],[side*36,-20],[side*4,-14]])}
   polygon([[-4,-3],[-3,-39],[3,-39],[7,-3]]);ctx.fillStyle=p[2];ctx.beginPath();ctx.arc(0,0,10,0,Math.PI*2);ctx.fill();ctx.fillStyle='#52606b';ctx.beginPath();ctx.arc(0,0,4,0,Math.PI*2);ctx.fill();ctx.restore()}
  ctx.fillStyle='#cbd2d6';ctx.fillRect(105,264,150,19);for(const x of [168,192])stroke(x,261,x,286,'#111820');
  if(good){ctx.fillStyle='#111820';ctx.beginPath();ctx.arc(180+Math.max(-30,Math.min(30,sample.roll))*2,273,7,0,Math.PI*2);ctx.fill()}
 }else{
  if(good){ctx.save();ctx.translate(180,180);ctx.rotate(-sample.roll*Math.PI/180);ctx.translate(0,sample.pitch*3);ctx.fillStyle=p[0];ctx.fillRect(-600,-1200,1200,1200);ctx.fillStyle=p[1];ctx.fillRect(-600,0,1200,1200);stroke(-600,0,600,0,p[2]);for(let v=-80;v<=80;v+=10){if(!v)continue;const y=-v*3;stroke(-35,y,35,y,p[2]);label(Math.abs(v),-53,y+4,p[2]);label(Math.abs(v),53,y+4,p[2])}ctx.restore()}
  for(const deg of [-60,-45,-30,-20,-10,0,10,20,30,45,60]){const a=deg*Math.PI/180;stroke(180+Math.sin(a)*145,180-Math.cos(a)*145,180+Math.sin(a)*133,180-Math.cos(a)*133,p[2])}
  if(style===5){stroke(100,180,150,180,p[3],6);stroke(150,180,150,192,p[3],6);stroke(210,192,210,180,p[3],6);stroke(210,180,260,180,p[3],6);stroke(176,180,184,180,p[3],6)}else if(style===6){stroke(100,180,150,180,p[3],5);stroke(150,180,150,195,p[3],5);stroke(210,195,210,180,p[3],5);stroke(210,180,260,180,p[3],5);ctx.strokeStyle=p[3];ctx.lineWidth=3;ctx.strokeRect(175,175,10,10)}else if(style===7){stroke(100,186,165,180,p[3],5);stroke(165,180,195,180,p[3],5);stroke(195,180,260,186,p[3],5);stroke(180,168,180,192,p[3],4)}else if(style===1){stroke(110,192,180,180,p[3],5);stroke(180,180,250,192,p[3],5)}else{stroke(100,180,153,180,p[3],5);stroke(153,180,153,191,p[3],5);stroke(207,191,207,180,p[3],5);stroke(207,180,260,180,p[3],5);stroke(169,186,180,180,p[3],4);stroke(180,180,191,186,p[3],4)}
 }
 if(!good)label(turn?'TILT DATA UNAVAILABLE':'ATTITUDE UNAVAILABLE',180,245,'#ffcf84',14);
 if(sample?.calibrating)label('KEEP STILL - LEVELING',180,311,'#ffcf84',13);
 if(sample?.demo)label('DEMO',180,333,'#ffcf84',15);
 ctx.restore();
}
async function post(path,data){const r=await fetch(path,{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded','X-SkyAttitude-Token':token},body:data});const j=await r.json();if(!r.ok)throw Error(j.error||'Request failed');return j}
$('brightness').oninput=()=>{$('brightnessValue').textContent=$('brightness').value};
$('settings').onsubmit=async e=>{e.preventDefault();try{await post('/api/settings',new URLSearchParams({brightness:$('brightness').value,rotation:$('rotation').value,style:$('style').value,reversePitch:$('reversePitch').checked?'1':'0',reverseRoll:$('reverseRoll').checked?'1':'0',demo:$('demo').checked?'1':'0'}));$('result').textContent='Settings saved.'}catch(e){$('result').textContent=e.message}};
$('calibrate').onclick=async()=>{try{await post('/api/calibrate','');$('result').textContent='Calibration requested. Keep the device still for two seconds.'}catch(e){$('result').textContent=e.message}};
let startingInstall=false;
$('installUpdate').onclick=async()=>{
 const version=sample?.latestVersion;
 if(startingInstall||!sample?.canInstallUpdate||!confirm('Install firmware '+version+' and restart SkyAttitude?'))return;
 startingInstall=true;
 $('installError').hidden=true;
 showUpdate(sample.updateStatus,version,true,'running');
 try{await post('/api/update/install',new URLSearchParams({version}));}
 catch(e){$('installError').textContent=e.message;$('installError').hidden=false;}
 finally{startingInstall=false;}
};
function showUpdate(status, version, canInstall, install){
 const busy=startingInstall||install==='running'||install==='restarting';
 $('installUpdate').hidden=!canInstall||busy;
 $('releaseLink').hidden=status!=='available'||busy||!!canInstall;
 $('updateStatus').textContent=busy?'Installing firmware. Keep the device powered while it restarts.':install==='failed'?'Installation failed. The current firmware is still running.':status==='available'?'Firmware '+version+' is available.'+(canInstall?'':' Download SkyAttitude-ota.bin, then upload it above.'):status==='current'?'Firmware is up to date.':status==='unavailable'?'Could not check for updates. The device will retry.':status==='pending'?'Checking for updates…':'';
}
async function refresh(){try{const r=await fetch('/api/status',{cache:'no-store',signal:AbortSignal.timeout(1800)});if(!r.ok)throw Error();const previousStyle=sample?.style,previousRotation=sample?.rotation;sample=await r.json();if(loaded&&Number($('rotation').value)===previousRotation)$('rotation').value=sample.rotation;if(loaded&&Number($('style').value)===previousStyle)$('style').value=sample.style;receivedAt=Date.now();const turn=sample.style===4;$('label1').textContent='Pitch';$('label2').textContent='Roll';$('pitch').textContent=sample.valid?sample.pitch.toFixed(1)+'°':'—';$('roll').textContent=sample.valid?sample.roll.toFixed(1)+'°':'—';$('state').textContent=sample.demo?'DEMO — generated motion':sample.calibrating?'Calibrating — keep still':sample.valid?'Live onboard sensor':'Sensor unavailable or awaiting calibration';$('battery').textContent=sample.battery>=0?'Battery '+sample.battery+'%':'USB power / battery unavailable';$('calibrate').disabled=sample.demo;$('network').textContent=sample.network;$('version').textContent=sample.version;showUpdate(sample.updateStatus,sample.latestVersion,sample.canInstallUpdate,sample.installStatus);if(!loaded){$('brightness').value=sample.brightness;$('brightnessValue').textContent=sample.brightness;$('rotation').value=sample.rotation;$('style').value=sample.style;$('reversePitch').checked=sample.reversePitch===true;$('reverseRoll').checked=sample.reverseRoll===true;$('demo').checked=sample.demo;loaded=true}}catch(e){showUpdate();$('state').textContent='Connection lost — readings unavailable';$('pitch').textContent='—';$('roll').textContent='—';$('calibrate').disabled=true;receivedAt=0}draw();setTimeout(refresh,350)}refresh();
</script></body></html>)HTML";

static const char UPDATE_PAGE[] PROGMEM = R"HTML(<!doctype html><html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1"><title>SkyAttitude firmware update</title><style>:root{color-scheme:dark}body{background:#071018;color:#e6edf5;font:17px system-ui;max-width:650px;margin:40px auto;padding:20px}a{color:#6ad5ff}p{line-height:1.6}button,input{font:inherit;margin:12px 0}button{background:#6ad5ff;color:#071018;border:0;padding:12px 20px;border-radius:8px}progress{display:block;width:100%;height:24px}#result{min-height:60px}</style></head><body><a href="/">← SkyAttitude</a><h1>Update firmware</h1><p>Select the SkyAttitude ESP32-S3 <strong>application .bin</strong> file. Do not select a merged USB-flashing image, bootloader or partition file. Keep the device powered until it restarts.</p><form id="upload"><input id="file" type="file" accept=".bin" required><br><button id="submit" type="submit">Upload and restart</button></form><progress id="progress" max="100" value="0"></progress><p id="result" role="status" aria-live="polite"></p><script>
const token='%TOKEN%';const form=document.getElementById('upload'),button=document.getElementById('submit'),result=document.getElementById('result'),progress=document.getElementById('progress');
form.onsubmit=e=>{e.preventDefault();const file=document.getElementById('file').files[0];if(!file||!file.name.toLowerCase().endsWith('.bin')){result.textContent='Choose an application .bin file.';return}button.disabled=true;progress.value=0;result.textContent='Uploading…';const data=new FormData();data.append('firmware',file);const xhr=new XMLHttpRequest();xhr.open('POST','/update');xhr.setRequestHeader('X-SkyAttitude-Token',token);xhr.setRequestHeader('X-Firmware-Size',String(file.size));xhr.timeout=180000;xhr.upload.onprogress=e=>{if(e.lengthComputable){progress.value=Math.round(e.loaded/e.total*100);result.textContent=progress.value===100?'Upload received; verifying firmware…':'Uploading '+progress.value+'%'}};xhr.onload=()=>{let body;try{body=JSON.parse(xhr.responseText)}catch(e){body={error:'Unexpected device response. Reload and try again.'}}if(xhr.status===200&&body.ok){progress.value=100;result.textContent='Firmware verified. Restarting — this page will return to the instrument shortly.';setTimeout(()=>location.href='/',12000)}else{result.textContent=body.error||'Upload failed. The existing firmware remains selected.';button.disabled=false}};xhr.onerror=xhr.ontimeout=xhr.onabort=()=>{result.textContent='Upload interrupted. Check the connection and device status before retrying.';button.disabled=false};xhr.send(data)};
</script></body></html>)HTML";

bool cardinal(unsigned value) { return value == 0 || value == 90 || value == 180 || value == 270; }
bool unsignedArg(const char *key, unsigned &value) {
    if (!web.hasArg(key)) return false;
    const String s = web.arg(key);
    if (s.isEmpty() || s.length() > 3) return false;
    value = 0;
    for (unsigned i = 0; i < s.length(); ++i) {
        if (s[i] < '0' || s[i] > '9') return false;
        value = value * 10 + (s[i] - '0');
    }
    return true;
}
void json(int code, const char *body) {
    web.sendHeader("Cache-Control", "no-store");
    web.send(code, "application/json", body);
}
bool authorizedMutation() {
    if (web.header("X-SkyAttitude-Token") == csrf) return true;
    json(403, "{\"error\":\"Reload this device page before changing settings.\"}");
    return false;
}
bool directInstallBusy() {
    const auto state = release_check::installStatus();
    return state == release_check::Install::Running || state == release_check::Install::Restarting;
}
void loadSettings() {
    Preferences p;
    if (!p.begin("skyattitude", true)) return;
    settings.brightness = p.getUChar("brightness", 200);
    settings.rotation = p.getUShort("rotation", 0);
    settings.style = p.getUChar("style", 0);
    if (settings.style > 7) settings.style = 0;
    settings.reversePitch = p.getUChar("reversePitch", 0) == 1;
    settings.reverseRoll = p.getUChar("reverseRoll", 0) == 1;
    // Demo deliberately never starts automatically after a reboot.
    settings.demo = false;
    p.end();
    if (settings.brightness < 10) settings.brightness = 200;
    if (!cardinal(settings.rotation)) settings.rotation = 0;
}
void failUpload(int code, const char *error) {
    if (uploadState.active) Update.abort();
    uploadState.active = false;
    uploadState.complete = false;
    uploadState.rejected = true;
    uploadState.code = code;
    uploadState.error = error;
}
void receiveUpload() {
    HTTPUpload &file = web.upload();
    if (file.status == UPLOAD_FILE_START) {
        if (uploadState.seen) {
            failUpload(400, "Upload one firmware file per request.");
            return;
        }
        uploadState = UploadState{};
        uploadState.seen = true;
        uploadState.lastActivity = millis();
        // This check must precede Update.begin/write: the final POST handler is
        // called only after the body has already passed through this callback.
        if (web.header("X-SkyAttitude-Token") != csrf) {
            failUpload(403, "Reload the update page before uploading."); return;
        }
        if (rebootAt || Update.isRunning() || directInstallBusy()) {
            failUpload(409, "An update or restart is already in progress."); return;
        }
        String filename = file.filename;
        filename.toLowerCase();
        const esp_partition_t *partition = esp_ota_get_next_update_partition(nullptr);
        if (file.name != "firmware" || !filename.endsWith(".bin") || !partition ||
            !firmware_upload::parseSize(web.header("X-Firmware-Size").c_str(), partition->size, uploadState.expected)) {
            failUpload(400, "Choose an application .bin that fits the device OTA partition."); return;
        }
    } else if (file.status == UPLOAD_FILE_WRITE) {
        if (!uploadState.seen || uploadState.rejected) return;
        uploadState.lastActivity = millis();
        if (file.currentSize > uploadState.expected - uploadState.received) {
            failUpload(400, "Firmware is larger than the declared file size."); return;
        }
        uploadState.received += file.currentSize;
        size_t offset = 0;
        while (uploadState.prefixSize < sizeof(uploadState.prefix) && offset < file.currentSize)
            uploadState.prefix[uploadState.prefixSize++] = file.buf[offset++];
        if (!uploadState.active && uploadState.prefixSize == sizeof(uploadState.prefix)) {
            if (!firmware_upload::applicationPrefix(uploadState.prefix, uploadState.prefixSize)) {
                failUpload(400, "Not an ESP32-S3 application image. Merged images and bootloaders are not supported."); return;
            }
            if (!Update.begin(uploadState.expected, U_FLASH)) {
                failUpload(500, "Could not begin firmware update."); return;
            }
            uploadState.active = true;
            if (Update.write(uploadState.prefix, uploadState.prefixSize) != uploadState.prefixSize) {
                failUpload(500, "Could not write firmware header."); return;
            }
        }
        if (uploadState.active && file.currentSize > offset &&
            Update.write(file.buf + offset, file.currentSize - offset) != file.currentSize - offset)
            failUpload(500, "Firmware write failed; existing firmware remains selected.");
    } else if (file.status == UPLOAD_FILE_END) {
        if (uploadState.rejected) return;
        if (!uploadState.active || uploadState.received != uploadState.expected || file.totalSize != uploadState.expected) {
            failUpload(400, "Firmware upload is incomplete."); return;
        }
        // Do not activate until the whole multipart request completes successfully.
        uploadState.complete = true;
    } else if (file.status == UPLOAD_FILE_ABORTED) {
        failUpload(400, "Firmware upload interrupted.");
        uploadState.seen = false; // A disconnected request might have no final handler.
    }
}
void completeUpload() {
        if (web.header("X-SkyAttitude-Token") != csrf)
            failUpload(403, "Reload the update page before uploading.");
        if (!uploadState.rejected && uploadState.complete && uploadState.active) {
            // Exact byte count, image checksum/hash and boot partition validation.
            // Update.end() ultimately calls esp_ota_set_boot_partition(), which
            // verifies the image before selecting the new slot.
            if (Update.end(false)) {
                uploadState.active = false;
                json(200, "{\"ok\":true}");
                rebootAt = millis() + 2000;
                uploadState = UploadState{};
                return;
            }
            failUpload(400, "Firmware verification failed; existing firmware remains selected.");
        }
        JsonDocument doc;
        doc["error"] = uploadState.error;
        String body;
        serializeJson(doc, body);
        json(uploadState.code, body.c_str());
        if (uploadState.active) Update.abort();
        uploadState = UploadState{};

}
void configureRoutes() {
    const char *headers[] = {"X-SkyAttitude-Token", "X-Firmware-Size"};
    web.collectHeaders(headers, 2);
    web.on("/update", HTTP_GET, []() {
        String html = FPSTR(UPDATE_PAGE);
        html.replace("%TOKEN%", csrf);
        web.sendHeader("Cache-Control", "no-store");
        web.sendHeader("X-Frame-Options", "DENY");
        web.send(200, "text/html; charset=utf-8", html);
    });
    web.on("/update", HTTP_POST, completeUpload, receiveUpload);
    web.on("/api/update/install", HTTP_POST, []() {
        if (!authorizedMutation()) return;
        if (uploadState.seen || rebootAt || Update.isRunning() ||
            !release_check::requestInstall(web.arg("version").c_str())) {
            json(409, "{\"error\":\"The update is unavailable or an installation is already in progress.\"}");
            return;
        }
        json(202, "{\"ok\":true}");
    });
    web.on("/", HTTP_GET, []() {
        String html = FPSTR(PAGE);
        html.replace("%TOKEN%", csrf);
        web.sendHeader("Cache-Control", "no-store");
        web.sendHeader("X-Frame-Options", "DENY");
        web.send(200, "text/html; charset=utf-8", html);
    });
    web.on("/api/status", HTTP_GET, []() {
        JsonDocument doc;
        doc["pitch"] = pitch;
        doc["roll"] = roll;
        doc["turnRate"] = turnRate;
        doc["slip"] = slip;
        doc["style"] = settings.style;
        doc["reversePitch"] = settings.reversePitch;
        doc["reverseRoll"] = settings.reverseRoll;
        doc["valid"] = valid && millis() - publishedAt < 1000;
        doc["calibrating"] = calibrating;
        doc["battery"] = battery;
        doc["brightness"] = settings.brightness;
        doc["rotation"] = settings.rotation;
        doc["demo"] = settings.demo;
        doc["version"] = FW_VERSION;
        const auto release = release_check::result();
        using ReleaseStatus = release_check::Status;
        doc["updateStatus"] = release.status == ReleaseStatus::Available ? "available" :
            release.status == ReleaseStatus::Current ? "current" :
            release.status == ReleaseStatus::Unavailable ? "unavailable" : "pending";
        doc["latestVersion"] = String(release.version);
        doc["canInstallUpdate"] = release.status == ReleaseStatus::Available && release.sha256[0];
        const auto install = release_check::installStatus();
        using InstallStatus = release_check::Install;
        doc["installStatus"] = install == InstallStatus::Running ? "running" :
            install == InstallStatus::Failed ? "failed" :
            install == InstallStatus::Restarting ? "restarting" : "idle";
        doc["network"] = statusText;
        if (web.arg("diagnostics") == "1") {
            doc["ota"] = otaEnabled;
            doc["sensorStatus"] = sensorStatus;
            doc["sensorDiagnostics"] = imu_diagnostics();
            const auto touch = display::touchDiagnostics();
            auto td = doc["touchDiagnostics"].to<JsonObject>();
            td["polls"] = touch.polls;
            td["readFailures"] = touch.readFailures;
            td["maxGapMs"] = touch.maxGapMs;
            td["maxFrameMs"] = touch.maxFrameMs;
            td["queueOverflows"] = touch.queueOverflows;
            td["lastContacts"] = touch.lastContacts;
        }
        String body;
        serializeJson(doc, body);
        json(200, body.c_str());
    });
    web.on("/api/settings", HTTP_POST, []() {
        if (!authorizedMutation()) return;
        unsigned brightness, rotation, demo;
        unsigned style = settings.style;
        unsigned reversePitch = settings.reversePitch;
        unsigned reverseRoll = settings.reverseRoll;
        const bool hasReversePitch = web.hasArg("reversePitch");
        const bool hasReverseRoll = web.hasArg("reverseRoll");
        if (!unsignedArg("brightness", brightness) || brightness < 10 || brightness > 255 ||
            !unsignedArg("rotation", rotation) || !cardinal(rotation) ||
            !unsignedArg("demo", demo) || demo > 1 ||
            (web.hasArg("style") && (!unsignedArg("style", style) || style > 7)) ||
            (hasReversePitch && (!unsignedArg("reversePitch", reversePitch) || reversePitch > 1)) ||
            (hasReverseRoll && (!unsignedArg("reverseRoll", reverseRoll) || reverseRoll > 1))) {
            json(400, "{\"error\":\"Invalid display or demo setting.\"}");
            return;
        }
        Preferences p;
        if (!p.begin("skyattitude", false)) {
            json(500, "{\"error\":\"Settings storage unavailable.\"}"); return;
        }
        const bool savedBrightness = p.putUChar("brightness", static_cast<uint8_t>(brightness)) == sizeof(uint8_t);
        const bool savedRotation = p.putUShort("rotation", static_cast<uint16_t>(rotation)) == sizeof(uint16_t);
        const bool savedStyle = p.putUChar("style", static_cast<uint8_t>(style)) == sizeof(uint8_t);
        const bool savedPitch = !hasReversePitch ||
            p.putUChar("reversePitch", static_cast<uint8_t>(reversePitch)) == sizeof(uint8_t);
        const bool savedRoll = !hasReverseRoll ||
            p.putUChar("reverseRoll", static_cast<uint8_t>(reverseRoll)) == sizeof(uint8_t);
        p.end();
        if (!savedBrightness || !savedRotation || !savedStyle || !savedPitch || !savedRoll) {
            json(500, "{\"error\":\"Could not save settings.\"}"); return;
        }
        settings.brightness = static_cast<uint8_t>(brightness);
        settings.rotation = static_cast<uint16_t>(rotation);
        settings.demo = demo != 0;
        settings.style = static_cast<uint8_t>(style);
        settings.reversePitch = reversePitch == 1;
        settings.reverseRoll = reverseRoll == 1;
        json(200, "{\"ok\":true}");
    });
    web.on("/api/calibrate", HTTP_POST, []() {
        if (!authorizedMutation()) return;
        if (settings.demo || !calibrateCb || !calibrateCb()) {
            json(409, "{\"error\":\"Calibration unavailable. Turn demo off and check that the motion sensor is responding.\"}");
            return;
        }
        json(202, "{\"ok\":true}");
    });
    web.onNotFound([]() { json(404, "{\"error\":\"Not found\"}"); });
}
void stopServices() {
    if (uploadState.active) Update.abort();
    uploadState = UploadState{};
    if (webUp) { web.stop(); webUp = false; }
    if (otaUp) { ArduinoOTA.end(); otaUp = false; }
    if (mdnsUp) { MDNS.end(); mdnsUp = false; }
}
}

void attitude_web_begin() {
    loadSettings();
    snprintf(csrf, sizeof(csrf), "%08lx%08lx%08lx%08lx", (unsigned long)esp_random(),
             (unsigned long)esp_random(), (unsigned long)esp_random(), (unsigned long)esp_random());
    configureRoutes();
    wm.setConfigPortalBlocking(false);
    wm.setConnectTimeout(8);
    wm.setTitle("SkyAttitude");
    wm.setCustomHeadElement("<style>body{background:#071018;color:#e6edf5;font-family:system-ui}h1,h2,a{color:#6ad5ff}button{background:#6ad5ff;color:#071018;border-radius:8px}</style>");
    wm.setSaveConfigCallback([]() { rebootAt = millis() + 2000; });
    WiFi.mode(WIFI_STA);
    WiFi.setHostname(BOARD_HOSTNAME);
    WiFi.setAutoReconnect(true);
    WiFi.begin(); // Start saved credentials asynchronously; don't hold up the instrument.
    disconnectedAt = millis();
}

void attitude_web_loop() {
    const uint32_t now = millis();
    // Recover from malformed/disconnected multipart requests that never reached
    // a final POST handler. The active slot was never selected in this case.
    if (uploadState.seen && now - uploadState.lastActivity > 15000) {
        if (uploadState.active) Update.abort();
        uploadState = UploadState{};
    }
    if (portalUp) wm.process();
    if (!rebootAt && release_check::installStatus() == release_check::Install::Restarting)
        rebootAt = now + 2000;
    if (rebootAt && (int32_t)(now - rebootAt) >= 0) ESP.restart();
    if (WiFi.status() != WL_CONNECTED) {
        if (webUp) { stopServices(); disconnectedAt = now; }
        if (!portalUp && now - disconnectedAt >= CONNECT_GRACE_MS) {
            stopServices();
            wm.startConfigPortal(BOARD_SETUP_AP);
            portalUp = true;
        }
        if (portalUp) snprintf(statusText, sizeof(statusText), "Wi-Fi setup: %s / 192.168.4.1", BOARD_SETUP_AP);
        else snprintf(statusText, sizeof(statusText), "Connecting Wi-Fi; instrument works offline");
        return;
    }
    // WiFiManager owns port 80 while setup is active; never start both servers.
    if (rebootAt) return;
    if (portalUp) { wm.stopConfigPortal(); portalUp = false; }
    if (!webUp) {
        web.begin(); webUp = true;
        release_check::start();
        mdnsUp = MDNS.begin(BOARD_HOSTNAME);
        if (mdnsUp) MDNS.addService("http", "tcp", 80);
        if (otaEnabled) {
            ArduinoOTA.setHostname(BOARD_HOSTNAME);
            ArduinoOTA.setPassword(SKYATTITUDE_OTA_PASSWORD);
            ArduinoOTA.setMdnsEnabled(false);
            ArduinoOTA.begin();
            otaUp = true;
        }
    }
    const String ip = WiFi.localIP().toString();
    snprintf(statusText, sizeof(statusText), "http://%s.local / %s", BOARD_HOSTNAME, ip.c_str());
    web.handleClient();
    if (otaUp && !uploadState.seen && !directInstallBusy()) ArduinoOTA.handle();
}

const AttitudeSettings &attitude_web_settings() { return settings; }

bool attitude_web_save_style(uint8_t style) {
    if (style > 7) return false;
    if (style == settings.style) return true;
    Preferences p;
    if (!p.begin("skyattitude", false)) return false;
    const bool saved = p.putUChar("style", style) == sizeof(style);
    p.end();
    if (saved) settings.style = style;
    return saved;
}
bool attitude_web_save_rotation(uint16_t rotation) {
    if (!cardinal(rotation)) return false;
    if (rotation == settings.rotation) return true;
    Preferences p;
    if (!p.begin("skyattitude", false)) return false;
    const bool rotationSaved = p.putUShort("rotation", rotation) == sizeof(rotation);
    p.end();
    if (rotationSaved) settings.rotation = rotation;
    return rotationSaved;
}
void attitude_web_publish(float newPitch, float newRoll, bool newValid, bool newCalibrating, int batteryPercent, float newTurnRate, float newSlip) {
    const bool finite = isfinite(newPitch) && isfinite(newRoll) && isfinite(newTurnRate) && isfinite(newSlip);
    turnRate = finite ? newTurnRate : 0;
    slip = finite ? newSlip : 0;
    pitch = finite ? newPitch : 0;
    roll = finite ? newRoll : 0;
    valid = newValid && finite;
    calibrating = newCalibrating;
    battery = batteryPercent >= 0 && batteryPercent <= 100 ? batteryPercent : -1;
    publishedAt = millis();
}
void attitude_web_set_calibrate_cb(bool (*cb)()) { calibrateCb = cb; }
const char *attitude_web_status() { return statusText; }
bool attitude_web_is_online() { return webUp; }
bool attitude_web_update_busy() { return uploadState.seen || rebootAt || directInstallBusy() || Update.isRunning(); }

void attitude_web_set_sensor_status(const char *message) { snprintf(sensorStatus, sizeof(sensorStatus), "%s", message ? message : ""); }
