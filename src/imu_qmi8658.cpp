// Adapted from SkyGlass's QMI8658 I2C driver (see LICENSE).
// Register map/ranges: QST QMI8658C datasheet, sections 3.4 and 5.4-5.5:
// https://files.waveshare.com/wiki/ESP32-S3-Touch-LCD-1.28/QMI8658C.pdf
// Also checked against QMI8658A Rev A sections 5.3/5.5/5.6:
// https://files.waveshare.com/upload/5/5f/QMI8658A_Datasheet_Rev_A.pdf
// ODR code 6 is 112.1Hz on A, 125Hz on older C; integration uses elapsed time.
#include "imu_qmi8658.h"
#include "config.h"
#include <Arduino.h>
#include <Wire.h>
#include <Preferences.h>

namespace {
uint8_t address=0x6B;
bool ready=false;
uint16_t mount=0;
uint32_t lastPoll=0, enabledAt=0;
uint32_t lastGood=0, lastRecovery=0;
uint32_t recoveries=0, accepted=0, rejected=0;
int16_t rawAxes[6]{};
uint8_t lastStatus=0, revision=0;
char rangeStatus[64]{};
char diagnostics[256]{};
uint32_t lastSensorStamp=0;
bool haveSensorStamp=false;
attitude::Filter filter;
uint32_t attemptedSaveGeneration=0;
bool saveFailed=false;
const char *ioStatus="Waiting for sensor data";

void calibrationKey(char *key,size_t size) { snprintf(key,size,"cal%u",unsigned(mount)); }
void restoreLevel() {
    filter.reset(); attemptedSaveGeneration=0; saveFailed=false;
    Preferences prefs;
    if (!prefs.begin("skyatt-imu",true)) return;
    char key[12]; calibrationKey(key,sizeof(key));
    attitude::CalibrationRecord record{};
    const bool found=prefs.getBytesLength(key)==sizeof(record) &&
        prefs.getBytes(key,&record,sizeof(record))==sizeof(record);
    prefs.end();
    if (found && filter.restoreCalibration(record,mount))
        Serial.printf("[imu] restored saved level for mounting %u\n",unsigned(mount));
}
void saveLevel() {
    const uint32_t generation=filter.calibrationGeneration();
    if (generation==attemptedSaveGeneration) return;
    attemptedSaveGeneration=generation; // one write per successful calibration
    attitude::CalibrationRecord record{};
    if (!filter.calibrationRecord(mount,record)) return;
    Preferences prefs;
    saveFailed=!prefs.begin("skyatt-imu",false);
    if (!saveFailed) {
        char key[12]; calibrationKey(key,sizeof(key));
        saveFailed=prefs.putBytes(key,&record,sizeof(record))!=sizeof(record);
        prefs.end();
    }
    Serial.println(saveFailed ? "[imu] level usable but NVS save failed" : "[imu] calibration saved");
}

bool writeReg(uint8_t reg,uint8_t value) {
    Wire.beginTransmission(address); Wire.write(reg); Wire.write(value);
    return Wire.endTransmission()==0;
}
bool readReg(uint8_t reg,uint8_t *data,uint8_t size) {
    Wire.beginTransmission(address); Wire.write(reg);
    if (Wire.endTransmission(false)!=0) return false;
    if (Wire.requestFrom(address,size)!=size) {
        while (Wire.available()) Wire.read();
        return false;
    }
    for (uint8_t i=0;i<size;++i) data[i]=static_cast<uint8_t>(Wire.read());
    return true;
}
int16_t signedWord(const uint8_t *p) { return static_cast<int16_t>(uint16_t(p[0])|(uint16_t(p[1])<<8)); }
attitude::Vec3 rotate(attitude::Vec3 v) {
    switch (mount) {
    case 90: return {v.y,-v.x,v.z};
    case 180: return {-v.x,-v.y,v.z};
    case 270: return {-v.y,v.x,v.z};
    default: return v;
    }
}
}

bool imu_begin() {
    ready=false; haveSensorStamp=false; restoreLevel();
    ioStatus="Waiting for sensor data";
    Wire.begin(PIN_I2C_SDA,PIN_I2C_SCL,400000);
    const uint8_t candidates[]={0x6B,0x6A};
    for (uint8_t candidate : candidates) {
        address=candidate;
        uint8_t who=0;
        if (!readReg(0x00,&who,1) || who!=0x05) continue;
        // An ESP restart/OTA does not power-cycle the IMU. Clear retained
        // internal modes as well as configuration registers (datasheet 5.9).
        if (!writeReg(0x60,0xB0)) continue;
        delay(20);
        uint8_t resetResult=0;
        if (!readReg(0x4D,&resetResult,1) || resetResult!=0x80) continue;
        readReg(0x01,&revision,1);
        // Disable before reconfiguring. Both sensors share the same ODR.
        if (!writeReg(0x08,0x00) || !writeReg(0x02,0x40) ||
            !writeReg(0x14,0x00) ||  // FIFO bypass; normal data-ready registers
            !writeReg(0x09,0x00) ||  // disable motion engines retained over MCU reboot
            !writeReg(0x03,0x06) ||  // accelerometer +/-2g, ODR6, 16384 LSB/g
            !writeReg(0x04,0x56) ||  // gyroscope +/-512dps, ODR6, 64 LSB/dps
            !writeReg(0x06,0x00) ||  // software filter; hardware LPFs off
            !writeReg(0x08,0x03)) continue;
        const uint8_t registers[]={0x02,0x03,0x04,0x06,0x08,0x09,0x14};
        const uint8_t expected[]={0x40,0x06,0x56,0x00,0x03,0x00,0x00};
        bool verified=true;
        for (unsigned i=0;i<sizeof(registers);++i) {
            uint8_t value=0;
            if (!readReg(registers[i],&value,1) || value!=expected[i]) verified=false;
        }
        if (!verified) continue;
        ready=true; enabledAt=millis(); lastPoll=enabledAt;
        lastGood=enabledAt; lastRecovery=enabledAt;
        Serial.printf("[imu] QMI8658 at 0x%02X: %s\n",address,filter.status(enabledAt));
        return true;
    }
    Serial.println("[imu] QMI8658 unavailable; attitude invalid");
    return false;
}

void imu_update(uint32_t nowMs) {
    // Recover missing/frozen/saturated data, not only a missing WHO_AM_I.
    // Five seconds between attempts bounds disruption of touch and networking.
    if (nowMs-lastRecovery>=5000 && (!ready || nowMs-lastGood>=5000)) {
        ++recoveries;
        imu_begin();
        lastRecovery=millis();
        return;
    }
    if (ready) filter.tick(nowMs);
    // Gyro needs settling time after enable. No blocking delay or cross-core I2C.
    if (!ready || nowMs-enabledAt<250 || nowMs-lastPoll<8) return;
    lastPoll=nowMs;
    uint8_t status=0, before[3]{}, data[12]{}, after[3]{};
    if (!readReg(0x2E,&status,1)) { ioStatus="Sensor read failed"; return; }
    lastStatus=status;
    // An ordinary poll between samples must not erase the last actual error.
    if ((status&0x03)!=0x03) return;
    // Read the documented XYZ block directly, bracketed by timestamps to
    // reject a sample refreshed during the transaction.
    if (!readReg(0x30,before,3) || !readReg(0x35,data,sizeof(data)) || !readReg(0x30,after,3)) { ioStatus="Sensor read failed"; return; }
    if (memcmp(before,after,3)!=0) { ioStatus="Waiting for stable sample"; return; }
    const uint32_t stamp=uint32_t(before[0])|(uint32_t(before[1])<<8)|(uint32_t(before[2])<<16);
    if (haveSensorStamp && stamp==lastSensorStamp) { ioStatus="Sensor data not updating"; return; }
    lastSensorStamp=stamp; haveSensorStamp=true;
    for (unsigned i=0;i<6;++i) rawAxes[i]=signedWord(data+2*i);
    // Saturated axes cannot establish trustworthy attitude. A sustained overload
    // therefore becomes invalid through the same freshness timeout as I2C loss.
    for (uint8_t i=0;i<12;i+=2) {
        const int32_t value=signedWord(data+i);
        if (value>=32760 || value<=-32760) {
            ++rejected;
            const char *axes[]={"AX","AY","AZ","GX","GY","GZ"};
            snprintf(rangeStatus,sizeof(rangeStatus),"Sensor range: %s=%ld",axes[i/2],long(value));
            ioStatus=rangeStatus; return;
        }
    }
    attitude::Vec3 accel{signedWord(data)/16384.0f,signedWord(data+2)/16384.0f,signedWord(data+4)/16384.0f};
    attitude::Vec3 gyro{signedWord(data+6)/64.0f,signedWord(data+8)/64.0f,signedWord(data+10)/64.0f};
    if (attitude::norm(accel)<0.05f || attitude::norm(gyro)>880.0f) {
        ++rejected; ioStatus="Implausible sensor data"; return;
    }
    filter.update(rotate(accel),rotate(gyro),nowMs);
    lastGood=nowMs; ++accepted;
    ioStatus="Waiting for sensor data";
    saveLevel();
}

const char *imu_diagnostics() {
    snprintf(diagnostics,sizeof(diagnostics),
        "rev=%02X status=%02X raw A=%d,%d,%d G=%d,%d,%d accepted=%lu rejected=%lu recoveries=%lu age=%lums",
        unsigned(revision),unsigned(lastStatus),rawAxes[0],rawAxes[1],rawAxes[2],
        rawAxes[3],rawAxes[4],rawAxes[5],(unsigned long)accepted,
        (unsigned long)rejected,(unsigned long)recoveries,(unsigned long)(millis()-lastGood));
    return diagnostics;
}

AttitudeState imu_state() { return ready ? filter.state(millis()) : AttitudeState{}; }
bool imu_calibrate() { return ready && filter.requestCalibration(millis()); }
const char *imu_status() {
    if (!ready) return "Sensor not found";
    const uint32_t now=millis();
    if (now-enabledAt<250) return "Sensor warming up";
    const auto state=filter.state(now);
    if (state.valid && saveFailed) return "Level ready; save failed";
    const char *status=filter.status(now);
    if (strcmp(status,"Waiting for sensor data")==0) return ioStatus;
    return status;
}
void imu_set_mount(uint16_t degrees) {
    degrees%=360;
    if (degrees%90 || degrees==mount) return;
    mount=degrees; restoreLevel();
}
