#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>

struct AttitudeState {
    float pitch = 0, roll = 0;
    float turnRate = 0, slip = 0; // canted-gyro response (deg/s), apparent lateral tilt (deg)
    bool valid = false, calibrating = false;
};

// Portable gravity-vector complementary filter. Input is acceleration in g and
// angular velocity in degrees/second, in a right-handed sensor frame. Unlike
// integrating Euler angles, vector integration remains finite at +/-90 pitch.
// This is a demonstration tilt estimator, not an aircraft AHRS: sustained linear
// acceleration cannot be distinguished from gravity using these six axes alone.
namespace attitude {
struct Vec3 { float x = 0, y = 0, z = 0; };
inline Vec3 add(Vec3 a, Vec3 b) { return {a.x+b.x,a.y+b.y,a.z+b.z}; }
inline Vec3 scale(Vec3 a, float s) { return {a.x*s,a.y*s,a.z*s}; }
inline Vec3 sub(Vec3 a, Vec3 b) { return add(a,scale(b,-1)); }
inline float dot(Vec3 a, Vec3 b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
inline Vec3 cross(Vec3 a, Vec3 b) { return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x}; }
inline float norm(Vec3 a) { return std::sqrt(dot(a,a)); }
inline Vec3 unit(Vec3 a) { float n=norm(a); return n>0.00001f ? scale(a,1/n) : Vec3{0,1,0}; }
inline bool finite(Vec3 a) { return std::isfinite(a.x)&&std::isfinite(a.y)&&std::isfinite(a.z); }

// Explicit version and checksum reject partial/old NVS data. No bools or hidden
// padding are serialized; the format is local ESP32 little-endian IEEE754.
struct CalibrationRecord {
    uint32_t magic=0x53415454u, version=2, mount=0;
    float up[3]{}, bias[3]{};
    uint32_t checksum=0;
};
static_assert(sizeof(CalibrationRecord)==40,"Calibration format changed; bump version");
inline uint32_t calibrationChecksum(const CalibrationRecord &r) {
    const auto *bytes=reinterpret_cast<const unsigned char *>(&r);
    uint32_t hash=2166136261u;
    for (unsigned i=0;i<36;++i) { hash^=bytes[i]; hash*=16777619u; }
    return hash;
}
inline bool validCalibration(const CalibrationRecord &r,uint16_t mount) {
    const Vec3 up{r.up[0],r.up[1],r.up[2]}, bias{r.bias[0],r.bias[1],r.bias[2]};
    return r.magic==0x53415454u && (r.version==1 || r.version==2) && r.mount==mount &&
        r.mount<360 && r.mount%90==0 && r.checksum==calibrationChecksum(r) &&
        finite(up) && finite(bias) && norm(up)>0.98f && norm(up)<1.02f &&
        (r.version==2 || std::fabs(up.z)<0.85f) && norm(bias)<20;
}

class Filter {
public:
    static constexpr uint32_t STALE_MS = 250;
    static constexpr uint32_t CALIBRATION_TIMEOUT_MS = 12000;
    // Starts stationary calibration automatically. Any stationary orientation
    // may define zero; the reference axes remain fixed until recalibration.
    void reset() { *this = Filter(); }
    bool restoreCalibration(const CalibrationRecord &record,uint16_t mount) {
        if (!validCalibration(record,mount)) return false;
        reset();
        up_=unit({record.up[0],record.up[1],record.up[2]});
        bias_={record.bias[0],record.bias[1],record.bias[2]};
        basisVersion_=record.version; setBasis(); calibrated_=true; calibrating_=false;
        return true;
    }
    bool calibrationRecord(uint16_t mount,CalibrationRecord &record) const {
        if (!calibrated_ || calibrating_ || mount>=360 || mount%90) return false;
        record=CalibrationRecord{}; record.mount=mount; record.version=basisVersion_;
        record.up[0]=up_.x; record.up[1]=up_.y; record.up[2]=up_.z;
        record.bias[0]=bias_.x; record.bias[1]=bias_.y; record.bias[2]=bias_.z;
        record.checksum=calibrationChecksum(record);
        return true;
    }
    uint32_t calibrationGeneration() const { return generation_; }
    // Call on every loop, including loops with no new I2C sample, so a broken
    // sensor or sparse scheduling cannot leave calibration pending forever.
    void tick(uint32_t now) {
        if (!calibrating_) return;
        if (!haveDeadline_) { haveDeadline_=true; calibrationStart_=now; }
        if (now-calibrationStart_>=CALIBRATION_TIMEOUT_MS) {
            calibrating_=false; timedOut_=true; clearWindow();
            // The attitude was not integrated while collecting calibration.
            // Keep the old reference, but seed current pose from the next fresh
            // reading before making it valid again.
            haveSample_=false;
        }
    }
    const char *status(uint32_t now) const {
        if (!haveSample_ || now-lastMs_>STALE_MS) return "Waiting for sensor data";
        if (timedOut_) return calibrated_ ? "Timed out; old level kept" : "Hold still, then retry";
        if (!calibrating_) return calibrated_ ? "Level ready" : "Calibration required";
        return reason_;
    }
    bool requestCalibration(uint32_t now) {
        tick(now);
        if (!haveSample_ || now-lastMs_>STALE_MS) return false;
        // Touching or holding the device moves it. Accept the intent now and
        // collect once settled; repeated presses must not restart the window or
        // extend its deadline. No reference is replaced until collection succeeds.
        if (calibrating_) return true;
        calibrating_=true; timedOut_=false; haveDeadline_=true;
        calibrationStart_=now; reason_="Queued: hold still"; clearWindow(); return true;
    }
    void update(Vec3 a, Vec3 w, uint32_t now) {
        tick(now);
        if (!finite(a)||!finite(w)||norm(a)<0.05f || norm(w)>880.0f) return;
        const bool gap=!haveSample_ || now-lastMs_>STALE_MS;
        const float dt=gap ? 0 : (now-lastMs_)*0.001f;
        if (haveSample_ && now==lastMs_) return;
        if (gap) gravity_=unit(a);
        // Render/network pauses invalidate live attitude after 250ms, but a
        // calibration window can tolerate a short pause without losing its data.
        if (haveSample_ && now-lastMs_>1000) clearWindow();
        haveSample_=true; lastMs_=now; lastA_=a; lastW_=w;
        if (calibrating_) {
            if (!stationary(a,w)) {
                reason_="Movement: hold still";
                clearWindow(); return;
            }
            if (!count_) { startMs_=now; anchor_=a; }
            // Compare the whole window's variance, not every reading against a
            // single noisy first sample. Welford accumulation is numerically stable.
            ++count_;
            const Vec3 da=sub(a,meanA_), dw=sub(w,meanW_);
            meanA_=add(meanA_,scale(da,1.0f/count_));
            meanW_=add(meanW_,scale(dw,1.0f/count_));
            varianceA_+=dot(da,sub(a,meanA_)); varianceW_+=dot(dw,sub(w,meanW_));
            if (count_<=8) anchor_=meanA_;
            reason_="Measuring level: hold still";
            if (now-startMs_>=2000 && count_>=30) {
                // A stable mean rejects vibration; endpoint drift rejects slow
                // tilting that might otherwise be mistaken for constant gyro bias.
                if (varianceA_/count_>0.035f*0.035f || varianceW_/count_>1.1f*1.1f ||
                    (calibrated_ && norm(sub(meanW_,bias_))>=2.0f) ||
                    norm(sub(meanA_,anchor_))>0.035f) {
                    reason_="Movement: hold still"; clearWindow(); return;
                }
                up_=unit(meanA_); basisVersion_=2; setBasis(); bias_=meanW_;
                gravity_=up_; calibrated_=true; calibrating_=false;
                ++generation_;
            }
            return;
        }
        if (dt>0) {
            const Vec3 omega=scale(sub(w,bias_),0.01745329252f);
            // A world-fixed vector rotates opposite the sensor angular rate.
            gravity_=unit(sub(gravity_,scale(cross(omega,gravity_),dt)));
            const float magnitude=norm(a);
            if (magnitude>0.85f && magnitude<1.15f) {
                const float blend=dt/(0.8f+dt);
                gravity_=unit(add(scale(gravity_,1-blend),scale(unit(a),blend)));
            }
        }
    }
    AttitudeState state(uint32_t now) const {
        AttitudeState s;
        const bool fresh=haveSample_ && now-lastMs_<=STALE_MS;
        s.calibrating=calibrating_ && fresh;
        s.valid=calibrated_ && !calibrating_ && fresh;
        if (calibrated_) {
            const float x=dot(gravity_,right_), y=dot(gravity_,up_), z=dot(gravity_,normal_);
            s.pitch=std::atan2(-z,std::sqrt(x*x+y*y))*57.29577951f;
            s.roll=std::atan2(-x,y)*57.29577951f;
        }
        if (s.valid) {
            // Emulate a 30-degree canted rate gyro: yaw plus roll anticipation.
            // Fixed calibrated body axes, not bank angle or integrated heading.
            const Vec3 w = sub(lastW_, bias_);
            s.turnRate = -dot(w, up_) - 0.577350269f * dot(w, normal_);
            // Apparent-force ball: includes gravity on a tilted stationary desk.
            // This six-axis instrument cannot isolate sustained acceleration.
            s.slip = std::atan2(-dot(lastA_, right_),
                               std::fmax(0.05f, dot(lastA_, up_))) * 57.29577951f;
            s.slip = std::fmax(-20.0f, std::fmin(20.0f, s.slip));
        }
        return s;
    }
private:
    bool stationary(Vec3 a, Vec3 w) const {
        const float n=norm(a);
        // Initial raw bias can be several dps; after calibration use the
        // bias-corrected rate. Allow brief hand jitter, while the window's
        // mean rate and orientation checks still reject sustained motion.
        return n>0.85f && n<1.15f &&
               norm(sub(w,bias_))<(calibrated_ ? 3.0f : 12.0f);
    }
    void setBasis() {
        // Preserve v1 axes throughout its accepted upright domain. Around the
        // +/-Z poles, projecting Z becomes ill-conditioned, so use screen Y
        // instead. Its sign keeps screen +X as right at both exact flat poses.
        // This is deterministic, well-conditioned at every accepted pose, and
        // computed only when setting/restoring zero (never switched mid-motion).
        const Vec3 reference=(basisVersion_==1 || std::fabs(up_.z)<0.85f) ? Vec3{0,0,1} :
                             Vec3{0,up_.z>=0 ? -1.0f : 1.0f,0};
        normal_=unit(sub(reference,scale(up_,dot(reference,up_))));
        right_=unit(cross(up_,normal_));
    }
    void clearWindow() { count_=0; meanA_={}; meanW_={}; varianceA_=varianceW_=0; }
    Vec3 gravity_{0,1,0}, up_{0,1,0}, normal_{0,0,1}, right_{1,0,0};
    Vec3 bias_{}, lastA_{}, lastW_{}, anchor_{}, meanA_{}, meanW_{};
    float varianceA_=0, varianceW_=0;
    uint32_t lastMs_=0, startMs_=0, count_=0, calibrationStart_=0, generation_=0, basisVersion_=2;
    bool haveSample_=false, calibrated_=false, calibrating_=true;
    bool haveDeadline_=false, timedOut_=false;
    const char *reason_="Hold still to set level";
};
} // namespace attitude
