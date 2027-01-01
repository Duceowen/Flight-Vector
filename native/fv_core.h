// Flight Vector standalone: the pure half (no Windows, no D3D), unit-tested by fv_core_test.cpp.
//
// What the standalone DLL reads, all from data the game hands to D3D11 (no engine code hooks):
//   * the scene constants' rows 270..275 (b1 registers): rows 270..273 the clip matrix's columns in a camera-relative frame, row 274
//     the view direction, row 275 the eye in the game's world coordinates (ED-UP's engine_velocity.cpp and flat_pixels_engine.py
//     read the same rows). Flown 2026-12-05: row 275 stays within 1 cm of the cockpit rig's root, and its movement between frames
//     gives the ship's speed within 0.1 % and its direction within 0.01 degrees of ED-UP's rig hook.
//   * the instance pool's 320-byte records (ED-UP docs/kinematic-motion-injection-2026-09-19.md, tools/flat_pixels_engine.py):
//     row 0 = (palette base, scale, packed quaternion word 0, word 1), row 1 xyz = position in the same world coordinates as row 275.
//     The quaternion packs four 16-bit components, v / 32767 - 1 (vehicle_rig_core.h unpackQuat), and rotates record to world.
//
// The probe question: is one of the records near the eye the ship (the cockpit), so that its rotation is the ship's? The test needs
// no ED-UP: express the camera's forward axis in that record's frame every frame. For the ship's record it barely moves (only the
// cockpit swing), however hard the ship turns; for anything else it turns with the ship.
//
// ED-UP's own code (MIT, characterecho-sean/ed-unofficial-patch) is the source of these layouts; nothing here is copied verbatim
// except the two quaternion helpers' formulas.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace fv {

constexpr unsigned kRowsFirst = 270;
constexpr unsigned kRowsBytes = 6 * 16;
constexpr unsigned kRowsEndBytes = (kRowsFirst + 6) * 16;   // a constant buffer must reach this far to carry the rows
constexpr unsigned kRecordBytes = 320;                     // ED-UP's docs' first figure; the flown pool is 336 (kPoolStride)
constexpr unsigned kPoolStride = 336;                      // flown 2026-12-05: the game's dynamic instance pool, StructureByteStride 336
                                                           // (ED-UP object_probe.cpp / skin_ledger.h: "a t33 pool record", 336 bytes)
constexpr unsigned kRecordPosOffset = 16;                  // row 1 xyz
constexpr unsigned kRecordScaleOffset = 4;                 // row 0 y
constexpr unsigned kRecordQuatOffset = 8;                  // row 0 zw: two packed words

inline bool finite3(const float v[3]) { return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]); }
inline float dot3(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// ---- the camera ----------------------------------------------------------------------------------------------------------------------

struct Camera {
    float right[3], up[3], forward[3];   // unit axes in world
    float eye[3];                        // row 275, world
    float fx = 0, fy = 0;                // focal scales: fy / fx is the view's aspect
    float cx = 0, cy = 0;                // the projection's centre offsets (TAA jitter): NDC = (fx x / z + cx, fy y / z + cy)
    float sampleFy = 0;                  // this draw's own vertical scale (row 270 y) when present, else 0
    float aspect() const { return fx > 0 ? fy / fx : 0.0f; }
};

// The rows as the shaders read them: the clip matrix's columns (clip = X r0 + Y r1 + Z r2 + r3) in rows 0..3, row 5 the eye. False for
// rows that do not look like a perspective camera: the same structural test ED-UP's engine_before makes (clip z columns zero, row 3's
// w zero, a positive near term), and finite, non-degenerate axes.
inline bool readCamera(const float rows[6][4], Camera& c) {
    if (rows[0][2] != 0.0f || rows[1][2] != 0.0f || rows[2][2] != 0.0f || rows[3][3] != 0.0f || !(rows[3][2] > 0.0f)) return false;
    const float fr[3] = {rows[0][3], rows[1][3], rows[2][3]};
    const float xr[3] = {rows[0][0], rows[1][0], rows[2][0]};
    const float yr[3] = {rows[0][1], rows[1][1], rows[2][1]};
    const float fl = std::sqrt(dot3(fr, fr));
    if (!std::isfinite(fl) || fl < 1e-6f) return false;
    for (int i = 0; i < 3; ++i) c.forward[i] = fr[i] / fl;
    const float xf = dot3(xr, c.forward), yf = dot3(yr, c.forward);
    float xp[3], yp[3];
    for (int i = 0; i < 3; ++i) { xp[i] = xr[i] - xf * c.forward[i]; yp[i] = yr[i] - yf * c.forward[i]; }
    const float xl = std::sqrt(dot3(xp, xp)), yl = std::sqrt(dot3(yp, yp));
    if (!std::isfinite(xl) || !std::isfinite(yl) || xl < 1e-6f || yl < 1e-6f) return false;
    for (int i = 0; i < 3; ++i) { c.right[i] = xp[i] / xl; c.up[i] = yp[i] / yl; c.eye[i] = rows[5][i]; }
    c.fx = xl / fl;
    c.fy = yl / fl;
    c.cx = xf / fl;
    c.cy = yf / fl;
    return finite3(c.eye);
}

inline bool readCameraBytes(const void* rowsBytes, Camera& c) {
    float rows[6][4];
    std::memcpy(rows, rowsBytes, sizeof(rows));
    return readCamera(rows, c);
}

// The layout Elite build 337337 uses (found 2026-12-10 by dumping the constant buffers): rows 274 and 275 the eye, rows 276..278 the
// camera's right, up and forward in world axes (validated: in straight flight the forward is within a few degrees of the eye's own
// direction of travel). The buffer is reused for other draws, so the projection rows are not always present: rows 270 y is the
// vertical projection scale when it is positive, and tan(30 deg) (a 60 degree vertical view) stands in otherwise. v holds rows 270..283.
constexpr unsigned kViewFirstRow = 270;
constexpr unsigned kViewRows = 14;
constexpr unsigned kViewEndBytes = (kViewFirstRow + kViewRows) * 16;

// Build 337337 removed one row from the scene buffer below the camera block (ED-UP docs/build-337337.md): the clip matrix's columns
// are rows 269..272 and the eye row 274, so readCamera() reads rows 269..274. Rows 276..278, read by readCameraView as the camera's
// axes, held one direction to 0.01 degree for a whole flight while the ship turned 50 degrees every 2 s (trace 2026-12-12): not the
// cockpit camera. The clip columns carry the true orientation and the true projection (fx, fy) every frame.
constexpr unsigned kClipFirstRow = 269;
constexpr unsigned kClipEndBytes = (kClipFirstRow + 6) * 16;

// The game's vertical field of view (degrees, Elite's Settings.xml <FOV>) as the projection's vertical scale, 1 / tan(fov / 2).
inline float fyFromFovDeg(double fovDeg) {
    if (!(fovDeg > 10.0 && fovDeg < 170.0)) return 0.0f;
    return static_cast<float>(1.0 / std::tan(fovDeg * 0.5 * 3.14159265358979323846 / 180.0));
}

// expectFy: the cockpit camera's vertical scale from the game's own FOV setting (0 when unknown). The buffer is also written by the
// reflection passes around the ship (the same eye, 90 degree views at fixed world orientations: the "camera" frozen in world, or
// jumping by exactly 90 degrees, in the 2026-12-12 traces). A draw whose own scale is present and not the cockpit's is not the camera.
inline bool readCameraView(const float v[kViewRows][4], float aspect, Camera& c, float expectFy = 0.0f) {
    for (int i = 0; i < 3; ++i) if (v[4][i] != v[5][i]) return false;
    const float eye[3] = {v[4][0], v[4][1], v[4][2]};
    if (!finite3(eye) || dot3(eye, eye) < 1e-6f) return false;
    float b[3][3];
    for (int k = 0; k < 3; ++k) for (int i = 0; i < 3; ++i) b[k][i] = v[6 + k][i];
    for (int k = 0; k < 3; ++k) if (std::fabs(dot3(b[k], b[k]) - 1.0f) > 1e-3f) return false;
    if (std::fabs(dot3(b[0], b[1])) > 1e-3f || std::fabs(dot3(b[0], b[2])) > 1e-3f || std::fabs(dot3(b[1], b[2])) > 1e-3f) return false;
    c.sampleFy = (std::isfinite(v[0][1]) && v[0][1] > 0.2f && v[0][1] < 8.0f) ? v[0][1] : 0.0f;
    float fy;
    if (expectFy > 0.0f) {
        fy = expectFy;
    } else {
        // No FOV setting: the first plausible scale is kept for the session (the old behaviour; it can latch a reflection pass's 90 deg).
        static float cachedFy = 0.0f;
        if (cachedFy == 0.0f && c.sampleFy > 0.5f && c.sampleFy < 5.0f) cachedFy = c.sampleFy;
        fy = cachedFy > 0.0f ? cachedFy : 0.57735027f;
    }
    for (int i = 0; i < 3; ++i) {
        c.right[i] = b[0][i];
        c.up[i] = b[1][i];
        c.forward[i] = b[2][i];
        c.eye[i] = eye[i];
    }
    c.fy = fy;
    c.fx = aspect > 0.0f ? fy / aspect : fy;
    c.cx = c.cy = 0.0f;
    return true;
}

// The rows the older pieces (projectDirection, buildFrame) read, rebuilt from a Camera: clip = (fx right, fy up, forward) . v.
inline void rowsFromCamera(const Camera& c, float rows[6][4]) {
    for (int k = 0; k < 6; ++k) for (int i = 0; i < 4; ++i) rows[k][i] = 0.0f;
    for (int k = 0; k < 3; ++k) {
        rows[k][0] = c.fx * c.right[k];
        rows[k][1] = c.fy * c.up[k];
        rows[k][3] = c.forward[k];
    }
    for (int k = 0; k < 3; ++k) rows[5][k] = c.eye[k];
}

// ---- quaternions -----------------------------------------------------------------------------------------------------------------------

inline void unpackQuat(const uint32_t bits[2], float q[4]) {
    const uint32_t p[4] = {bits[0] & 0xFFFFu, bits[0] >> 16, bits[1] & 0xFFFFu, bits[1] >> 16};
    for (int i = 0; i < 4; ++i) q[i] = static_cast<float>(p[i]) * (1.0f / 32767.0f) - 1.0f;
}
// Rotate v by q: (2w^2 - 1) v + 2 (q.v) q + 2 w (q x v), w = q[3].
inline void turn(const float q[4], const float v[3], float out[3]) {
    const float w = q[3];
    const float d = q[0] * v[0] + q[1] * v[1] + q[2] * v[2];
    const float cx = q[1] * v[2] - q[2] * v[1], cy = q[2] * v[0] - q[0] * v[2], cz = q[0] * v[1] - q[1] * v[0];
    const float s = 2.0f * w * w - 1.0f;
    out[0] = s * v[0] + 2.0f * d * q[0] + 2.0f * w * cx;
    out[1] = s * v[1] + 2.0f * d * q[1] + 2.0f * w * cy;
    out[2] = s * v[2] + 2.0f * d * q[2] + 2.0f * w * cz;
}
inline void packQuat(const float q[4], uint32_t bits[2]) {
    uint32_t p[4];
    for (int i = 0; i < 4; ++i) {
        float v = (q[i] + 1.0f) * 32767.0f;
        v = v < 0.0f ? 0.0f : (v > 65535.0f ? 65535.0f : v);
        p[i] = static_cast<uint32_t>(v + 0.5f) & 0xFFFFu;
    }
    bits[0] = p[0] | (p[1] << 16);
    bits[1] = p[2] | (p[3] << 16);
}
inline void conj(const float q[4], float out[4]) { out[0] = -q[0]; out[1] = -q[1]; out[2] = -q[2]; out[3] = q[3]; }
inline bool plausibleQuat(const float q[4]) {
    const float n = q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3];
    return std::isfinite(n) && n > 0.98f && n < 1.02f;
}

// ---- pool records ------------------------------------------------------------------------------------------------------------------

struct Record {
    float pos[3];
    float scale;
    uint32_t quatBits[2];
    uint32_t base;
};
inline Record readRecord(const uint8_t* rec) {
    Record r;
    std::memcpy(&r.base, rec, 4);
    std::memcpy(&r.scale, rec + kRecordScaleOffset, 4);
    std::memcpy(r.quatBits, rec + kRecordQuatOffset, 8);
    std::memcpy(r.pos, rec + kRecordPosOffset, 12);
    return r;
}
inline float distance(const float a[3], const float b[3]) {
    const float d[3] = {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
    return std::sqrt(dot3(d, d));
}

// The records nearest `eye` in a span of whole records: up to N, nearest first, within maxDistance. Reads only positions (12 bytes a
// record) and only of records whose quaternion is plausible, so zeroed or foreign slots drop out.
template <int N>
struct Nearest {
    int count = 0;
    uint32_t index[N];
    float dist[N];
    void offer(uint32_t i, float d) {
        if (count == N && d >= dist[N - 1]) return;
        int k = count < N ? count++ : N - 1;
        while (k > 0 && dist[k - 1] > d) { index[k] = index[k - 1]; dist[k] = dist[k - 1]; --k; }
        index[k] = i;
        dist[k] = d;
    }
};
template <int N>
inline uint32_t nearestRecords(const uint8_t* bytes, size_t byteCount, const float eye[3], float maxDistance, Nearest<N>& out,
                               unsigned stride = kRecordBytes) {
    const uint32_t n = static_cast<uint32_t>(byteCount / stride);
    for (uint32_t i = 0; i < n; ++i) {
        const uint8_t* rec = bytes + static_cast<size_t>(i) * stride;
        float pos[3];
        std::memcpy(pos, rec + kRecordPosOffset, 12);
        if (!finite3(pos)) continue;
        const float d = distance(pos, eye);
        if (!(d <= maxDistance)) continue;
        uint32_t qb[2];
        std::memcpy(qb, rec + kRecordQuatOffset, 8);
        float q[4];
        unpackQuat(qb, q);
        if (!plausibleQuat(q)) continue;
        out.offer(i, d);
    }
    return n;
}

// ---- the steadiness check ------------------------------------------------------------------------------------------------------------

inline double angleDeg(const float a[3], const float b[3]) {
    double d = static_cast<double>(a[0]) * b[0] + static_cast<double>(a[1]) * b[1] + static_cast<double>(a[2]) * b[2];
    d = d > 1.0 ? 1.0 : (d < -1.0 ? -1.0 : d);
    return std::acos(d) * 57.29577951308232;
}

// One candidate record followed over time: the camera's forward axis expressed in the record's frame, under both conventions (the
// record's rotation undone, as ED-UP's eyeInRec, and applied), measured as its largest angle from where it was at the first sample.
// The world's own largest angle is kept beside it. Largest-angle-from-start rather than a frame-to-frame sum, because the 16-bit
// packing alone moves a vector about 0.2 degrees a frame, which a sum over hundreds of frames turns into tens of degrees.
struct Steadiness {
    bool haveRef = false;
    float refUndo[3] = {0, 0, 0}, refApply[3] = {0, 0, 0}, refWorld[3] = {0, 0, 0};
    double maxUndo = 0, maxApply = 0, maxWorld = 0;
    uint64_t samples = 0;
    void reset() { *this = Steadiness{}; }
    void note(const float cameraForwardWorld[3], const uint32_t quatBits[2]) {
        float q[4], qc[4], undo[3], apply[3];
        unpackQuat(quatBits, q);
        if (!plausibleQuat(q)) return;
        conj(q, qc);
        turn(qc, cameraForwardWorld, undo);
        turn(q, cameraForwardWorld, apply);
        if (!haveRef) {
            for (int i = 0; i < 3; ++i) { refUndo[i] = undo[i]; refApply[i] = apply[i]; refWorld[i] = cameraForwardWorld[i]; }
            haveRef = true;
        }
        const double u = angleDeg(refUndo, undo), a = angleDeg(refApply, apply), w = angleDeg(refWorld, cameraForwardWorld);
        if (u > maxUndo) maxUndo = u;
        if (a > maxApply) maxApply = a;
        if (w > maxWorld) maxWorld = w;
        ++samples;
    }
    // The verdict once the world has turned enough to tell: "ship" when one convention stays within a quarter of the world's turn (the
    // cockpit swing is a few degrees), "not-ship" when both follow it, "undecided" otherwise.
    const char* verdict(double minWorldTurn = 30.0) const {
        if (maxWorld < minWorldTurn) return "undecided";
        const double best = maxUndo < maxApply ? maxUndo : maxApply;
        if (best < 0.25 * maxWorld) return "ship";
        if (best > 0.6 * maxWorld) return "not-ship";
        return "undecided";
    }
};

// ---- speed from the eye --------------------------------------------------------------------------------------------------------------

struct EyeSpeed {
    bool havePrev = false;
    float prev[3] = {0, 0, 0};
    double prevSeconds = 0;
    double distance = 0, seconds = 0;
    uint64_t steps = 0, jumps = 0;
    static constexpr double kJumpSpeed = 5000.0;
    void note(const float eye[3], double nowSeconds) {
        if (havePrev && nowSeconds > prevSeconds) {
            const float d = fv::distance(eye, prev);
            const double dt = nowSeconds - prevSeconds;
            if (d / dt > kJumpSpeed) ++jumps;
            else if (d > 0.0f || dt < 0.2) { distance += d; seconds += dt; ++steps; }
        }
        for (int i = 0; i < 3; ++i) prev[i] = eye[i];
        prevSeconds = nowSeconds;
        havePrev = true;
    }
    double speed() const { return seconds > 0 ? distance / seconds : 0.0; }
    void resetWindow() { distance = seconds = 0; steps = jumps = 0; }
};

// ---- the exporter: velocity from the eye, the ship's rotation from the pool, the shared frame ---------------------------------------

// The eye over the last `window` seconds: velocity = (newest - oldest) / their time apart. ED-UP's exporter averaged over 0.5 s
// too, because single frames' steps swing about 2x. A step faster than kJumpSpeed (a coordinate re-anchor) starts the window again.
struct Velocity {
    static constexpr int kCap = 192;
    static constexpr double kJumpSpeed = 5000.0;
    // Above any boost (the 2026-12-13 flight's eye path reached ~1700 m/s while the ship was near 570). A faster step is
    // two views paired. It is dropped, and it must not become the next step's origin: measuring from the outlier made the
    // following sample a spike the other way and the fit read as "stopped".
    static constexpr float kMaxStepSpeed = 2500.0f;
    uint64_t rejected = 0;
    double window = 0.5;
    // Per-sample velocity steps, not positions: the median of them is robust to the alternating samples of two nearby camera views,
    // whose steps are huge and opposite (flown 2026-12-10: 783 m/s "speed" while hovering, the direction flipping every sample).
    double t[kCap];
    float s[kCap][3];
    float p_[kCap][3];                 // the eye of each sample, for the least-squares slope
    int head = 0, count = 0;
    bool havePrev = false;
    double prevT = 0;
    float prevP[3] = {0, 0, 0};
    void reset() { head = count = 0; havePrev = false; }
    // The world's origin moved by `by`: the same flight in new coordinates, so the window moves with it.
    void shift(const float by[3]) {
        for (int k = 1; k <= count; ++k) for (int c = 0; c < 3; ++c) p_[(head + kCap - k) % kCap][c] += by[c];
        for (int c = 0; c < 3; ++c) prevP[c] += by[c];
    }
    void add(const float eye[3], double now) {
        if (havePrev && now > prevT) {
            const double dt = now - prevT;
            float st[3];
            for (int i = 0; i < 3; ++i) st[i] = static_cast<float>((eye[i] - prevP[i]) / dt);
            const float speed = std::sqrt(dot3(st, st));
            if (speed > kJumpSpeed) reset();                   // a coordinate re-anchor: start the window again
            else if (speed > kMaxStepSpeed) {
                ++rejected;                                    // not this ship: keep the window and the previous eye
                return;
            } else {
                t[head] = now;
                for (int i = 0; i < 3; ++i) { s[head][i] = st[i]; p_[head][i] = eye[i]; }
                head = (head + 1) % kCap;
                if (count < kCap) ++count;
                while (count > 4) {                            // drop what has left the window, keeping a few samples
                    const int oldest = (head + kCap - count) % kCap;
                    if (now - t[oldest] <= window) break;
                    --count;
                }
            }
        }
        for (int i = 0; i < 3; ++i) prevP[i] = eye[i];
        prevT = now;
        havePrev = true;
    }
    // The component-wise median of the steps over the window (or the last `recent` seconds of it); false until a few samples exist.
    bool get(float v[3], double* span = nullptr, double recent = 0) const {
        if (count < 3) return false;
        const int newest = (head + kCap - 1) % kCap;
        int n = 0;
        const int keep = count < 96 ? count : 96;
        for (int k = 1; k <= keep; ++k) {
            const int i = (head + kCap - k) % kCap;
            if (recent > 0 && t[newest] - t[i] > recent) break;
            ++n;
        }
        if (n < 3) return false;
        float buf[96];
        for (int c = 0; c < 3; ++c) {
            int m = 0;
            for (int k = 1; k <= n; ++k) buf[m++] = s[(head + kCap - k) % kCap][c];
            // insertion sort of at most 96 values
            for (int i = 1; i < m; ++i) {
                const float x = buf[i];
                int j = i - 1;
                while (j >= 0 && buf[j] > x) { buf[j + 1] = buf[j]; --j; }
                buf[j + 1] = x;
            }
            v[c] = m % 2 ? buf[m / 2] : 0.5f * (buf[m / 2 - 1] + buf[m / 2]);
        }
        if (span) *span = t[newest] - t[(head + kCap - n) % kCap];
        return finite3(v);
    }
    // The least-squares slope of the eye against time over the window (or the last `recent` seconds). Each step carries the
    // whole position noise of one frame; the fit spreads it over the window. This slope, not the median of the steps, is the
    // speed: see readVelocity.
    bool slope(float v[3], double recent = 0) const {
        if (count < 3) return false;
        const int newest = (head + kCap - 1) % kCap;
        int n = 0;
        const int keep = count < 96 ? count : 96;
        for (int k = 1; k <= keep; ++k) {
            const int i = (head + kCap - k) % kCap;
            if (recent > 0 && t[newest] - t[i] > recent) break;
            ++n;
        }
        if (n < 3) return false;
        double tbar = 0.0, pbar[3] = {0.0, 0.0, 0.0};
        for (int k = 1; k <= n; ++k) {
            const int i = (head + kCap - k) % kCap;
            tbar += t[i];
            for (int c = 0; c < 3; ++c) pbar[c] += p_[i][c];
        }
        tbar /= n;
        for (int c = 0; c < 3; ++c) pbar[c] /= n;
        double stt = 0.0, stp[3] = {0.0, 0.0, 0.0};
        for (int k = 1; k <= n; ++k) {
            const int i = (head + kCap - k) % kCap;
            const double dt = t[i] - tbar;
            stt += dt * dt;
            for (int c = 0; c < 3; ++c) stp[c] += dt * (p_[i][c] - pbar[c]);
        }
        if (!(stt > 1e-12)) return false;
        for (int c = 0; c < 3; ++c) v[c] = static_cast<float>(stp[c] / stt);
        return finite3(v);
    }
};

// The velocity to publish. The last 0.15 s of the position slope, direction and magnitude both: a half-second magnitude
// lags a turn and, when an older sample in that window is a bad eye, drags the speed down through the deadzone.
//
// It must not be the median of the per-frame steps. The camera buffer is read several times a frame. In steady flight those
// repeats are the same eye and are dropped, but while boosting or braking the eye jitters by millimetres, so each repeat is a
// new sample whose step is ~0. Once more than half the window is those repeats, the component-wise median is ~0 and the
// plugin's deadzone hides the whole indicator, until the speed settles and the repeats become identical again. The positions
// themselves still advance with the ship, so their slope stays on the true speed. A hover that alternates between two eyes
// (steps of +783 and -783 m/s, flown 2026-12-10) has slope ~0, which is what the median failed to give.
inline bool readVelocity(const Velocity& vel, float out[3], float angularRateDegPerSec = 0.0f) {
    float full[3], recent[3];
    const bool haveFull = vel.slope(full);
    const bool fastSpin = angularRateDegPerSec > 30.0f;
    const bool haveRecent = vel.slope(recent, fastSpin ? 0.13 : 0.15);
    const float recentSpeed = haveRecent ? std::sqrt(dot3(recent, recent)) : 0.0f;
    const float fullSpeed = haveFull ? std::sqrt(dot3(full, full)) : 0.0f;
    const float* src = nullptr;
    // Under 30 m/s the short window still wobbles on a hover whose eyes alternate (about 12 m/s in the test of that
    // case); the half-second fit is the one that sits near zero. Above 30 the short window is real motion, and during
    // a fast spin (> 30 deg/s) a 0.5 s chord averages across a wide curved arc and collapses speed, so the short window wins.
    if (haveRecent && (recentSpeed >= 30.0f || fastSpin) && recentSpeed <= Velocity::kMaxStepSpeed) src = recent;
    else if (haveFull && fullSpeed <= Velocity::kMaxStepSpeed) src = full;
    else if (haveRecent) src = recent;
    else if (!vel.get(out)) return false;
    else return finite3(out);
    if (!src) return false;
    for (int i = 0; i < 3; ++i) out[i] = src[i];
    return finite3(out);
}

// Keeps the last velocity a ship could actually have reached, so one dropped or nonsense frame does not publish "stopped"
// (the plugin then hides everything below its speed threshold). A real stop still gets through: slowing down frame by frame
// is adopted, and a reading that stays impossibly low is believed after a couple of frames — holding it for a third of a
// second (the 2026-12-13 flight did, up to 53 frames a window) froze the arrow and then dropped it when the hold gave up.
struct VelocityHold {
    static constexpr float kMaxDecel = 2000.0f;   // m/s^2, above any ship in normal space
    static constexpr double kGiveUp = 0.08;       // seconds an impossibly low reading must persist before it is believed
    static constexpr double kGap = 2.0;           // seconds to repeat the last velocity when the window is empty (as long as noteRejected
                                                  // repeats the last frame: with less, the frames after a gap said "no velocity")
    float last[3] = {0, 0, 0};
    double lastAt = 0;
    double rejectSince = -1.0;        // < 0 when the current reading is believable
    bool have = false;
    uint64_t held = 0;
    // `v` and `out` may be the same array (the publisher passes one buffer).
    bool apply(const float v[3], bool haveV, double now, float out[3], float eyeSpeed = -1.0f) {
        if (!haveV || !finite3(v)) {
            if (have && now > lastAt && now - lastAt < kGap) {
                ++held;
                for (int i = 0; i < 3; ++i) out[i] = last[i];
                return true;
            }
            have = false;
            out[0] = out[1] = out[2] = 0.0f;
            return false;
        }
        const float sp = std::sqrt(dot3(v, v));
        const float prev = have ? std::sqrt(dot3(last, last)) : 0.0f;
        const double dt = have ? now - lastAt : 0.0;
        // Cap the interval so a long hitch cannot make any drop look gradual. 2000 m/s^2 over 50 ms is 100 m/s.
        const float allowed = (dt > 0.0 && dt < 2.0) ? kMaxDecel * static_cast<float>(dt < 0.05 ? dt : 0.05) : 1.0e9f;
        // The eye still covering ground means this "stop" is the fit, not the ship (flight 2026-12-13: below-deadzone
        // for a few tenths of a second, and once for about 1.4 s, while the eye was still moving and the last
        // published speed was hundreds of m/s). Believe it only once the eye has slowed too. eyeSpeed < 0: unknown.
        const bool eyeMoving = eyeSpeed >= 15.0f;
        const bool collapsed = have && prev > 12.0f && sp < 8.0f && eyeMoving;
        if (collapsed || (have && prev > 12.0f && sp + 8.0f < prev - allowed)) {
            if (rejectSince < 0.0) rejectSince = now;
            if (eyeMoving || now - rejectSince < kGiveUp) {
                ++held;
                for (int i = 0; i < 3; ++i) out[i] = last[i];
                return true;
            }
        }
        for (int i = 0; i < 3; ++i) last[i] = v[i];
        for (int i = 0; i < 3; ++i) out[i] = v[i];
        lastAt = now;
        have = true;
        rejectSince = -1.0;
        return std::isfinite(sp);
    }
};

// How much a camera buffer's "how far has this eye moved" score grows for one step. A teleport adds nothing, so a buffer
// that jumps between views cannot outscore the ship's own camera (flight 2026-12-13: the ship camera was dropped for a
// second or two at a time, and the plugin's 0.5 s stale limit hid the indicator). A real step, up to 40 m, counts in full.
inline float cameraMotionAdd(float stepMetres) {
    if (!(stepMetres >= 0.05f && stepMetres <= 40.0f)) return 0.0f;
    return stepMetres;
}

// Which eye samples belong to the camera we are following. A step under kMaxSpeed is the same camera. A step faster is
// somewhere else: one such sample is ignored, but a run of samples that are continuous with each other is the real camera
// (we had latched a bad eye) and is taken after kSwitchAfter of them. The old gate instead stayed silent for a full second,
// which is longer than the plugin waits before hiding.
struct EyeTrack {
    static constexpr float kMaxSpeed = 2500.0f;
    // Tuned from flight logs 2026-12-15: two moving camera views trading for 2-3 frames caused a reacquire each time.
    // Requiring 5 consecutive agreeing samples ignores those brief trades; real camera changes latch 2 frames later,
    // which the keepalive (noteRejected) already covers for short gaps.
    static constexpr int kSwitchAfter = 5;
    // Shift: the same camera after the world's origin moved. Elite does that about every 5 km of flight (live 2026-12-27: 345 times in
    // a day, each one a second without the vector): the eye jumps, but goes on at the velocity it had.
    enum Result { Reject = 0, Accept = 1, Reanchor = 2, Shift = 3 };
    bool have = false;
    float last[3] = {0, 0, 0};
    double lastAt = 0;
    float runEye[3] = {0, 0, 0};
    float runOrigin[3] = {0, 0, 0};
    double runAt = 0;
    double runOriginAt = 0;
    int run = 0;
    float trackSpeed = 0;          // m/s of the camera we trust, from its last accepted step
    float pendingEye[3] = {0, 0, 0};
    double pendingNow = 0;
    Result pending = Reject;
    uint64_t switches = 0, shifts = 0;
    int moves = 0;                 // distinct eyes in the run after its first (a frame's own eye comes several times)
    float shiftBy[3] = {0, 0, 0};  // after Shift: how far the origin moved

    // Why the last propose() said Reject, for the periodic log (0.2.1-test).
    enum Why { WhyNone = 0, WhyBadTime = 1, WhyRunStart = 2, WhyRunGrow = 3, WhyShiftWait = 4, WhyStationary = 5, WhyNotPreferred = 6 };
    Why lastWhy = WhyNone;
    uint64_t why[7] = {};
    // Several candidate runs instead of one (0.2.1-test). Live 2026-12-31 21:08-21:15 PT a second copy of the camera was read
    // every frame; while the lock was lost, its samples alternated with the ship's, and each one restarted the single run, so the
    // five agreeing samples a re-acquire needs never came. Each candidate view now keeps its own run.
    static constexpr int kClusters = 4;
    struct Cluster {
        bool used = false;
        float eye[3] = {0, 0, 0};       // its latest eye
        float origin[3] = {0, 0, 0};    // its first eye
        double at = 0, originAt = 0;
        int run = 0;                    // samples in the run
        int moves = 0;                  // distinct eyes after the first
        float fy = 0;                   // its view scale, when known
    };
    Cluster clusters[kClusters];
    float lastFy = 0;                   // view scale of the camera we follow, when known
    void clearClusters() { for (Cluster& k : clusters) k = Cluster{}; }

    // velocity (m/s): the ship's as measured so far, or null when unknown. fy: this sample's view scale, 0 if unknown.
    Result propose(const float eye[3], double now, const float* velocity = nullptr, float fy = 0.0f) {
        pending = Reject;
        lastWhy = WhyNone;
        if (!finite3(eye)) return Reject;
        for (int i = 0; i < 3; ++i) pendingEye[i] = eye[i];
        pendingNow = now;
        if (!have) { pending = Accept; if (fy > 0.0f) lastFy = fy; return Accept; }
        if (!(now > lastAt)) return reject(WhyBadTime);
        // Only the last 20 ms of motion can be "the same camera" in one step. A longer gap makes the limit huge and a
        // fixed view-to-view offset starts to look like flight (flight 2026-12-13: a second of silence, then one jump
        // that threw the speed fit off). Past that, a run of samples that agree with each other is taken instead.
        const double elapsed = now - lastAt;
        const float limit = std::max(2.0f, kMaxSpeed * static_cast<float>(elapsed < 0.02 ? elapsed : 0.02));
        if (distance(eye, last) <= limit) {
            trackSpeed = elapsed > 1e-4 ? static_cast<float>(distance(eye, last) / elapsed) : 0.0f;
            clearClusters();           // the lock held: candidate runs gathered meanwhile were outliers
            if (fy > 0.0f) lastFy = fy;
            pending = Accept;
            return Accept;
        }
        // Not continuous with the eye we follow. Continue the candidate run this sample agrees with, if any.
        Cluster* hit = nullptr;
        float nearest = 0;
        for (Cluster& k : clusters) {
            if (!k.used) continue;
            const double dt = now - k.at;
            if (!(dt > 0.0 && dt < 0.25)) continue;
            const float d = distance(eye, k.eye);
            if (d <= std::max(2.0f, kMaxSpeed * static_cast<float>(dt < 0.02 ? dt : 0.02)) && (!hit || d < nearest)) { hit = &k; nearest = d; }
        }
        if (!hit) {
            for (Cluster& k : clusters) if (!k.used) { hit = &k; break; }
            if (!hit) {                                  // all busy: reuse the one quiet longest
                hit = &clusters[0];
                for (Cluster& k : clusters) if (k.at < hit->at) hit = &k;
            }
            *hit = Cluster{};
            hit->used = true;
            for (int i = 0; i < 3; ++i) { hit->eye[i] = eye[i]; hit->origin[i] = eye[i]; }
            hit->at = hit->originAt = now;
            hit->run = 1;
            hit->fy = fy;
            return reject(WhyRunStart);
        }
        const bool moved = distance(eye, hit->eye) > 0.0f;
        for (int i = 0; i < 3; ++i) hit->eye[i] = eye[i];
        hit->at = now;
        ++hit->run;
        if (fy > 0.0f) hit->fy = fy;
        const float speed = velocity && finite3(velocity) ? std::sqrt(dot3(velocity, velocity)) : 0.0f;
        if (speed > 20.0f) {
            if (moved && ++hit->moves >= 2 && now > hit->originAt) {
                float off[3];
                for (int i = 0; i < 3; ++i) off[i] = static_cast<float>((eye[i] - hit->origin[i]) / (now - hit->originAt)) - velocity[i];
                // While the followed camera is still arriving (accepted within 18 ms), a second copy that moves like the ship
                // must not move the origin: reject it as an outlier and keep the lock.
                if (elapsed >= 0.018 && std::sqrt(dot3(off, off)) < std::max(15.0f, 0.3f * speed)) {
                    for (int i = 0; i < 3; ++i) shiftBy[i] = eye[i] - last[i] - static_cast<float>(velocity[i] * elapsed);
                    pending = Shift;
                    return Shift;
                }
            }
            if (hit->moves < 4) return reject(WhyShiftWait);   // a few more frames to show whether it is the same flight
        }
        if (hit->run >= kSwitchAfter) {
            // A view that sits still is not the ship we were just flying (flight 2026-12-13: switching onto one
            // published speed 0 and the plugin's deadzone hid the indicator for a fraction of a second).
            const double span = now - hit->originAt;
            const float runSpeed = span > 1e-3 ? distance(eye, hit->origin) / static_cast<float>(span) : 0.0f;
            if (trackSpeed > 40.0f && runSpeed < 15.0f) return reject(WhyStationary);
            if (elapsed < 0.018) return reject(WhyRunGrow);   // steady tracking: an interleaved other view is an outlier, not a new lock
            // Another candidate run that is also ready and fits the flight before the gap better wins: the one that continues
            // the last good position at the last good velocity, or, failing that, the one drawn with the same view scale.
            if (betterCluster(*hit, now, elapsed, velocity)) return reject(WhyNotPreferred);
            pending = Reanchor;
            return Reanchor;
        }
        return reject(WhyRunGrow);
    }
    Result reject(Why w) { lastWhy = w; ++why[w]; return Reject; }
    // Is another ready candidate run a better continuation of the flight than c?
    bool betterCluster(const Cluster& c, double now, double elapsed, const float* velocity) const {
        const bool haveV = velocity && finite3(velocity);
        float pred[3];
        for (int i = 0; i < 3; ++i) pred[i] = last[i] + (haveV ? static_cast<float>(velocity[i] * elapsed) : 0.0f);
        auto ready = [&](const Cluster& k) {
            if (!k.used || k.run < kSwitchAfter || !(now - k.at < 0.25)) return false;
            const double span = now - k.originAt;
            const float rs = span > 1e-3 ? distance(k.eye, k.origin) / static_cast<float>(span) : 0.0f;
            return !(trackSpeed > 40.0f && rs < 15.0f);
        };
        auto fit = [&](const Cluster& k) {          // smaller is better
            float score = (haveV || elapsed < 1.0) ? distance(k.eye, pred) : 0.0f;
            if (lastFy > 0.0f && k.fy > 0.0f && std::fabs(k.fy / lastFy - 1.0f) > 0.015f) score += 1000.0f;
            return score;
        };
        const float mine = fit(c);
        for (const Cluster& k : clusters) {
            if (&k == &c || !ready(k)) continue;
            if (fit(k) + 1.0f < mine) return true;
        }
        return false;
    }
    void commit() {
        if (pending == Reject) return;
        for (int i = 0; i < 3; ++i) last[i] = pendingEye[i];
        lastAt = pendingNow;
        have = true;
        clearClusters();
        if (pending == Reanchor) ++switches;
        if (pending == Shift) ++shifts;
        pending = Reject;
    }
};

// Of the views that share an orientation, the one that actually travels: the ship's camera moves with the ship, the HUD's and holograms'
// barely do. A view is recognised by where it should be by now. (It used to be "within 4 m of where it was": one late frame at speed, or
// the origin moving, made the ship's camera a new view with no travel to its name, refused for up to a second. Live 2026-12-27.)
struct TravelViews {
    struct View { float p[3]; float v[3]; double moved, movedAt, seen; };
    View views[4] = {};
    View* current = nullptr;               // the ship's: the last one kept
    static double score(const View& k, double now) { return k.moved * std::exp(-(now - k.seen) / 0.5); }
    void reset() { *this = TravelViews{}; }
    void shift(const float by[3]) { for (View& k : views) for (int i = 0; i < 3; ++i) k.p[i] += by[i]; }
    bool keep(const float eye[3], double now) {
        View* hit = nullptr;
        float nearest = 0;
        for (View& k : views) {
            if (!(k.seen > 0) || now - k.seen > 2.0) continue;
            const float dt = static_cast<float>(now - k.movedAt);
            const float at[3] = {k.p[0] + k.v[0] * dt, k.p[1] + k.v[1] * dt, k.p[2] + k.v[2] * dt};
            const float d = std::min(distance(eye, at), distance(eye, k.p));
            if (d <= 4.0f + 0.5f * std::sqrt(dot3(k.v, k.v)) * dt && (!hit || d < nearest)) { hit = &k; nearest = d; }
        }
        if (!hit) {
            for (View& k : views) if (!hit || k.seen < hit->seen) hit = &k;
            if (hit == current) current = nullptr;
            *hit = View{{eye[0], eye[1], eye[2]}, {0, 0, 0}, 0.0, now, now};
        } else {
            const float d = distance(eye, hit->p);
            hit->moved = hit->moved * std::exp(-(now - hit->seen) / 1.5) + d;
            hit->seen = now;
            const double dt = now - hit->movedAt;
            if (d > 0.0f && dt > 1e-3) {
                for (int i = 0; i < 3; ++i) { hit->v[i] = static_cast<float>((eye[i] - hit->p[i]) / dt); hit->p[i] = eye[i]; }
                hit->movedAt = now;
            }
        }
        double best = 0;
        for (const View& k : views) if (k.seen > 0) best = std::max(best, score(k, now));
        if (best > 2.0 && score(*hit, now) < best) return false;
        current = hit;
        return true;
    }
};

// The same idea for the camera's orientation. A fast turn is allowed (the limit opens at 400 deg/s). One frame of a different
// view is refused, but a view that stays put is taken on its third frame rather than after the limit has opened, which for a
// reversed camera was most of a second of silence (flight 2026-12-13: no-frame gaps of 40 ticks, about 0.5 s).
struct OrientLock {
    bool have = false;
    bool havePrev = false;
    float fwd[3] = {0, 0, 1};
    float up[3] = {0, 1, 0};
    float prevFwd[3] = {0, 0, 1};
    float prevUp[3] = {0, 1, 0};
    double at = 0;
    double prevAt = 0;
    double switchedAt = -1.0;          // last time a different view replaced the lock; further switches wait
    float pendF[3] = {0, 0, 1};
    float pendU[3] = {0, 1, 0};
    int pend = 0;
    uint64_t switches = 0;
    void take(const float f[3], const float u[3], double now) {
        if (have && now > at) {
            for (int i = 0; i < 3; ++i) { prevFwd[i] = fwd[i]; prevUp[i] = up[i]; }
            prevAt = at;
            havePrev = true;
        }
        for (int i = 0; i < 3; ++i) { fwd[i] = f[i]; up[i] = u[i]; }
        at = now;
        have = true;
        pend = 0;
    }
    // True when (f, u) smoothly continues the angular velocity between (prevFwd, prevUp) and (fwd, up).
    bool continuesSpin(const float f[3], const float u[3], double now) const {
        if (!havePrev || !(at > prevAt) || !(now > at)) return false;
        const double dt0 = at - prevAt, dt1 = now - at;
        if (dt0 > 0.25 || dt1 > 0.5) return false;
        const double dF0 = angleDeg(fwd, prevFwd), dU0 = angleDeg(up, prevUp);
        if (dF0 < 0.2 && dU0 < 0.2) return false;
        const double scale = dt1 / dt0;
        float pf[3], pu[3];
        for (int i = 0; i < 3; ++i) {
            pf[i] = fwd[i] + static_cast<float>((fwd[i] - prevFwd[i]) * scale);
            pu[i] = up[i] + static_cast<float>((up[i] - prevUp[i]) * scale);
        }
        const float nf = std::sqrt(dot3(pf, pf)), nu = std::sqrt(dot3(pu, pu));
        if (!(nf > 1e-4f && nu > 1e-4f)) return false;
        for (int i = 0; i < 3; ++i) { pf[i] /= nf; pu[i] /= nu; }
        return angleDeg(f, pf) <= 18.0 && angleDeg(u, pu) <= 18.0;
    }
    bool accept(const float f[3], const float u[3], double now) {
        if (!finite3(f) || !finite3(u)) return false;
        if (!have || now - at >= 0.7 || now <= at) { take(f, u, now); return true; }
        const double dt = now - at;
        const double lim = 8.0 + 600.0 * dt;
        if (angleDeg(f, fwd) <= lim && angleDeg(u, up) <= lim) { take(f, u, now); return true; }
        // Fast continuous spin across a hitch: skip the 0.3 s lockout if it smoothly continues the previous angular velocity.
        if (continuesSpin(f, u, now)) { take(f, u, now); return true; }
        if (pend > 0 && angleDeg(f, pendF) < 6.0 && angleDeg(u, pendU) < 6.0) ++pend;
        else {
            for (int i = 0; i < 3; ++i) { pendF[i] = f[i]; pendU[i] = u[i]; }
            pend = 1;
        }
        if (pend >= 3) {
            if (switchedAt >= 0.0 && now - switchedAt < 0.3 && !continuesSpin(f, u, now)) return false;
            take(f, u, now);
            switchedAt = now;
            ++switches;
            return true;
        }
        return false;
    }
};

// A short low-pass on the velocity's direction. The eye's noise moved it up to 14.5 degrees in one frame while the ship's
// own rotation moved 2.4 (trace 2026-12-11). The magnitude is not touched (readVelocity already averaged the speed). A change
// too large to be the ship turning (dot below cos 60 degrees) starts again rather than smearing a real jump.
struct DirectionFilter {
    static constexpr double kTau = 0.05;    // seconds
    bool have = false;
    float d[3] = {0, 0, 1};
    double at = 0;
    void reset() { have = false; }
    bool update(const float v[3], double now, float out[3]) {
        const float n = std::sqrt(dot3(v, v));
        if (!(n > 1e-6f) || !finite3(v)) return false;
        const float u[3] = {v[0] / n, v[1] / n, v[2] / n};
        if (!have || now <= at || now - at > 0.25) {
            for (int i = 0; i < 3; ++i) d[i] = u[i];
            have = true;
        } else {
            if (dot3(d, u) < 0.5f) {                      // too far for one frame's turn: a new direction, not a smoother's job
                for (int i = 0; i < 3; ++i) d[i] = u[i];
            } else {
                const float k = static_cast<float>(1.0 - std::exp(-(now - at) / kTau));
                float m = 0;
                for (int i = 0; i < 3; ++i) m += (d[i] += k * (u[i] - d[i])) * d[i];
                m = std::sqrt(m);
                if (!(m > 1e-6f)) return false;
                for (int i = 0; i < 3; ++i) d[i] /= m;
            }
        }
        at = now;
        for (int i = 0; i < 3; ++i) out[i] = d[i];
        return finite3(out);
    }
};

// A record near the eye, for picking the ship's rotation.
struct NearRecord {
    uint32_t index;
    float dist;
    uint32_t quat[2];
    float pos[3];
};

// Every record within maxDistance of eye whose quaternion is plausible and whose scale is near 1 (the ship's rigid parts; skinned
// and scaled things drop out), up to `cap`, scanning records [from, to).
inline int collectNear(const uint8_t* bytes, size_t byteCount, unsigned stride, uint32_t from, uint32_t to, const float eye[3],
                       float maxDistance, NearRecord* out, int cap) {
    const uint32_t n = static_cast<uint32_t>(byteCount / stride);
    if (to > n) to = n;
    int count = 0;
    for (uint32_t i = from; i < to && count < cap; ++i) {
        const uint8_t* rec = bytes + static_cast<size_t>(i) * stride;
        float pos[3];
        std::memcpy(pos, rec + kRecordPosOffset, 12);
        if (!finite3(pos)) continue;
        const float d = distance(pos, eye);
        if (!(d <= maxDistance)) continue;
        float scale;
        std::memcpy(&scale, rec + kRecordScaleOffset, 4);
        if (!(scale > 0.9f && scale < 1.1f)) continue;
        uint32_t qb[2];
        std::memcpy(qb, rec + kRecordQuatOffset, 8);
        float q[4];
        unpackQuat(qb, q);
        if (!plausibleQuat(q)) continue;
        out[count++] = {i, d, {qb[0], qb[1]}, {pos[0], pos[1], pos[2]}};
    }
    return count;
}

// The ship's rotation from the records near the eye: the ship's rigid parts (cockpit fittings, hull pieces) all carry the ship's
// own packed quaternion, bit for bit (flown 2026-12-05: several records 0.2..7 m from the eye shared one quaternion, and in that
// record's frame the camera stayed within about 11 degrees -- the cockpit swing -- while the world turned 70..113 degrees). So the
// pick is the largest group of identical quaternions (two members at least), ties to the group whose nearest member is nearest.
struct ShipPick {
    bool found = false;
    uint32_t quat[2] = {0, 0};
    int members = 0;
    float nearest = 0;
};
inline ShipPick pickShip(const NearRecord* recs, int n, int minMembers = 2) {
    ShipPick best;
    for (int i = 0; i < n; ++i) {
        bool seen = false;
        for (int k = 0; k < i && !seen; ++k)
            seen = recs[k].quat[0] == recs[i].quat[0] && recs[k].quat[1] == recs[i].quat[1];
        if (seen) continue;
        int members = 0;
        float nearest = 1e30f;
        for (int k = i; k < n; ++k)
            if (recs[k].quat[0] == recs[i].quat[0] && recs[k].quat[1] == recs[i].quat[1]) {
                ++members;
                if (recs[k].dist < nearest) nearest = recs[k].dist;
            }
        if (members < minMembers) continue;
        if (!best.found || members > best.members || (members == best.members && nearest < best.nearest)) {
            best.found = true;
            best.quat[0] = recs[i].quat[0];
            best.quat[1] = recs[i].quat[1];
            best.members = members;
            best.nearest = nearest;
        }
    }
    return best;
}

// Quaternion helpers for following the ship through fast turns (x, y, z, w).
inline void qmul(const float a[4], const float b[4], float o[4]) {
    o[0] = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
    o[1] = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
    o[2] = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
    o[3] = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
}
inline double quatAngleDegF(const float a[4], const float b[4]) {
    double d = std::fabs(static_cast<double>(a[0]) * b[0] + static_cast<double>(a[1]) * b[1] + static_cast<double>(a[2]) * b[2] +
                         static_cast<double>(a[3]) * b[3]);
    d = d > 1.0 ? 1.0 : d;
    return 2.0 * std::acos(d) * 57.29577951308232;
}
// Where the ship's rotation should be now, from its last two: the last rotation step (world frame, last * conj(prev)) carried on for
// `f` more steps. f = 0 gives `last`.
inline void predictQuat(const float prev[4], const float last[4], double f, float out[4]) {
    float pc[4] = {-prev[0], -prev[1], -prev[2], prev[3]}, step[4];
    qmul(last, pc, step);
    if (step[3] < 0) for (int i = 0; i < 4; ++i) step[i] = -step[i];
    const double half = std::acos(step[3] > 1.0f ? 1.0 : static_cast<double>(step[3]));
    const double s = std::sin(half);
    float part[4] = {0, 0, 0, 1};
    if (s > 1e-6) {
        const double h2 = half * f;
        const double k = std::sin(h2) / s;
        part[0] = static_cast<float>(step[0] * k);
        part[1] = static_cast<float>(step[1] * k);
        part[2] = static_cast<float>(step[2] * k);
        part[3] = static_cast<float>(std::cos(h2));
    }
    qmul(part, last, out);
}

// The ship's group again after the records were reshuffled: of the groups (two members at least), the one whose quaternion is nearest
// the expected rotation, if within maxDeg; without an expectation, the largest (pickShip). Flown 2026-12-05: in fast rolls the
// reshuffled pool's largest group was sometimes something else near the eye (a group at 0 m whose frame the camera was 156 degrees
// out of), and taking it shook the arrow.
inline ShipPick pickShipNear(const NearRecord* recs, int n, const float expect[4], bool haveExpect, double maxDeg) {
    if (!haveExpect) return pickShip(recs, n);
    ShipPick best;
    double bestAngle = maxDeg;
    for (int i = 0; i < n; ++i) {
        bool seen = false;
        for (int k = 0; k < i && !seen; ++k)
            seen = recs[k].quat[0] == recs[i].quat[0] && recs[k].quat[1] == recs[i].quat[1];
        if (seen) continue;
        int members = 0;
        float nearest = 1e30f;
        for (int k = i; k < n; ++k)
            if (recs[k].quat[0] == recs[i].quat[0] && recs[k].quat[1] == recs[i].quat[1]) {
                ++members;
                if (recs[k].dist < nearest) nearest = recs[k].dist;
            }
        if (members < 2) continue;
        float q[4];
        unpackQuat(recs[i].quat, q);
        const double a = quatAngleDegF(q, expect);
        if (a < bestAngle || (best.found && a == bestAngle && members > best.members)) {
            bestAngle = a;
            best.found = true;
            best.quat[0] = recs[i].quat[0];
            best.quat[1] = recs[i].quat[1];
            best.members = members;
            best.nearest = nearest;
        }
    }
    return best;
}

// The camera's own place in the ship (its forward and up axes in the ship's frame) tells the ship's group from anything else near the
// eye: the camera is fixed in the cockpit (but for a few degrees of swing), so in the ship's frame its axes sit where they always sit,
// while in a gimballed weapon's, a turret's or a landing gear's frame they wander. Flown 2026-12-05: steering by the expected rotation
// alone settled on two- and three-record groups 10..20 m out whose frames held the camera 12..22 degrees off, and the arrow bounced.
// Each group is scored by how far the camera's axes in its frame are from their learned place; the nearest within maxDeg wins.
struct CameraInShip {
    // Flown 2026-12-05: at rest the camera looks exactly along the ship's +z with +y up (the learned place came out (0,0,1)/(0,1,0)
    // to three decimals, docked and in flight). So it starts there, already "learned": no first learn that a gimbal's or the station's
    // group can poison, and nothing to lose when the ship's group goes missing for a while.
    bool have = true;
    float fwd[3] = {0, 0, 1}, up[3] = {0, 1, 0};
    float k = 0.02f;
    static void axesIn(const uint32_t quatBits[2], const float fW[3], const float uW[3], float f[3], float u[3]) {
        float q[4], qc[4];
        unpackQuat(quatBits, q);
        conj(q, qc);
        turn(qc, fW, f);
        turn(qc, uW, u);
    }
    double score(const uint32_t quatBits[2], const float fW[3], const float uW[3]) const {
        float f[3], u[3];
        axesIn(quatBits, fW, uW, f, u);
        return angleDeg(f, fwd) + angleDeg(u, up);
    }
    // The camera's swing from its usual place (degrees): the larger of the forward and up axes' angles.
    double swing(const uint32_t quatBits[2], const float fW[3], const float uW[3]) const {
        float f[3], u[3];
        axesIn(quatBits, fW, uW, f, u);
        const double a = angleDeg(f, fwd), b = angleDeg(u, up);
        return a > b ? a : b;
    }
    void learn(const uint32_t quatBits[2], const float fW[3], const float uW[3]) {
        float f[3], u[3];
        axesIn(quatBits, fW, uW, f, u);
        if (!have) { for (int i = 0; i < 3; ++i) { fwd[i] = f[i]; up[i] = u[i]; } have = true; return; }
        for (int i = 0; i < 3; ++i) { fwd[i] += k * (f[i] - fwd[i]); up[i] += k * (u[i] - up[i]); }
        const float nf = std::sqrt(dot3(fwd, fwd)), nu = std::sqrt(dot3(up, up));
        for (int i = 0; i < 3; ++i) { fwd[i] /= nf; up[i] /= nu; }
    }
    // Learn only from a frame already within maxDeg of the usual place: a wrong group's frame cannot drag it.
    bool learnIfClose(const uint32_t quatBits[2], const float fW[3], const float uW[3], double maxDeg) {
        if (have && swing(quatBits, fW, uW) > maxDeg) return false;
        learn(quatBits, fW, uW);
        return true;
    }
};
// The ship's group: the largest group whose frame keeps the camera within maxSwing of its usual place (ties to the smaller swing).
// Flown 2026-12-05 (scan detail lines): the ship's own group is by far the largest near the eye (20-35 parts within a few metres),
// weapons and other moving parts are groups of 3-6 pointing elsewhere (60-180 degrees off), and in hard rolls and pitches the camera
// really does swing 10-15 degrees from its usual place in the ship's own group. So size decides, and the swing limit only throws out
// groups that point somewhere else entirely; judging by the swing itself refused the ship in exactly the moves that matter.
inline ShipPick pickShipByCamera(const NearRecord* recs, int n, const CameraInShip& cis, const float fW[3], const float uW[3], double maxSwing,
                                 double* bestSwing = nullptr) {
    if (!cis.have) return pickShip(recs, n, 6);   // nothing to judge by: only a group the size of the cockpit's and hull's
    ShipPick best;
    double bestS = 1e9;
    for (int i = 0; i < n; ++i) {
        bool seen = false;
        for (int k = 0; k < i && !seen; ++k)
            seen = recs[k].quat[0] == recs[i].quat[0] && recs[k].quat[1] == recs[i].quat[1];
        if (seen) continue;
        int members = 0;
        float nearest = 1e30f;
        for (int k = i; k < n; ++k)
            if (recs[k].quat[0] == recs[i].quat[0] && recs[k].quat[1] == recs[i].quat[1]) {
                ++members;
                if (recs[k].dist < nearest) nearest = recs[k].dist;
            }
        if (members < 2) continue;
        const double s = cis.swing(recs[i].quat, fW, uW);
        if (s > maxSwing) continue;
        if (!best.found || members > best.members || (members == best.members && s < bestS)) {
            bestS = s;
            best.found = true;
            best.quat[0] = recs[i].quat[0];
            best.quat[1] = recs[i].quat[1];
            best.members = members;
            best.nearest = nearest;
        }
    }
    if (bestSwing) *bestSwing = bestS;
    return best;
}

// The ship's rotation (ship -> world, x y z w) that puts the camera's world axes (fW, uW) at the given axes in the ship's frame (fS, uS).
// Used when the pool has not been written yet for the frame a camera sample belongs to (trace flown 2026-12-05: then the ship's
// rotation is the frame before's, 17-19 ms old, and in a 350 deg/s roll that one frame put the camera 5-7 degrees off for a frame, the
// jitter in fast rolls). The camera's swing in the ship changes smoothly (well under 0.1 degree a frame), so holding it for that frame
// and turning the ship with the camera is exact to within that.
inline void shipFromCamera(const float fW[3], const float uW[3], const float fS[3], const float uS[3], float q[4]) {
    auto triad = [](const float f[3], const float u[3], float m[3][3]) {   // columns: f, u orthogonalised, f x u
        float a[3] = {f[0], f[1], f[2]};
        float na = std::sqrt(dot3(a, a));
        for (float& x : a) x /= na;
        float b[3] = {u[0] - dot3(u, a) * a[0], u[1] - dot3(u, a) * a[1], u[2] - dot3(u, a) * a[2]};
        float nb = std::sqrt(dot3(b, b));
        for (float& x : b) x /= nb;
        const float c[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
        for (int i = 0; i < 3; ++i) { m[i][0] = a[i]; m[i][1] = b[i]; m[i][2] = c[i]; }
    };
    float A[3][3], B[3][3], R[3][3];
    triad(fS, uS, A);
    triad(fW, uW, B);
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) R[i][j] = B[i][0] * A[j][0] + B[i][1] * A[j][1] + B[i][2] * A[j][2];   // R = B A^T
    const float tr = R[0][0] + R[1][1] + R[2][2];
    if (tr > 0) {
        const float s = std::sqrt(tr + 1.0f) * 2.0f;
        q[3] = 0.25f * s; q[0] = (R[2][1] - R[1][2]) / s; q[1] = (R[0][2] - R[2][0]) / s; q[2] = (R[1][0] - R[0][1]) / s;
    } else if (R[0][0] > R[1][1] && R[0][0] > R[2][2]) {
        const float s = std::sqrt(1.0f + R[0][0] - R[1][1] - R[2][2]) * 2.0f;
        q[3] = (R[2][1] - R[1][2]) / s; q[0] = 0.25f * s; q[1] = (R[0][1] + R[1][0]) / s; q[2] = (R[0][2] + R[2][0]) / s;
    } else if (R[1][1] > R[2][2]) {
        const float s = std::sqrt(1.0f + R[1][1] - R[0][0] - R[2][2]) * 2.0f;
        q[3] = (R[0][2] - R[2][0]) / s; q[0] = (R[0][1] + R[1][0]) / s; q[1] = 0.25f * s; q[2] = (R[1][2] + R[2][1]) / s;
    } else {
        const float s = std::sqrt(1.0f + R[2][2] - R[0][0] - R[1][1]) * 2.0f;
        q[3] = (R[1][0] - R[0][1]) / s; q[0] = (R[0][2] + R[2][0]) / s; q[1] = (R[1][2] + R[2][1]) / s; q[2] = 0.25f * s;
    }
    const float n = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    for (int i = 0; i < 4; ++i) q[i] /= n;
}

// The groups of identical rotations among the records (members >= 2), for choosing the ship's at the camera's own time.
struct Group {
    uint32_t quat[2];
    int members;
    float nearest;
};
inline int groupsOf(const NearRecord* recs, int n, Group* out, int maxOut) {
    int ng = 0;
    for (int i = 0; i < n; ++i) {
        int j = 0;
        while (j < ng && !(out[j].quat[0] == recs[i].quat[0] && out[j].quat[1] == recs[i].quat[1])) ++j;
        if (j == ng) {
            if (ng == maxOut) continue;
            out[ng].quat[0] = recs[i].quat[0];
            out[ng].quat[1] = recs[i].quat[1];
            out[ng].members = 0;
            out[ng].nearest = 1e30f;
            ++ng;
        }
        ++out[j].members;
        if (recs[i].dist < out[j].nearest) out[j].nearest = recs[i].dist;
    }
    int k = 0;
    for (int j = 0; j < ng; ++j)
        if (out[j].members >= 2) out[k++] = out[j];
    return k;
}
// The ship's group for one camera sample. With a recent swing (refF, refU: the camera's axes in the ship's frame lately), the group
// that keeps the camera nearest that swing, within maxStep degrees (trace flown 2026-12-05: the real swing moves well under a degree a
// frame, while a wrong group or a frame-old rotation moves it 5-30 degrees). Without one, the largest group within maxSwing of the
// usual place, preferring groups with a part within 15 m (the ship's own are within a few metres; another ship's or a station's
// group 25 m off was taken once). -1 when none qualifies.
inline int chooseGroup(const Group* g, int n, const CameraInShip& cis, const float fW[3], const float uW[3], const float* refF, const float* refU,
                       double maxStep, double maxSwing, double* outDev = nullptr) {
    int best = -1;
    double bestD = 1e9;
    if (refF && refU) {
        for (int i = 0; i < n; ++i) {
            float f[3], u[3];
            CameraInShip::axesIn(g[i].quat, fW, uW, f, u);
            const double a = angleDeg(f, refF), b = angleDeg(u, refU), d = a > b ? a : b;
            if (d <= maxStep && (d < bestD - 0.25 || (d < bestD + 0.25 && best >= 0 && g[i].members > g[best].members))) {
                best = i;
                bestD = d;
            }
        }
    } else {
        for (int pass = 0; pass < 2 && best < 0; ++pass)
            for (int i = 0; i < n; ++i) {
                if (pass == 0 && g[i].nearest > 15.0f) continue;
                const double sw = cis.swing(g[i].quat, fW, uW);
                if (sw > maxSwing) continue;
                if (best < 0 || g[i].members > g[best].members || (g[i].members == g[best].members && sw < bestD)) {
                    best = i;
                    bestD = sw;
                }
            }
    }
    if (outDev) *outDev = bestD;
    return best;
}

// The groups near the eye, largest first, for the log: members, nearest (m), the camera's swing in the group's frame, and (when given)
// the angle from the expected rotation. Writes at most `len` chars.
inline void describeGroups(const NearRecord* recs, int n, const CameraInShip& cis, const float fW[3], const float uW[3], const float* expect,
                           char* out, size_t len) {
    struct G { uint32_t q[2]; int m; float d; } g[16];
    int ng = 0;
    for (int i = 0; i < n; ++i) {
        int j = 0;
        while (j < ng && !(g[j].q[0] == recs[i].quat[0] && g[j].q[1] == recs[i].quat[1])) ++j;
        if (j == ng) { if (ng == 16) continue; g[ng] = {{recs[i].quat[0], recs[i].quat[1]}, 0, 1e30f}; ++ng; }
        ++g[j].m;
        if (recs[i].dist < g[j].d) g[j].d = recs[i].dist;
    }
    for (int a = 0; a < ng; ++a)
        for (int b = a + 1; b < ng; ++b)
            if (g[b].m > g[a].m) { G t = g[a]; g[a] = g[b]; g[b] = t; }
    size_t used = 0;
    if (len) out[0] = 0;
    for (int a = 0; a < ng && a < 8 && used + 1 < len; ++a) {
        double e = -1;
        if (expect) { float q[4]; unpackQuat(g[a].q, q); e = quatAngleDegF(q, expect); }
        const int w = std::snprintf(out + used, len - used, "%s[m=%d d=%.1f cam=%.1f exp=%.1f]", a ? " " : "", g[a].m, g[a].d,
                                    cis.swing(g[a].q, fW, uW), e);
        if (w < 0) break;
        used += static_cast<size_t>(w);
    }
}

inline double quatAngleDeg(const uint32_t a[2], const uint32_t b[2]) {
    float qa[4], qb[4];
    unpackQuat(a, qa);
    unpackQuat(b, qb);
    double d = std::fabs(static_cast<double>(qa[0]) * qb[0] + static_cast<double>(qa[1]) * qb[1] + static_cast<double>(qa[2]) * qb[2] +
                         static_cast<double>(qa[3]) * qb[3]);
    d = d > 1.0 ? 1.0 : d;
    return 2.0 * std::acos(d) * 57.29577951308232;
}

// The ship's quaternion that belongs with a camera sample. The pool is written once a frame and the camera several times, in an order
// that is not fixed, so a sample can see the ship's quaternion from the frame before or after its own: while turning that is a degree
// or so a frame, enough to shake the hologram lock (flown 2026-12-05). The camera is fixed in the ship but for the slow cockpit swing,
// so of the two latest quaternions the one that puts the camera's forward axis nearest its usual place in the ship is the right one.
struct PairChooser {
    bool have = false;
    float rest[3] = {0, 0, 1};
    float k = 0.05f;               // how quickly "its usual place" follows (per sample; about a second at a few samples a frame)
    uint64_t picks[2] = {0, 0};
    void reset() { have = false; picks[0] = picks[1] = 0; }
    // 0: `cur`, 1: `prev`. haveNow / havePrev say which exist.
    int choose(const float camForwardWorld[3], const uint32_t cur[2], bool haveCur, const uint32_t prev[2], bool havePrev) {
        float fc[3] = {0, 0, 1}, fp[3] = {0, 0, 1};
        auto inShip = [&](const uint32_t qb[2], float out[3]) {
            float q[4], qc[4];
            unpackQuat(qb, q);
            conj(q, qc);
            turn(qc, camForwardWorld, out);
        };
        int pick = -1;
        if (haveCur) inShip(cur, fc);
        if (havePrev) inShip(prev, fp);
        if (haveCur && havePrev && have) pick = angleDeg(fp, rest) < angleDeg(fc, rest) ? 1 : 0;
        else if (haveCur) pick = 0;
        else if (havePrev) pick = 1;
        if (pick < 0) return -1;
        const float* f = pick == 0 ? fc : fp;
        if (!have) { for (int i = 0; i < 3; ++i) rest[i] = f[i]; have = true; }
        else {
            for (int i = 0; i < 3; ++i) rest[i] += k * (f[i] - rest[i]);
            const float n = std::sqrt(dot3(rest, rest));
            if (n > 1e-6f) for (int i = 0; i < 3; ++i) rest[i] /= n;
        }
        ++picks[pick];
        return pick;
    }
};

// The pool frame that belongs with a camera sample, by position: the eye is fixed in the ship (to a centimetre), so the eye's offset
// from one of the ship's parts, turned into the ship's frame, is a constant -- for the pool frame of the camera's own frame. One frame
// off, it is off by the ship's travel in a frame (metres at speed) or by the offset turned through a frame's rotation (centimetres to
// decimetres in a fast roll), far more than the rotation chooser above could tell apart in fast rolls and full pitches (flown
// 2026-12-05). `learned` follows the chosen offset slowly; reset() when the reference part changes.
struct Snapshot {
    uint32_t quat[2];
    float pos[3];                  // the reference part's position
};
struct OffsetChooser {
    bool have = false;
    float learned[3] = {0, 0, 0};
    float k = 0.05f;
    uint64_t picks[2] = {0, 0};
    void reset() { have = false; }
    static void offsetIn(const Snapshot& s, const float eye[3], float out[3]) {
        float q[4], qc[4];
        unpackQuat(s.quat, q);
        conj(q, qc);
        const float rel[3] = {eye[0] - s.pos[0], eye[1] - s.pos[1], eye[2] - s.pos[2]};
        turn(qc, rel, out);
    }
    // 0: `cur`, 1: `prev`; -1 when neither exists.
    int choose(const float eye[3], const Snapshot& cur, bool haveCur, const Snapshot& prev, bool havePrev) {
        float oc[3] = {0, 0, 0}, op[3] = {0, 0, 0};
        if (haveCur) offsetIn(cur, eye, oc);
        if (havePrev) offsetIn(prev, eye, op);
        int pick = -1;
        if (haveCur && havePrev && have) pick = distance(op, learned) < distance(oc, learned) ? 1 : 0;
        else if (haveCur) pick = 0;
        else if (havePrev) pick = 1;
        if (pick < 0) return -1;
        const float* o = pick == 0 ? oc : op;
        if (!have) { for (int i = 0; i < 3; ++i) learned[i] = o[i]; have = true; }
        else for (int i = 0; i < 3; ++i) learned[i] += k * (o[i] - learned[i]);
        ++picks[pick];
        return pick;
    }
};

// Where the ship turns about, as the eye's offset from it in the ship's frame (r). The eye sits metres from the ship's centre, so when
// the ship pitches or rolls the eye swings on an arc: its velocity is the ship's plus omega x r, about 10 m/s at 1 rad/s and 10 m,
// which tilted the arrow by degrees in fast pitches (more than in rolls, whose axis runs nearer the cockpit; flown 2026-12-05). Over a
// short window the eye is e(t) = C(t) + R(t) r with the centre C(t) = C0 + V t + A t^2 / 2: linear in C0, V, A and r, so twelve
// unknowns by least squares, solvable whenever the ship turned enough within the window. r is a property of the ship, so the fits are
// averaged; the centre's own track, e - R r, is what the velocity is taken from.
struct CenterFit {
    static constexpr int kCap = 64;
    double t[kCap];
    double e[kCap][3];
    float q[kCap][4];
    int head = 0, count = 0;
    bool haveR = false;
    bool locked = false;
    double r[3] = {0, 0, 0};
    double hist[5][3] = {};
    int histCount = 0, histHead = 0;
    int goodFits = 0;
    uint64_t fits = 0, rejected = 0;
    uint64_t rejectedFew = 0, rejectedTurn = 0, rejectedSolve = 0, rejectedR = 0, rejectedAccel = 0, stray = 0;
    double minTurnDeg = 1.5;                // a window must turn this much to separate r from the centre's own travel
    double maxR = 15.0;                     // metres; cockpit-to-CoM offset bound (beyond this is a bad solve)
    double maxAccel = 60.0;                 // m/s^2; reject fits corrupted by boost/hard-braking linear acceleration
    bool trustworthy() const { return haveR && (locked || goodFits >= 3); }
    void reset() { head = count = 0; }      // n.b. r is a property of the ship and survives a reset of the window
    void add(double now, const float eye[3], const uint32_t quatBits[2]) {
        if (count) {                                   // a coordinate re-anchor (kilometres in a frame) starts the window again
            const int last = (head + kCap - 1) % kCap;
            const double d[3] = {eye[0] - e[last][0], eye[1] - e[last][1], eye[2] - e[last][2]};
            if (std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) > 200.0 || now <= t[last]) reset();
        }
        t[head] = now;
        for (int i = 0; i < 3; ++i) e[head][i] = eye[i];
        unpackQuat(quatBits, q[head]);
        head = (head + 1) % kCap;
        if (count < kCap) ++count;
    }
    static bool solve6(double a[6][7], double out[6]) {  // Gaussian elimination with partial pivoting on a 6x7 augmented matrix
        for (int c = 0; c < 6; ++c) {
            int p = c;
            for (int i = c + 1; i < 6; ++i) if (std::fabs(a[i][c]) > std::fabs(a[p][c])) p = i;
            if (std::fabs(a[p][c]) < 1e-12) return false;
            if (p != c) for (int j = 0; j < 7; ++j) { const double tmp = a[c][j]; a[c][j] = a[p][j]; a[p][j] = tmp; }
            for (int i = 0; i < 6; ++i) {
                if (i == c) continue;
                const double f = a[i][c] / a[c][c];
                for (int j = c; j < 7; ++j) a[i][j] -= f * a[c][j];
            }
        }
        for (int i = 0; i < 6; ++i) out[i] = a[i][6] / a[i][i];
        return true;
    }
    static bool solve3(double a[3][4]) {    // Gaussian elimination with partial pivoting on a 3x4 augmented matrix
        for (int c = 0; c < 3; ++c) {
            int p = c;
            for (int i = c + 1; i < 3; ++i) if (std::fabs(a[i][c]) > std::fabs(a[p][c])) p = i;
            if (std::fabs(a[p][c]) < 1e-12) return false;
            if (p != c) for (int j = 0; j < 4; ++j) { const double tmp = a[c][j]; a[c][j] = a[p][j]; a[p][j] = tmp; }
            for (int i = 0; i < 3; ++i) {
                if (i == c) continue;
                const double f = a[i][c] / a[c][c];
                for (int j = c; j < 4; ++j) a[i][j] -= f * a[c][j];
            }
        }
        for (int i = 0; i < 3; ++i) a[i][3] /= a[i][i];
        return true;
    }
    // Fit the eye's offset from the ship's rotation centre. In FA-off the ship keeps its world velocity V while it turns, and the
    // eye (fixed in the cockpit) traces an arc: for each pair of samples, de/dt = (dR/dt) r + V, with r fixed in ship axes and V
    // fixed in world. Subtract the means over the window to remove V, leaving a linear 3-unknown least-squares problem for r -- far
    // better conditioned than solving for V, acceleration and r together (which wandered by 10+ m in flight).
    //
    // Once r is known the centre is eye - R r; its velocity is the true Newtonian velocity, which stays put in world as the ship
    // rotates (the prograde marker stops following the cockpit). r only changes on a new fit; the average converges as fits grow.
    bool fit(int n = 24) {
        if (count < n) return false;
        double w[kCap][3], M[kCap][3][3], wsum[3] = {}, Msum[3][3] = {}, turnTotal = 0.0, tsum = 0.0;
    int m = 0;
    for (int s = 1; s < n; ++s) {
        const int i = (head + kCap - n + s - 1) % kCap;
        const int j = (head + kCap - n + s) % kCap;
        const double dt = t[j] - t[i];
        if (!(dt > 0.001 && dt < 0.2)) continue;
        float qa[4], qb[4];
        for (int c = 0; c < 4; ++c) { qa[c] = q[i][c]; qb[c] = q[j][c]; }
        if (qa[0] * qb[0] + qa[1] * qb[1] + qa[2] * qb[2] + qa[3] * qb[3] < 0.0f)
            for (int c = 0; c < 4; ++c) qb[c] = -qb[c];       // the same rotation, not the antipode
        double dot = 0.0;
        for (int c = 0; c < 4; ++c) dot += qa[c] * qb[c];
        turnTotal += 2.0 * std::acos(std::max(-1.0, std::min(1.0, dot))) * (180.0 / 3.14159265358979323846);
        for (int k2 = 0; k2 < 3; ++k2) {
            const float unit[3] = {k2 == 0 ? 1.f : 0.f, k2 == 1 ? 1.f : 0.f, k2 == 2 ? 1.f : 0.f};
            float ca[3], cb[3];
            turn(qa, unit, ca);
            turn(qb, unit, cb);
            for (int a = 0; a < 3; ++a) { M[m][a][k2] = (cb[a] - ca[a]) / dt; Msum[a][k2] += M[m][a][k2]; }
        }
        for (int a = 0; a < 3; ++a) {
            w[m][a] = (e[j][a] - e[i][a]) / dt;
            wsum[a] += w[m][a];
        }
        tsum += (t[i] + t[j]) * 0.5;
        ++m;
    }
    if (m < 8) { ++rejected; ++rejectedFew; return false; }
    if (turnTotal < minTurnDeg) { ++rejected; ++rejectedTurn; return false; }
    const double tmid = tsum / m;
    for (int a = 0; a < 3; ++a) wsum[a] /= m;
    for (int a = 0; a < 3; ++a) for (int b = 0; b < 3; ++b) Msum[a][b] /= m;
    // Normal equations for six unknowns: r[3] (the eye's offset) and A[3] (the centre's acceleration over the window).
    // y = w - wbar - A tau = (M - Mbar) r; tau is the sample time from the window's middle. C0 and V drop out
    // by differencing, so the system is far better conditioned than a direct 12-unknown fit.
    double G[6][7] = {};
    // Re-run the pairs to get their midpoints (the first pass needed only the means).
    int p = 0;
    for (int s = 1; s < n; ++s) {
        const int i = (head + kCap - n + s - 1) % kCap;
        const int j = (head + kCap - n + s) % kCap;
        const double dt = t[j] - t[i];
        if (!(dt > 0.001 && dt < 0.2)) continue;
        const double tau = (t[i] + t[j]) * 0.5 - tmid;
        for (int a = 0; a < 3; ++a) {
            const double y = w[p][a] - wsum[a];
            for (int b = 0; b < 3; ++b) {
                const double db = M[p][a][b] - Msum[a][b];
                G[b][6] += db * y;
                for (int c = 0; c < 3; ++c) G[b][c] += db * (M[p][a][c] - Msum[a][c]);
                G[b][3 + a] += db * tau;                 // acceleration A[a] couples into this row
                G[3 + a][b] += db * tau;
            }
            G[3 + a][6] += tau * y;
            G[3 + a][3 + a] += tau * tau;
        }
        ++p;
    }
    double sol[6];
    {
        double aug[6][7];
        for (int i = 0; i < 6; ++i) for (int j = 0; j < 7; ++j) aug[i][j] = G[i][j];
        if (!solve6(aug, sol)) { ++rejected; ++rejectedSolve; return false; }
    }
    double cand[3];
    for (int b = 0; b < 3; ++b) cand[b] = sol[b];
    const double accel = std::sqrt(sol[3] * sol[3] + sol[4] * sol[4] + sol[5] * sol[5]);
    if (!std::isfinite(accel) || accel > maxAccel) { ++rejected; ++rejectedAccel; return false; }
    const double len = std::sqrt(cand[0] * cand[0] + cand[1] * cand[1] + cand[2] * cand[2]);
    if (!std::isfinite(len) || len > maxR) { ++rejected; ++rejectedR; return false; }
    // Push candidate into rolling 5-sample median buffer to kill single-window outliers before EMA/lock.
    for (int b = 0; b < 3; ++b) hist[histHead][b] = cand[b];
    histHead = (histHead + 1) % 5;
    if (histCount < 5) ++histCount;
    double med[3];
    for (int b = 0; b < 3; ++b) {
        double tmp[5];
        for (int k = 0; k < histCount; ++k) tmp[k] = hist[k][b];
        for (int i = 1; i < histCount; ++i) {
            const double x = tmp[i]; int j = i - 1;
            while (j >= 0 && tmp[j] > x) { tmp[j + 1] = tmp[j]; --j; }
            tmp[j + 1] = x;
        }
        med[b] = histCount % 2 ? tmp[histCount / 2] : 0.5 * (tmp[histCount / 2 - 1] + tmp[histCount / 2]);
    }
    if (!haveR) {
        for (int b = 0; b < 3; ++b) r[b] = med[b];
        haveR = true;
        goodFits = 1;
        stray = 0;
    } else {
        const double diff = std::sqrt((med[0]-r[0])*(med[0]-r[0]) + (med[1]-r[1])*(med[1]-r[1]) + (med[2]-r[2])*(med[2]-r[2]));
        if (diff < 1.5) {
            if (!locked) {
                for (int b = 0; b < 3; ++b) r[b] += 0.25 * (med[b] - r[b]);
                if (++goodFits >= 6) locked = true;
            }
            stray = 0;
        } else if (++stray >= 8) {                // eight consistent disagreements: a different ship, re-learn
            for (int b = 0; b < 3; ++b) r[b] = med[b];
            goodFits = 1;
            locked = false;
            stray = 0;
        }
    }
    ++fits;
    return true;
}
    // The centre for an eye and the ship's quaternion: eye - R r. Until the fit is trustworthy, fall back to raw eye.
    void center(const float eye[3], const uint32_t quatBits[2], float out[3]) const {
        if (!trustworthy()) { for (int i = 0; i < 3; ++i) out[i] = eye[i]; return; }
        float qq[4], rr[3] = {static_cast<float>(r[0]), static_cast<float>(r[1]), static_cast<float>(r[2])}, w[3];
        unpackQuat(quatBits, qq);
        turn(qq, rr, w);
        for (int i = 0; i < 3; ++i) out[i] = eye[i] - w[i];
    }
};

// Whether a newly fitted turning-centre offset may replace the one in use. While the eye is nearly still, a large change
// is not the ship: head-look turns the camera without moving the eye, and the fit then reads the offset as about zero
// (flight 2026-12-31 22:40:07 PT, eye fixed, view turned 66 deg, offset went from (-4.19, 0.77, -2.67) m to 0). Once the
// ship creeps and turns, that offset jumps again (11 m at 22:40:32), and each jump moves the tracked centre by metres.
// The jump is published as speed well above the deadzone, with a direction that swings by 100 degrees a second.
inline bool centreOffsetJumpAllowed(float eyeSpeed, double jumpMetres) {
    if (!(jumpMetres > 0.75)) return true;
    return eyeSpeed >= 15.0f;
}

// ---- the shared frame (Flight Vector's EIV1 contract, shared/vector_telemetry.h; the EDMC plugin's telemetry.py reads it) -----------

constexpr uint32_t kMagic = 0x31495645u;   // 'EIV1'
constexpr uint32_t kVersion = 2;
constexpr uint32_t kFlagPrograde = 1u << 0, kFlagRetrograde = 1u << 1, kFlagVelocity = 1u << 2, kFlagCamera = 1u << 3,
                   kFlagMetres = 1u << 8, kFlagViewDirection = 1u << 9, kFlagShipPose = 1u << 10, kFlagShipDirection = 1u << 11,
                   kFlagShipQuat = 1u << 12;
struct Frame {
    uint32_t magic, version, size, sequence;
    uint64_t frame, timestampUs;
    float progradeU, progradeV, retrogradeU, retrogradeV;
    float speed, pad0;
    uint32_t flags, pad1;
    float view[4];                 // 64: right, up, forward, 0
    float shipDirection[4];        // 80
    float cameraRight[4];          // 96
    float cameraUp[4];             // 112
    float cameraForward[4];        // 128
    float eye[4];                  // 144: here 0 (the plugin's lock uses rotation only); [3] = 3, "none"
    float projection[4];           // 160: fx, fy, cx, cy
    float shipQuat[4];             // 176: the ship's rotation, ship -> world (x, y, z, w); with kFlagShipQuat. Readers of 176 bytes skip it.
};
static_assert(sizeof(Frame) == 192, "the shared frame is 192 bytes");
static_assert(offsetof(Frame, view) == 64 && offsetof(Frame, shipDirection) == 80 && offsetof(Frame, projection) == 160, "EIV1 v2 layout");

// The direction's point on screen. No marker is drawn outside the view (the marker is one end of the velocity line, and a
// pinned edge point reads as a direction the ship is not travelling). The plugin resets its marker smoother when a marker
// goes invalid, so the wish is to see none when it is off screen, not a clamped one.
inline bool projectDirection(const float rows[6][4], const float v[3], float& u, float& w) {
    const float cx = rows[0][0] * v[0] + rows[1][0] * v[1] + rows[2][0] * v[2];
    const float cy = rows[0][1] * v[0] + rows[1][1] * v[1] + rows[2][1] * v[2];
    const float cw = rows[0][3] * v[0] + rows[1][3] * v[1] + rows[2][3] * v[2];
    if (!std::isfinite(cx) || !std::isfinite(cy) || !std::isfinite(cw) || cw <= 0.0f) return false;
    u = (cx / cw) * 0.5f + 0.5f;
    w = 0.5f - (cy / cw) * 0.5f;
    return std::isfinite(u) && std::isfinite(w) && u >= 0.0f && u <= 1.0f && w >= 0.0f && w <= 1.0f;
}

// A marker is drawn only where it lands on the screen. A direction almost in the camera's plane projects to hundreds of
// screen widths (the trace of 2026-12-11 had 473); the plugin clamps such a point to the edge, where it sticks until the
// direction swings back. Off screen is better told as "no marker".
inline bool onScreen(float u, float v) { return u >= 0.0f && u <= 1.0f && v >= 0.0f && v <= 1.0f; }

// One frame from the camera, the velocity (if known) and the ship's quaternion (if known). Below minSpeed the ship counts as
// stationary: speed 0 and no direction, as ED-UP's exporter did.
inline Frame buildFrame(const float rows[6][4], const Camera& cam, bool haveVelocity, const float vel[3], bool haveShip,
                        const uint32_t shipQuat[2], uint64_t frameNo, uint64_t timestampUs, float minSpeed = 0.1f) {
    Frame f{};
    f.magic = kMagic;
    f.version = kVersion;
    f.size = sizeof(Frame);
    f.frame = frameNo;
    f.timestampUs = timestampUs;
    f.flags = kFlagCamera | kFlagMetres;
    float q[4] = {0, 0, 0, 1}, qc[4] = {0, 0, 0, 1};
    if (haveShip) {
        unpackQuat(shipQuat, q);
        conj(q, qc);
        turn(qc, cam.right, f.cameraRight);
        turn(qc, cam.up, f.cameraUp);
        turn(qc, cam.forward, f.cameraForward);
        f.eye[3] = 3.0f;
        f.projection[0] = cam.fx; f.projection[1] = cam.fy; f.projection[2] = cam.cx; f.projection[3] = cam.cy;
        f.flags |= kFlagShipPose;
        for (int i = 0; i < 4; ++i) f.shipQuat[i] = q[i];
        f.flags |= kFlagShipQuat;
    }
    if (!haveVelocity) return f;
    f.flags |= kFlagVelocity;
    const float speed = std::sqrt(dot3(vel, vel));
    if (!(speed >= minSpeed)) return f;                    // stationary: velocity known, zero, no direction
    f.speed = speed;
    const float d[3] = {vel[0] / speed, vel[1] / speed, vel[2] / speed};
    const float r[3] = {-d[0], -d[1], -d[2]};
    if (projectDirection(rows, d, f.progradeU, f.progradeV) && onScreen(f.progradeU, f.progradeV)) f.flags |= kFlagPrograde;
    else f.progradeU = f.progradeV = 0;
    if (projectDirection(rows, r, f.retrogradeU, f.retrogradeV) && onScreen(f.retrogradeU, f.retrogradeV)) f.flags |= kFlagRetrograde;
    else f.retrogradeU = f.retrogradeV = 0;
    f.view[0] = dot3(d, cam.right);
    f.view[1] = dot3(d, cam.up);
    f.view[2] = dot3(d, cam.forward);
    f.flags |= kFlagViewDirection;
    if (haveShip) {
        turn(qc, d, f.shipDirection);
        f.flags |= kFlagShipDirection;
    }
    return f;
}

}  // namespace fv
