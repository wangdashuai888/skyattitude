#include "../src/attitude_filter.h"
#include <cassert>
#include <cstdio>
#include <limits>
using attitude::Filter;
using attitude::Vec3;

static uint32_t calibrate(Filter &f, Vec3 a={0,1,0}, Vec3 w={0,0,0},uint32_t start=0) {
    for (uint32_t t=start;t<=start+2200;t+=8) f.update(a,w,t);
    assert(f.state(start+2200).valid);
    return start+2200;
}
static void near(float value,float target,float tolerance=0.15f) {
    if (!(std::fabs(value-target)<tolerance)) {
        std::fprintf(stderr,"Expected %.4f +/- %.4f, got %.4f\n",target,tolerance,value);
        assert(false);
    }
}
static Vec3 acceleration(float pitch,float roll) {
    constexpr float radians=0.01745329252f;
    pitch*=radians; roll*=radians;
    return {-std::sin(roll)*std::cos(pitch),std::cos(roll)*std::cos(pitch),-std::sin(pitch)};
}

int main() {
    Filter f;
    assert(!f.state(0).valid);
    assert(!f.requestCalibration(0));
    uint32_t t=calibrate(f,{0,1,0},{0.6f,-0.4f,0.3f});
    near(f.state(t).pitch,0); near(f.state(t).roll,0);
    assert(!f.state(t+Filter::STALE_MS+1).valid);
    // Recovery after a long scheduling/I2C gap seeds from acceleration, never
    // integrates an arbitrarily long interval with the latest rate.
    t+=300; f.update({0,1,0},{0.6f,-0.4f,0.3f},t);
    assert(f.state(t).valid); near(f.state(t).roll,0);
    // Static 30-degree right bank (negative screen-right acceleration).
    for (int i=0;i<900;++i) {t+=8; f.update({-0.5f,0.8660254f,0},{0.6f,-0.4f,0.3f},t);}
    near(f.state(t).roll,30);
    // Nose-up 20 degrees.
    for (int i=0;i<900;++i) {t+=8; f.update({0,0.9396926f,-0.3420201f},{0.6f,-0.4f,0.3f},t);}
    near(f.state(t).pitch,20); near(f.state(t).roll,0);
    // Coupled pitch and bank, including inverted and wraparound attitudes.
    Filter combined; uint32_t combinedTime=calibrate(combined);
    const float poses[][2]={{35,65},{-25,-70},{15,170},{15,-170},{89,40}};
    for (const auto &pose: poses) {
        for (int i=0;i<1400;++i) {
            combinedTime+=8; combined.update(acceleration(pose[0],pose[1]),{},combinedTime);
        }
        const auto state=combined.state(combinedTime);
        assert(state.valid); near(state.pitch,pose[0]); near(state.roll,pose[1],0.25f);
    }
    // Re-leveling must hide attitude during collection and establish a new
    // orthogonal reference, even with both pitch and roll offsets present.
    const Vec3 newLevel=acceleration(12,18);
    for (int i=0;i<900;++i) { combinedTime+=8; combined.update(newLevel,{},combinedTime); }
    assert(combined.requestCalibration(combinedTime));
    assert(!combined.state(combinedTime).valid && combined.state(combinedTime).calibrating);
    for (int i=0;i<280;++i) { combinedTime+=8; combined.update(newLevel,{},combinedTime); }
    assert(combined.state(combinedTime).valid);
    near(combined.state(combinedTime).pitch,0); near(combined.state(combinedTime).roll,0);
    // A second request works and motion resets (rather than completes) its window.
    assert(combined.requestCalibration(combinedTime));
    for (int i=0;i<80;++i) { combinedTime+=8; combined.update(newLevel,{},combinedTime); }
    combinedTime+=8; combined.update(newLevel,{0,0,20},combinedTime);
    for (int i=0;i<200;++i) { combinedTime+=8; combined.update(newLevel,{},combinedTime); }
    assert(!combined.state(combinedTime).valid && combined.state(combinedTime).calibrating);
    for (int i=0;i<80;++i) { combinedTime+=8; combined.update(newLevel,{},combinedTime); }
    assert(combined.state(combinedTime).valid);
    // Pure gyro propagation when acceleration magnitude is untrustworthy.
    Filter gyro; t=calibrate(gyro);
    for (int i=0;i<125;++i) { t+=8; gyro.update({0,2,0},{0,0,-30},t); }
    near(gyro.state(t).roll,30,0.1f);
    assert(gyro.requestCalibration(t)); // touching/movement queues, not rejects
    // Face-flat startup is supported; moving startup must not become valid.
    Filter flat,moving;
    for (uint32_t n=0;n<4000;n+=8) {
        flat.update({0,0,1},{},n); moving.update({0,1,0},{0,0,25},n);
    }
    assert(flat.state(3992).valid && !moving.state(3992).valid);
    near(flat.state(3992).pitch,0); near(flat.state(3992).roll,0);
    // PCB X/Y mounting is removed by the level basis.
    Filter turned; t=calibrate(turned,{1,0,0});
    near(turned.state(t).roll,0); near(turned.state(t).pitch,0);
    // NaNs never refresh sensor freshness.
    turned.update({std::numeric_limits<float>::quiet_NaN(),1,0},{},t+300);
    assert(!turned.state(t+300).valid);
    // millis rollover: elapsed-time checks must use unsigned differences.
    Filter wrap; t=calibrate(wrap,{0,1,0},{},0xFFFFF000u);
    wrap.update({0,1,0},{},t+2200u);
    assert(wrap.state(t+2200u).valid);
    // Regression: realistic stationary jitter repeatedly exceeded the old
    // first-sample thresholds, and a short web/render pause discarded all work.
    Filter jitter;
    uint32_t jitterTime=0;
    for (int i=0;i<65;++i) {
        jitterTime+=(i==20 ? 350u : 40u);
        const float sign=(i%2) ? 1.0f : -1.0f;
        jitter.update({sign*0.018f,1,0},{0.6f+sign*0.55f,-0.4f,0.3f},jitterTime);
    }
    assert(jitter.state(jitterTime).valid);
    // A second calibration tolerates small oscillations without accepting a
    // sustained rate as new gyro bias.
    Filter handheld;
    uint32_t handTime=calibrate(handheld);
    assert(handheld.requestCalibration(handTime));
    for (int i=0;i<60;++i) {
        handTime+=40;
        const float sign=(i%2) ? 1.0f : -1.0f;
        const float rate=(i%14<2) ? sign*2.5f : 0.0f;
        const float tremor=(i%14<2) ? sign*0.05f : sign*0.027f;
        handheld.update({tremor,1,0},{0,rate,0},handTime);
    }
    assert(handheld.state(handTime).valid && handheld.calibrationGeneration()==2);
    assert(handheld.requestCalibration(handTime));
    for (int i=0;i<65;++i) {
        handTime+=40;
        handheld.update({0,1,0},{0,2.5f,0},handTime);
    }
    assert(handheld.state(handTime).calibrating && handheld.calibrationGeneration()==2);
    // Initial no-reference startup remains bounded while handheld and moving.
    Filter startup;
    for (uint32_t n=0;n<=13000;n+=40) startup.update({0,0,1},{0,0,25},n);
    assert(!startup.state(13000).valid && !startup.state(13000).calibrating);
    assert(std::strcmp(startup.status(13000),"Hold still, then retry")==0);
    assert(startup.requestCalibration(13000)); // moving retry waits for stillness
    startup.update({0,0,1},{},13040);
    assert(startup.requestCalibration(13040)); // duplicate must not reset window
    calibrate(startup,{0,0,1},{},13080);
    assert(startup.calibrationGeneration()==1);
    // Power cycle: persisted reference and bias survive; arbitrary startup pose
    // is measured immediately, rather than silently becoming the new level.
    attitude::CalibrationRecord record{};
    Filter original; calibrate(original,{0,1,0},{0.6f,-0.4f,0.3f});
    assert(original.calibrationRecord(90,record));
    Filter rebooted;
    assert(rebooted.restoreCalibration(record,90));
    assert(!rebooted.state(0).valid);
    rebooted.update(acceleration(-40,110),{0.6f,-0.4f,0.3f},16);
    assert(rebooted.state(16).valid && !rebooted.state(16).calibrating);
    near(rebooted.state(16).pitch,-40); near(rebooted.state(16).roll,110);
    assert(rebooted.calibrationGeneration()==0); // restoring must not rewrite NVS
    Filter flatReboot;
    assert(flatReboot.restoreCalibration(record,90));
    flatReboot.update({0,0,1},{0.6f,-0.4f,0.3f},16);
    assert(flatReboot.state(16).valid && !flatReboot.state(16).calibrating);
    near(flatReboot.state(16).pitch,-90);
    // Corrupt, incompatible, wrong-mount and physically impossible records fail
    // closed. Recomputed checksum does not bypass semantic validation.
    auto bad=record; bad.up[0]+=0.1f;
    assert(!attitude::validCalibration(bad,90));
    assert(!attitude::validCalibration(record,0));
    bad=record; bad.version=3; bad.checksum=attitude::calibrationChecksum(bad);
    assert(!attitude::validCalibration(bad,90));
    bad=record; bad.up[0]=std::numeric_limits<float>::quiet_NaN(); bad.checksum=attitude::calibrationChecksum(bad);
    assert(!attitude::validCalibration(bad,90));
    bad=record; bad.up[1]=2; bad.checksum=attitude::calibrationChecksum(bad);
    assert(!attitude::validCalibration(bad,90));
    bad=record; bad.bias[0]=25; bad.checksum=attitude::calibrationChecksum(bad);
    assert(!attitude::validCalibration(bad,90));
    // Failed manual recalibration keeps the previous reference, but cannot
    // revive a frozen pose or mask absent sensor data as a valid attitude.
    Filter retry; uint32_t retryTime=calibrate(retry);
    assert(retry.requestCalibration(retryTime));
    for (int i=0;i<280;++i) { retryTime+=40; retry.update(acceleration(20,30),{0,0,25},retryTime); }
    retryTime+=1000; retry.tick(retryTime);
    assert(!retry.state(retryTime).valid);
    assert(std::strcmp(retry.status(retryTime),"Waiting for sensor data")==0);
    retryTime+=8; retry.update(acceleration(20,30),{},retryTime);
    assert(retry.state(retryTime).valid && !retry.state(retryTime).calibrating);
    near(retry.state(retryTime).pitch,20); near(retry.state(retryTime).roll,30);
    assert(std::strcmp(retry.status(retryTime),"Timed out; old level kept")==0);
    // Every cardinal orientation has a known orthonormal reference, including
    // face-up/down. Nonzero motions check pitch/roll axes, not just zero output.
    const Vec3 ups[]={{0,1,0},{0,-1,0},{1,0,0},{-1,0,0},{0,0,1},{0,0,-1}};
    const Vec3 rights[]={{1,0,0},{-1,0,0},{0,-1,0},{0,1,0},{1,0,0},{1,0,0}};
    const Vec3 normals[]={{0,0,1},{0,0,1},{0,0,1},{0,0,1},{0,-1,0},{0,1,0}};
    for (unsigned i=0;i<6;++i) {
        Filter any; uint32_t now=calibrate(any,ups[i]);
        near(any.state(now).pitch,0); near(any.state(now).roll,0);
        attitude::CalibrationRecord saved{};
        assert(any.calibrationRecord(270,saved));
        assert(saved.version==2 && attitude::validCalibration(saved,270));
        const Vec3 local=acceleration(23,-37);
        const Vec3 actual=attitude::add(attitude::add(attitude::scale(rights[i],local.x),
                            attitude::scale(ups[i],local.y)),attitude::scale(normals[i],local.z));
        now+=300; any.update(actual,{},now);
        assert(any.state(now).valid);
        near(any.state(now).pitch,23); near(any.state(now).roll,-37);
        Filter powerCycle;
        assert(powerCycle.restoreCalibration(saved,270));
        powerCycle.update(actual,{},8);
        near(powerCycle.state(8).pitch,23); near(powerCycle.state(8).roll,-37);
        assert(powerCycle.state(8).valid && !powerCycle.state(8).calibrating);
    }
    // Near the formerly singular face-flat poses, zero and restored zero are
    // finite even with tiny offsets/noise. Tilted and inverted poses also work.
    const Vec3 difficult[]={{0.000001f,0.000001f,1},{-0.000001f,0.000001f,-1},
                           {0.2f,0.1f,0.9746794f},{-0.3f,-0.4f,-0.8660254f},
                           {0.2f,0.4876473f,0.85f}};
    for (Vec3 pose : difficult) {
        pose=attitude::unit(pose);
        Filter any; uint32_t now=calibrate(any,pose);
        near(any.state(now).pitch,0); near(any.state(now).roll,0);
        attitude::CalibrationRecord saved{}; assert(any.calibrationRecord(0,saved));
        Filter powerCycle; assert(powerCycle.restoreCalibration(saved,0));
        powerCycle.update(pose,{},8);
        near(powerCycle.state(8).pitch,0); near(powerCycle.state(8).roll,0);
        assert(powerCycle.state(8).valid);
    }
    // Existing v1 upright records still load with their prior axis convention.
    auto legacy=record; legacy.version=1; legacy.checksum=attitude::calibrationChecksum(legacy);
    Filter legacyBoot; assert(legacyBoot.restoreCalibration(legacy,90));
    legacyBoot.update(acceleration(25,-45),{},8);
    near(legacyBoot.state(8).pitch,25); near(legacyBoot.state(8).roll,-45);
    auto invalidLegacy=legacy; invalidLegacy.up[1]=0; invalidLegacy.up[2]=1;
    invalidLegacy.checksum=attitude::calibrationChecksum(invalidLegacy);
    assert(!attitude::validCalibration(invalidLegacy,90));
    assert(legacyBoot.requestCalibration(8));
    calibrate(legacyBoot,{0,0,-1},{},16);
    attitude::CalibrationRecord migrated{};
    assert(legacyBoot.calibrationRecord(90,migrated));
    assert(migrated.version==2 && attitude::validCalibration(migrated,90));
    // A moving press is accepted, holds the old reference until settled, then
    // sets the new pose to zero. Repeated presses cannot restart collection.
    Filter queued; uint32_t now=calibrate(queued);
    now+=8; queued.update({0,0,1},{0,0,25},now);
    assert(queued.requestCalibration(now));
    for (int i=0;i<15;++i) { now+=40; queued.update({0,0,1},{0,0,25},now); assert(queued.requestCalibration(now)); }
    assert(!queued.state(now).valid && queued.state(now).calibrating);
    for (int i=0;i<51;++i) {
        now+=40; queued.update({0,0,1},{},now);
        if (i<50) assert(queued.requestCalibration(now));
    }
    assert(queued.state(now).valid && !queued.state(now).calibrating);
    assert(queued.calibrationGeneration()==2);
    near(queued.state(now).pitch,0); near(queued.state(now).roll,0);
    // Pending retries also cannot extend the overall timeout indefinitely.
    now+=8; queued.update({0,0,1},{0,0,25},now);
    assert(queued.requestCalibration(now));
    const uint32_t requestTime=now;
    for (int i=0;i<299;++i) { now+=40; queued.update({0,0,1},{0,0,25},now); assert(queued.requestCalibration(now)); }
    now=requestTime+Filter::CALIBRATION_TIMEOUT_MS;
    queued.tick(now);
    assert(!queued.state(now).calibrating && !queued.state(now).valid);
    assert(queued.calibrationGeneration()==2); // failure must not overwrite saved zero
    now+=8; queued.update({0,0,1},{},now);
    assert(queued.state(now).valid);
    near(queued.state(now).pitch,0); near(queued.state(now).roll,0);
    // Canted gyro responds to yaw/roll rate, never to static bank angle.
    Filter tc; uint32_t tcNow=calibrate(tc,{0,1,0},{0.6f,-0.4f,0.3f});
    near(tc.state(tcNow).turnRate,0); near(tc.state(tcNow).slip,0);
    tcNow+=8; tc.update({0,1,0},{0.6f,-3.4f,0.3f},tcNow);
    near(tc.state(tcNow).turnRate,3); near(tc.state(tcNow).slip,0);
    tcNow+=8; tc.update({0,1,0},{0.6f,2.6f,0.3f},tcNow);
    near(tc.state(tcNow).turnRate,-3);
    tcNow+=8; tc.update({0,1,0},{0.6f,-0.4f,-2.7f},tcNow);
    near(tc.state(tcNow).turnRate,1.73205f);
    tcNow+=8; tc.update(acceleration(0,12),{0.6f,-0.4f,0.3f},tcNow);
    near(tc.state(tcNow).turnRate,0); near(tc.state(tcNow).slip,12);
    tcNow+=8; tc.update(acceleration(0,-12),{0.6f,-0.4f,0.3f},tcNow);
    near(tc.state(tcNow).slip,-12);
    auto stale=tc.state(tcNow+Filter::STALE_MS+1);
    assert(!stale.valid); near(stale.turnRate,0); near(stale.slip,0);
    assert(tc.requestCalibration(tcNow));
    assert(!tc.state(tcNow).valid); near(tc.state(tcNow).turnRate,0);
    // Flat-face-up mounting uses its calibrated vertical axis for yaw.
    Filter flatTurn; uint32_t flatNow=calibrate(flatTurn,{0,0,1});
    flatNow+=8; flatTurn.update({0,0,1},{0,0,-3},flatNow);
    near(flatTurn.state(flatNow).turnRate,3); near(flatTurn.state(flatNow).slip,0);
    std::puts("attitude_filter: all tests passed");
}
