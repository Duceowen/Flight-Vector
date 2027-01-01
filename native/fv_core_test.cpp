// Tests for fv_core.h. Build: cl /std:c++17 /EHsc fv_core_test.cpp (or g++ -std=c++17). Exit 0 when every check passes.
#include "fv_core.h"

#include <cstdio>
#include <string>
#include <vector>

namespace {
int g_checks = 0, g_failed = 0;
void check(bool ok, const char* what) {
    ++g_checks;
    if (!ok) { ++g_failed; std::printf("FAILED: %s\n", what); }
}
bool closeTo(float a, float b, float tol) { return std::fabs(a - b) <= tol; }

void packQuat(const float q[4], uint32_t bits[2]) {
    uint32_t p[4];
    for (int i = 0; i < 4; ++i) p[i] = static_cast<uint32_t>(std::lround((q[i] + 1.0f) * 32767.0f)) & 0xFFFFu;
    bits[0] = p[0] | (p[1] << 16);
    bits[1] = p[2] | (p[3] << 16);
}
void axisAngle(float ax, float ay, float az, float deg, float q[4]) {
    const float h = deg * 0.008726646f, n = std::sqrt(ax * ax + ay * ay + az * az), s = std::sin(h) / n;
    q[0] = ax * s; q[1] = ay * s; q[2] = az * s; q[3] = std::cos(h);
}
void qmul(const float a[4], const float b[4], float out[4]) {   // rotate by a, then by b
    out[0] = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
    out[1] = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
    out[2] = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
    out[3] = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
}
// The game's layout: camera-relative clip columns (no translation from the eye), row 274 forward, row 275 the world eye.
void rowsFor(const float r[3], const float u[3], const float f[3], const float eye[3], float fx, float fy, float rows[6][4]) {
    std::memset(rows, 0, sizeof(float) * 24);
    for (int k = 0; k < 3; ++k) {
        rows[k][0] = fx * r[k];
        rows[k][1] = fy * u[k];
        rows[k][3] = f[k];
        rows[4][k] = f[k];
        rows[5][k] = eye[k];
    }
    rows[3][2] = 0.025f;   // the near term
}
void putRecord(std::vector<uint8_t>& pool, uint32_t index, const float pos[3], const uint32_t qb[2], uint32_t base = 7) {
    uint8_t* rec = pool.data() + static_cast<size_t>(index) * fv::kRecordBytes;
    const float scale = 1.0f;
    std::memcpy(rec, &base, 4);
    std::memcpy(rec + fv::kRecordScaleOffset, &scale, 4);
    std::memcpy(rec + fv::kRecordQuatOffset, qb, 8);
    std::memcpy(rec + fv::kRecordPosOffset, pos, 12);
}

void cameraTests() {
    const float r[3] = {1, 0, 0}, u[3] = {0, 1, 0}, f[3] = {0, 0, 1}, eye[3] = {1000.0f, -20.0f, 5000.0f};
    float rows[6][4];
    rowsFor(r, u, f, eye, 0.615f, 1.470f, rows);
    fv::Camera c;
    check(fv::readCamera(rows, c), "a perspective camera reads");
    check(closeTo(c.aspect(), 1.470f / 0.615f, 1e-3f), "the aspect is fy / fx (2.39 on a 3440x1440 screen)");
    check(closeTo(c.eye[2], 5000.0f, 1e-3f) && closeTo(c.forward[2], 1.0f, 1e-6f), "the eye is row 275 and the axes come back");
    rows[0][2] = 0.5f;
    check(!fv::readCamera(rows, c), "rows with a clip z term are not this camera layout");
    rowsFor(r, u, f, eye, 0.615f, 1.470f, rows);
    rows[3][2] = 0.0f;
    check(!fv::readCamera(rows, c), "no near term, no camera");
}

void nearestTests() {
    std::vector<uint8_t> pool(64 * fv::kRecordBytes, 0);
    float q[4];
    axisAngle(0, 1, 0, 30, q);
    uint32_t qb[2];
    packQuat(q, qb);
    const float eye[3] = {100.0f, 50.0f, -200.0f};
    const float near1[3] = {100.0f, 50.01f, -200.0f}, near2[3] = {101.0f, 50.0f, -200.0f}, far[3] = {400.0f, 0.0f, 0.0f};
    putRecord(pool, 40, near2, qb);
    putRecord(pool, 12, near1, qb);
    putRecord(pool, 3, far, qb);
    const float zeroPos[3] = {100.0f, 50.0f, -200.0f};
    const uint32_t zeroQ[2] = {0, 0};
    putRecord(pool, 50, zeroPos, zeroQ);       // right at the eye but no valid quaternion: a zeroed slot
    fv::Nearest<4> n;
    const uint32_t scanned = fv::nearestRecords(pool.data(), pool.size(), eye, 20.0f, n);
    check(scanned == 64, "every whole record is scanned");
    check(n.count == 2 && n.index[0] == 12 && n.index[1] == 40, "the nearest records with a valid quaternion come back nearest first");
    check(closeTo(n.dist[0], 0.01f, 1e-3f), "with their distances");
    const fv::Record rec = fv::readRecord(pool.data() + 12 * fv::kRecordBytes);
    check(rec.quatBits[0] == qb[0] && rec.base == 7 && closeTo(rec.scale, 1.0f, 0), "a record's fields read back");
}

void strideTests() {
    // The flown pool's records are 336 bytes; the same fields at the same offsets within each.
    std::vector<uint8_t> pool(10 * fv::kPoolStride, 0);
    float q[4];
    axisAngle(0, 0, 1, 10, q);
    uint32_t qb[2];
    packQuat(q, qb);
    const float eye[3] = {5.0f, 5.0f, 5.0f}, pos[3] = {5.0f, 5.02f, 5.0f};
    uint8_t* rec = pool.data() + 7 * fv::kPoolStride;
    const float scale = 1.0f;
    std::memcpy(rec + fv::kRecordScaleOffset, &scale, 4);
    std::memcpy(rec + fv::kRecordQuatOffset, qb, 8);
    std::memcpy(rec + fv::kRecordPosOffset, pos, 12);
    fv::Nearest<4> n;
    check(fv::nearestRecords(pool.data(), pool.size(), eye, 1.0f, n, fv::kPoolStride) == 10 && n.count == 1 && n.index[0] == 7,
          "a 336-byte pool is scanned at its own stride");
}

void steadinessTests() {
    // The ship turns 90 degrees about up over 90 frames; the camera turns with it. Under the right convention the camera's forward in
    // the ship's frame stays put.
    fv::Steadiness ship, other;
    float otherQ[4];
    axisAngle(1, 0, 0, 20, otherQ);
    uint32_t otherBits[2];
    packQuat(otherQ, otherBits);
    for (int i = 0; i <= 90; ++i) {
        float q[4];
        axisAngle(0, 1, 0, static_cast<float>(i), q);
        uint32_t qb[2];
        packQuat(q, qb);
        float qu[4];
        fv::unpackQuat(qb, qu);
        const float fShip[3] = {0, 0, 1};
        float fWorld[3];
        fv::turn(qu, fShip, fWorld);
        ship.note(fWorld, qb);
        other.note(fWorld, otherBits);     // a record that does not turn with the ship (a station, a planet's tile)
    }
    check(ship.maxWorld > 85.0 && ship.maxWorld < 95.0, "the world turn is measured from the start");
    check(ship.maxUndo < 2.0, "the ship's record: the camera barely moves in its frame (only the packing's rounding)");
    check(std::string(ship.verdict()) == "ship", "and the verdict says ship");
    check(std::string(other.verdict()) == "not-ship", "a record that does not turn with the ship is not the ship");
}

void swingTests() {
    // The ship turns 120 degrees while the camera swings up to 6 degrees inside the cockpit: still the ship.
    fv::Steadiness s;
    for (int i = 0; i <= 120; ++i) {
        float q[4], sw[4];
        axisAngle(0.2f, 1, 0.1f, static_cast<float>(i), q);
        axisAngle(0, 1, 0, 6.0f * std::sin(i * 0.2f), sw);
        uint32_t qb[2];
        packQuat(q, qb);
        float qu[4];
        fv::unpackQuat(qb, qu);
        const float f0[3] = {0, 0, 1};
        float fShip[3], fWorld[3];
        fv::turn(sw, f0, fShip);
        fv::turn(qu, fShip, fWorld);
        s.note(fWorld, qb);
    }
    check(s.maxUndo < 8.0 && std::string(s.verdict()) == "ship", "a ship's record is still the ship through a 6 degree cockpit swing");
}

void speedTests() {
    fv::EyeSpeed s;
    for (int i = 0; i < 61; ++i) {
        const float eye[3] = {0.0f, 0.0f, 5.0f * static_cast<float>(i)};
        s.note(eye, i / 60.0);
    }
    check(closeTo(static_cast<float>(s.speed()), 300.0f, 0.5f), "the eye's movement gives the speed (5 m a 60 Hz frame = 300 m/s)");
    const float jump[3] = {0.0f, 5000.0f, 0.0f};
    s.note(jump, 61 / 60.0);
    check(s.jumps == 1, "a coordinate re-anchor is a jump, left out");
}
void velocityTests() {
    fv::Velocity v;
    float out[3];
    check(!v.get(out), "no velocity from one sample");
    for (int i = 0; i <= 60; ++i) {
        const float eye[3] = {3.0f * i, 0.0f, -1.5f * i};        // 180 m/s x, -90 m/s z at 60 Hz
        v.add(eye, i / 60.0);
    }
    check(v.get(out) && closeTo(out[0], 180.0f, 0.5f) && closeTo(out[2], -90.0f, 0.5f), "the velocity over the window");
    // A turn of the velocity: the last 0.12 s follow it, the 0.5 s window lags.
    fv::Velocity w;
    for (int i = 0; i <= 60; ++i) {
        const float eye[3] = {i <= 50 ? 3.0f * i : 150.0f, 0.0f, i <= 50 ? 0.0f : 3.0f * (i - 50)};
        w.add(eye, i / 60.0);
    }
    float shortV[3], longV[3];
    check(w.get(shortV, nullptr, 0.12) && w.get(longV) && shortV[2] > 170.0f && std::fabs(shortV[0]) < 1.0f && longV[0] > 100.0f,
          "the recent velocity follows a turn the half-second window still lags");
    const float jump[3] = {5000.0f, 0.0f, 0.0f};
    v.add(jump, 61 / 60.0);
    check(!v.get(out), "a re-anchor starts the window again");
    // Noisy positions: each step carries the whole noise, the slope spreads it over the window.
    fv::Velocity n;
    uint32_t seed = 1;
    auto noise = [&seed]() {
        seed = seed * 1664525u + 1013904223u;
        return static_cast<float>((seed >> 8) & 0xFFFF) / 65535.0f - 0.5f;
    };
    for (int i = 0; i <= 40; ++i) {
        const float eye[3] = {100.0f * i / 60.0f + noise(), noise(), noise()};
        n.add(eye, i / 60.0);
    }
    float med[3], fit[3];
    check(n.get(med) && n.slope(fit), "both estimators answer");
    check(std::fabs(fit[0] - 100.0f) < std::fabs(med[0] - 100.0f), "the slope is closer than the median of noisy steps");
}

void shipPickTests() {
    uint32_t ship[2], other[2], bone[2];
    float q[4];
    axisAngle(0, 1, 0, 40, q); packQuat(q, ship);
    axisAngle(1, 0, 0, 10, q); packQuat(q, other);
    axisAngle(0, 0, 1, 70, q); packQuat(q, bone);
    fv::NearRecord recs[] = {
        {1, 0.20f, {bone[0], bone[1]}, {0, 0, 0}},
        {2, 0.60f, {ship[0], ship[1]}, {0, 0, 0}}, {3, 2.0f, {ship[0], ship[1]}, {0, 0, 0}}, {4, 7.0f, {ship[0], ship[1]}, {0, 0, 0}},
        {5, 15.0f, {other[0], other[1]}, {0, 0, 0}}, {6, 16.0f, {other[0], other[1]}, {0, 0, 0}},
    };
    const fv::ShipPick p = fv::pickShip(recs, 6);
    check(p.found && p.quat[0] == ship[0] && p.quat[1] == ship[1] && p.members == 3, "the largest group of one quaternion is the ship");
    check(closeTo(p.nearest, 0.6f, 1e-6f), "with its nearest member's distance");
    fv::NearRecord lone[] = {{1, 0.2f, {bone[0], bone[1]}, {0, 0, 0}}};
    check(!fv::pickShip(lone, 1).found, "a quaternion nobody else shares is not picked");
    check(closeTo(static_cast<float>(fv::quatAngleDeg(ship, ship)), 0.0f, 0.5f) && fv::quatAngleDeg(ship, other) > 30.0, "quaternion angles");
    std::vector<uint8_t> pool(5 * fv::kPoolStride, 0);
    const float eye[3] = {0, 0, 0};
    for (uint32_t i = 0; i < 5; ++i) {
        uint8_t* rec = pool.data() + i * fv::kPoolStride;
        const float pos[3] = {static_cast<float>(i), 0, 0};
        const float scale = i == 3 ? 0.5f : 1.0f;
        std::memcpy(rec + fv::kRecordScaleOffset, &scale, 4);
        std::memcpy(rec + fv::kRecordQuatOffset, ship, 8);
        std::memcpy(rec + fv::kRecordPosOffset, pos, 12);
    }
    fv::NearRecord got[8];
    const int n = fv::collectNear(pool.data(), pool.size(), fv::kPoolStride, 0, 5, eye, 2.5f, got, 8);
    check(n == 3 && got[2].index == 2, "records within range with scale near 1 (index 3 is scaled, 4 too far)");
}

void frameTests() {
    const float r[3] = {1, 0, 0}, u[3] = {0, 1, 0}, f[3] = {0, 0, 1}, eye[3] = {0, 0, 0};
    float rows[6][4];
    rowsFor(r, u, f, eye, 0.615f, 1.470f, rows);
    fv::Camera cam;
    fv::readCamera(rows, cam);
    float q[4];
    axisAngle(0, 1, 0, 90, q);
    uint32_t qb[2];
    packQuat(q, qb);
    const float vel[3] = {200.0f, 0.0f, 0.0f};
    const fv::Frame fr = fv::buildFrame(rows, cam, true, vel, true, qb, 7, 1000);
    check(fr.magic == fv::kMagic && fr.version == 2 && fr.size == 192 && fr.frame == 7, "the frame header");
    check((fr.flags & fv::kFlagShipQuat) != 0, "the ship's rotation goes with the pose");
    check(closeTo(fr.speed, 200.0f, 1e-3f) && (fr.flags & fv::kFlagVelocity) && (fr.flags & fv::kFlagViewDirection), "speed and flags");
    check(closeTo(fr.view[0], 1.0f, 1e-3f), "in the camera's axes the travel is to the right");
    check(closeTo(fr.shipDirection[2], 1.0f, 2e-3f), "in the ship's axes the travel is straight ahead");
    check(!(fr.flags & fv::kFlagPrograde) && (fr.flags & fv::kFlagShipPose) && (fr.flags & fv::kFlagShipDirection),
          "no prograde marker for travel at 90 degrees; the ship pose is published");
    const float slow[3] = {0.05f, 0, 0};
    const fv::Frame st = fv::buildFrame(rows, cam, true, slow, false, qb, 8, 1000);
    check((st.flags & fv::kFlagVelocity) && st.speed == 0.0f && !(st.flags & fv::kFlagViewDirection), "below 0.1 m/s: stationary");
    // A direction almost in the camera's plane projects far off screen: it is clamped to the edge, not dropped (a dropped marker
    // A direction that projects outside the view gets no marker (the end of the vector is off screen), behind the camera too.
    const float flatVel[3] = {100.0f, 0.0f, 0.01f};
    const fv::Frame e = fv::buildFrame(rows, cam, true, flatVel, false, qb, 9, 1000);
    check((e.flags & fv::kFlagVelocity) && !(e.flags & fv::kFlagPrograde) && !(e.flags & fv::kFlagRetrograde),
          "a marker past the edge is hidden; one behind the camera is hidden too");
}

void directionFilterTests() {
    fv::DirectionFilter f;
    float out[3] = {0, 0, 0};
    double worstIn = 0, worstOut = 0;
    const double deg = 57.29577951308232;
    for (int i = 0; i < 40; ++i) {
        const float a = (i & 1 ? 10.0f : -10.0f) / static_cast<float>(deg);
        const float u[3] = {std::sin(a), 0, std::cos(a)};
        check(f.update(u, i * 0.016, out), "the filter answers a finite direction");
        if (i > 5) {
            worstIn = std::fmax(worstIn, 10.0);
            worstOut = std::fmax(worstOut, std::fabs(std::atan2(out[0], out[2]) * deg));
        }
    }
    check(worstOut < 0.5 * worstIn, "the filter damps alternating direction noise");
    const float turn[3] = {1, 0, 0};
    check(f.update(turn, 1.0, out) && out[0] > 0.9f, "a jump too large for one frame is taken, not smeared");
    f.reset();
    check(f.update(turn, 2.0, out) && out[0] > 0.9f, "after a reset the next direction starts the filter");
}
void pairTests() {
    // The ship turns 2 degrees a frame; each camera sample sees the pool one frame ahead (cur) half the time. The chooser must pick the
    // quaternion of the camera's own frame every time: then the camera's forward in the ship stays put.
    fv::PairChooser ch;
    uint32_t prev[2] = {0, 0}, cur[2] = {0, 0};
    double worst = 0;
    float first[3] = {0, 0, 0};
    bool haveFirst = false;
    for (int frame = 1; frame < 120; ++frame) {
        float q[4], qn[4];
        axisAngle(0, 1, 0, 2.0f * frame, q);
        axisAngle(0, 1, 0, 2.0f * (frame + 1), qn);
        uint32_t own[2], next[2];
        packQuat(q, own);
        packQuat(qn, next);
        const bool ahead = (frame % 2) == 0;          // this sample came after the next frame's pool write
        if (ahead) { std::memcpy(prev, own, 8); std::memcpy(cur, next, 8); }
        else { std::memcpy(cur, own, 8); uint32_t before[2]; float qb[4]; axisAngle(0, 1, 0, 2.0f * (frame - 1), qb); packQuat(qb, before); std::memcpy(prev, before, 8); }
        float qu[4];
        fv::unpackQuat(own, qu);
        const float fShip[3] = {0, 0, 1};
        float fWorld[3];
        fv::turn(qu, fShip, fWorld);
        const int pick = ch.choose(fWorld, cur, true, prev, true);
        const uint32_t* used = pick == 0 ? cur : prev;
        float qp[4], qc[4], f[3];
        fv::unpackQuat(used, qp);
        fv::conj(qp, qc);
        fv::turn(qc, fWorld, f);
        if (!haveFirst) { std::memcpy(first, f, sizeof(f)); haveFirst = true; }
        const double a = fv::angleDeg(first, f);
        if (a > worst) worst = a;
    }
    check(ch.picks[0] == 60 && ch.picks[1] == 59, "the chooser picks the camera's own frame's quaternion every time");
    check(worst < 1.2, "so the camera stays put in the ship's frame but for the 16-bit packing (under a degree), not 2 degrees a frame");
}
void offsetTests() {
    // A fast roll (8 degrees a frame) at 400 m/s; the camera 1.5 m from the reference part; the pool a frame ahead half the time.
    fv::OffsetChooser ch;
    const float offShip[3] = {0.3f, 1.2f, 0.8f};          // the eye from the part, in the ship's frame
    auto snap = [&](int frame, fv::Snapshot& s, float eyeOut[3]) {
        float q[4];
        axisAngle(0, 0, 1, 8.0f * frame, q);
        packQuat(q, s.quat);
        float qu[4];
        fv::unpackQuat(s.quat, qu);
        const float pos[3] = {0.0f, 0.0f, 6.7f * frame};
        std::memcpy(s.pos, pos, sizeof(pos));
        float offW[3];
        fv::turn(qu, offShip, offW);
        for (int i = 0; i < 3; ++i) eyeOut[i] = pos[i] + offW[i];
    };
    int right = 0, total = 0;
    for (int frame = 1; frame < 100; ++frame) {
        fv::Snapshot own, other;
        float eye[3], unused[3];
        snap(frame, own, eye);
        const bool ahead = frame % 2 == 0;
        snap(ahead ? frame + 1 : frame - 1, other, unused);
        const int pick = ahead ? ch.choose(eye, other, true, own, true) : ch.choose(eye, own, true, other, true);
        const bool gotOwn = ahead ? pick == 1 : pick == 0;
        right += gotOwn ? 1 : 0;
        ++total;
    }
    check(right == total, "by offset, the camera's own pool frame is picked every time through a fast roll at speed");
}
void centerTests() {
    // 300 m/s along world +z, accelerating at 40 m/s^2, pitching at 60 deg/s; the eye 2 m up and 8 m forward of the centre.
    fv::CenterFit cf;
    const float r[3] = {0.0f, 2.0f, 8.0f};
    double worstEye = 0, worstCenter = 0;
    fv::Velocity eyeV, centerV;
    for (int i = 0; i < 240; ++i) {
        const double tt = i / 60.0;
        float q[4];
        axisAngle(1, 0, 0, static_cast<float>(60.0 * tt), q);
        uint32_t qb[2];
        packQuat(q, qb);
        float qu[4];
        fv::unpackQuat(qb, qu);
        float w[3];
        fv::turn(qu, r, w);
        const double cz = 300.0 * tt + 20.0 * tt * tt;
        const float eye[3] = {w[0], w[1], static_cast<float>(cz + w[2])};
        cf.add(tt, eye, qb);
        cf.fit();
        float cpos[3];
        cf.center(eye, qb, cpos);
        eyeV.add(eye, tt);
        centerV.add(cpos, tt);
        float ve[3], vc[3];
        if (i > 90 && eyeV.get(ve, nullptr, 0.12) && centerV.get(vc, nullptr, 0.12)) {
            const float ze[3] = {0, 0, 1};
            const float ne = std::sqrt(fv::dot3(ve, ve)), nc = std::sqrt(fv::dot3(vc, vc));
            const float de[3] = {ve[0] / ne, ve[1] / ne, ve[2] / ne}, dc[3] = {vc[0] / nc, vc[1] / nc, vc[2] / nc};
            const double ae = fv::angleDeg(de, ze), ac = fv::angleDeg(dc, ze);
            if (ae > worstEye) worstEye = ae;
            if (ac > worstCenter) worstCenter = ac;
        }
    }
    check(cf.haveR && closeTo(static_cast<float>(cf.r[1]), 2.0f, 0.2f) && closeTo(static_cast<float>(cf.r[2]), 8.0f, 0.3f),
          "the fit finds where the eye sits from the ship's turning centre");
    check(worstEye > 1.0, "the eye's own velocity is tilted by the pitch (the arc)");
    check(worstCenter < 0.3, "the centre's velocity is not");
}

void faOffTests() {
    // FA-off: constant velocity in world (+z), the ship pitching and yawing while the eye sits 3 m off the turning centre.
    // The eye's velocity then swings with the ship; the centre's must stay pointed along +z whatever the camera does.
    fv::CenterFit cf;
    const float r[3] = {1.0f, 2.0f, 3.0f};
    fv::Velocity eyeV, centreV;
    double worstEye = 0, worstCentre = 0;
    for (int i = 0; i < 300; ++i) {
        const double tt = i / 60.0;
        float q[4], yaw[4], both[4];
        axisAngle(1, 0, 0, static_cast<float>(90.0 * tt), q);
        axisAngle(0, 1, 0, static_cast<float>(70.0 * tt), yaw);
        // Pitch then yaw: a rotation about a changing axis, so the fit is conditioned in all three components.
        qmul(yaw, q, both);
        uint32_t qb[2];
        packQuat(both, qb);
        float qu[4], w[3];
        fv::unpackQuat(qb, qu);
        fv::turn(qu, r, w);
        const float eye[3] = {w[0], w[1], 400.0f * static_cast<float>(tt) + w[2]};
        cf.add(tt, eye, qb);
        cf.fit();
        float cpos[3];
        cf.center(eye, qb, cpos);
        eyeV.add(eye, tt);
        centreV.add(cpos, tt);
        float ve[3], vc[3];
        if (i > 100 && eyeV.get(ve, nullptr, 0.12) && centreV.get(vc, nullptr, 0.12)) {
            const float z[3] = {0, 0, 1};
            const float ne = std::sqrt(fv::dot3(ve, ve)), nc = std::sqrt(fv::dot3(vc, vc));   // angleDeg takes unit vectors
            for (int k = 0; k < 3; ++k) { ve[k] /= ne; vc[k] /= nc; }
            const double ae = fv::angleDeg(ve, z), ac = fv::angleDeg(vc, z);
            worstEye = std::fmax(worstEye, ae);
            worstCentre = std::fmax(worstCentre, ac);
        }
    }
    check(cf.haveR && std::fabs(cf.r[0] - 1.0) < 0.5 && std::fabs(cf.r[1] - 2.0) < 0.5 && std::fabs(cf.r[2] - 3.0) < 0.5,
          "the fit recovers the eye's offset in FA-off");
    check(worstEye > 0.5, "the eye's velocity swings with the ship in FA-off");
    check(worstCentre < 0.2, "the centre's velocity stays fixed in world as the ship turns");
}

void fovTests() {
    check(closeTo(fv::fyFromFovDeg(67.0), 1.5108f, 0.001f), "Elite's 67 degree FOV is a vertical scale of 1.511");
    check(fv::fyFromFovDeg(0.0) == 0.0f, "no FOV, no scale");
    // Rows 270..283: row 270 y the draw's vertical scale, rows 274/275 the eye, 276..278 right, up, forward.
    float v[fv::kViewRows][4] = {};
    v[0][1] = 0.99078f;                                   // a reflection pass's 90 degree view
    for (int r = 4; r <= 5; ++r) { v[r][0] = 10.0f; v[r][1] = 20.0f; v[r][2] = 30.0f; }
    v[6][0] = 1.0f; v[7][1] = 1.0f; v[8][2] = 1.0f;
    fv::Camera c;
    check(fv::readCameraView(v, 2.389f, c, fv::fyFromFovDeg(67.0)), "the rows read with a known FOV");
    check(closeTo(c.fy, 1.5108f, 0.001f) && closeTo(c.fx, 1.5108f / 2.389f, 0.001f), "the known FOV, not the draw's own scale, places the markers");
    check(closeTo(c.sampleFy, 0.99078f, 1e-5f), "the draw's own scale is kept for the caller to judge");
    check(std::fabs(c.sampleFy / fv::fyFromFovDeg(67.0) - 1.0f) > 0.05f, "a 90 degree view is told apart from a 67 degree cockpit");
}

void clipRowsTests() {
    // Build 337337: the clip matrix at rows 269..272, the eye at 274. A cockpit camera turned 40 degrees about y, 67 degree vertical
    // FOV, 3440x1440, rebuilt as the game lays it out and read back: orientation and projection both come out of the rows.
    fv::Camera want{};
    float q[4];
    axisAngle(0, 1, 0, 40.0f, q);
    const float ex[3] = {1, 0, 0}, ey[3] = {0, 1, 0}, ez[3] = {0, 0, 1};
    fv::turn(q, ex, want.right);
    fv::turn(q, ey, want.up);
    fv::turn(q, ez, want.forward);
    want.fy = fv::fyFromFovDeg(67.0);
    want.fx = want.fy / (3440.0f / 1440.0f);
    want.eye[0] = 100.0f; want.eye[1] = -20.0f; want.eye[2] = 5000.0f;
    float rows[6][4];
    fv::rowsFromCamera(want, rows);
    rows[3][2] = 0.025f;                                   // the near term of a reversed-depth projection
    fv::Camera got;
    check(fv::readCamera(rows, got), "the 337337 clip rows read as a camera");
    check(fv::angleDeg(got.forward, want.forward) < 0.1 && fv::angleDeg(got.up, want.up) < 0.1, "their orientation is the camera's");
    check(closeTo(got.fy, want.fy, 1e-4f) && closeTo(got.aspect(), 3440.0f / 1440.0f, 1e-3f), "their projection is the game's FOV and the window's shape");
    // A square 90 degree reflection view from the same eye has the wrong shape for the window.
    fv::Camera face = want;
    face.fx = face.fy = 1.0f;
    fv::rowsFromCamera(face, rows);
    rows[3][2] = 0.025f;
    check(fv::readCamera(rows, got) && std::fabs(got.aspect() / (3440.0f / 1440.0f) - 1.0f) > 0.03f, "a square reflection view is told apart by its shape");
}

void mixedRotationTests() {
    // ED-UP 0.24.3 RC1 (log 2026-12-12): the DLL fed the centre fit the pool's quaternion on frames where a pool group was picked and
    // the camera's otherwise, and the picked group was another object (17-19 m away, the camera 39 deg off its place). This replays
    // that: the camera turns with the ship and the ship flies +z at 300 m/s; once the offset has been learned (as it had, 15 m, in
    // that log) a foreign rotation is offered for 10 frames in every 40. Fed only the camera's rotation the centre's direction holds;
    // fed the mix it swings far off.
    const float r[3] = {12.0f, 9.0f, -0.7f};
    float foreign[4];
    axisAngle(0.3f, 1.0f, 0.2f, 39.0f, foreign);
    for (int mixed = 0; mixed < 2; ++mixed) {
        fv::CenterFit cf;
        fv::Velocity cv;
        double worst = 0;
        for (int i = 0; i < 400; ++i) {
            const double tt = i / 60.0;
            float q[4], yaw[4], cam[4];
            axisAngle(1, 0, 0, static_cast<float>(40.0 * tt), q);
            axisAngle(0, 1, 0, static_cast<float>(25.0 * tt), yaw);
            qmul(yaw, q, cam);
            uint32_t camB[2], forB[2];
            packQuat(cam, camB);
            packQuat(foreign, forB);
            float qu[4], w[3];
            fv::unpackQuat(camB, qu);
            fv::turn(qu, r, w);
            const float eye[3] = {w[0], w[1], 300.0f * static_cast<float>(tt) + w[2]};
            const uint32_t* fed = (mixed && i >= 150 && (i % 40) >= 30) ? forB : camB;
            cf.add(tt, eye, fed);
            cf.fit();
            float cpos[3];
            cf.center(eye, fed, cpos);
            cv.add(cpos, tt);
            float v[3];
            if (i > 120 && cv.slope(v, 0.15)) {
                const float z[3] = {0, 0, 1};
                const float nv = std::sqrt(fv::dot3(v, v));
                for (int k = 0; k < 3; ++k) v[k] /= nv;
                worst = std::fmax(worst, fv::angleDeg(v, z));
            }
        }
        if (mixed) check(worst > 10.0, "a rotation that switches source frame by frame swings the centre's direction (the RC1 bug)");
        else check(worst < 1.0, "the camera's rotation alone keeps the centre's direction along the travel");
    }
}
void followTests() {
    // Prediction: 4 degrees a step about x, carried 2.5 steps on.
    float a[4], b[4], want[4], got[4];
    axisAngle(1, 0, 0, 40, a);
    axisAngle(1, 0, 0, 44, b);
    axisAngle(1, 0, 0, 54, want);
    fv::predictQuat(a, b, 2.5, got);
    check(fv::quatAngleDegF(got, want) < 0.05, "the rotation is carried on at its last rate");
    // After a reshuffle: the ship's group (2 members, 3 degrees from the expectation) beats a bigger group 150 degrees out.
    uint32_t ship[2], other[2];
    float q[4];
    axisAngle(1, 0, 0, 57, q); packQuat(q, ship);
    axisAngle(0, 1, 0, 150, q); packQuat(q, other);
    fv::NearRecord recs[] = {{1, 0.0f, {other[0], other[1]}, {0, 0, 0}}, {2, 0.1f, {other[0], other[1]}, {0, 0, 0}},
                             {3, 0.2f, {other[0], other[1]}, {0, 0, 0}}, {4, 6.0f, {ship[0], ship[1]}, {0, 0, 0}},
                             {5, 7.0f, {ship[0], ship[1]}, {0, 0, 0}}};
    const fv::ShipPick p = fv::pickShipNear(recs, 5, want, true, 15.0);
    check(p.found && p.quat[0] == ship[0] && p.members == 2, "the group nearest the expected rotation is taken, not the largest");
    check(!fv::pickShipNear(recs, 3, want, true, 15.0).found, "and none when no group is near the expectation");
}
void cameraPickTests() {
    // The ship turned 40 degrees about y, the camera swung 12 degrees in it (a hard roll's real swing); a weapon group points 50
    // degrees off. The ship's group is the largest: it must win, swing and all, and the weapon must never be taken.
    float qs[4], qg[4], qsw[4];
    axisAngle(0, 1, 0, 40, qs);
    axisAngle(0.3f, 1, 0, 90, qg);
    uint32_t ship[2], gimbal[2];
    packQuat(qs, ship);
    packQuat(qg, gimbal);
    float qsu[4];
    fv::unpackQuat(ship, qsu);
    axisAngle(0, 0, 1, 12, qsw);                       // the camera's swing in the ship's frame
    const float z[3] = {0, 0, 1}, y[3] = {0, 1, 0};
    float zs[3], ys[3], fW[3], uW[3];
    fv::turn(qsw, z, zs);
    fv::turn(qsw, y, ys);
    fv::turn(qsu, zs, fW);
    fv::turn(qsu, ys, uW);
    fv::CameraInShip cis;                               // the usual place: +z, +y
    fv::NearRecord recs[] = {{1, 9.0f, {gimbal[0], gimbal[1]}, {0, 0, 0}}, {2, 9.5f, {gimbal[0], gimbal[1]}, {0, 0, 0}},
                             {3, 2.0f, {ship[0], ship[1]}, {0, 0, 0}}, {4, 3.0f, {ship[0], ship[1]}, {0, 0, 0}},
                             {5, 4.0f, {ship[0], ship[1]}, {0, 0, 0}}};
    double sw = 0;
    const fv::ShipPick p = fv::pickShipByCamera(recs, 5, cis, fW, uW, 30.0, &sw);
    check(p.found && p.quat[0] == ship[0] && p.members == 3, "the largest group within the swing limit is the ship");
    check(closeTo(static_cast<float>(sw), 12.0f, 0.5f), "and its swing is the camera's real 12 degrees");
    check(!fv::pickShipByCamera(recs, 2, cis, fW, uW, 30.0).found, "a group pointing 50+ degrees off is never the ship");
    check(cis.have, "the camera's place starts known");
    check(!cis.learnIfClose(ship, fW, uW, 3.0), "a 12-degree swing teaches nothing");
    fv::CameraInShip unknown;
    unknown.have = false;
    check(!fv::pickShipByCamera(recs, 5, unknown, fW, uW, 30.0).found, "unknown place: groups under six parts are not taken");
    // The ship's rotation from the camera and a held swing: exactly the ship's when the swing is the camera's real one.
    float fS[3], uS[3], qr[4];
    fv::CameraInShip::axesIn(ship, fW, uW, fS, uS);
    fv::shipFromCamera(fW, uW, fS, uS, qr);
    check(fv::quatAngleDegF(qr, qsu) < 0.05, "the ship's rotation comes back from the camera and its swing");
    float qo[4], fW2[3], uW2[3];
    axisAngle(1, 0.2f, 0.5f, 170, qo);                  // a big turn of the whole ship with the camera in it
    float qn[4];
    fv::qmul(qo, qsu, qn);
    fv::turn(qo, fW, fW2);
    fv::turn(qo, uW, uW2);
    fv::shipFromCamera(fW2, uW2, fS, uS, qr);
    check(fv::quatAngleDegF(qr, qn) < 0.05, "and follows the camera through a 170-degree turn");
    // Choosing at the camera's time: with a recent swing the group that keeps it wins even when another is larger.
    fv::Group groups[8];
    const int ng = fv::groupsOf(recs, 5, groups, 8);
    check(ng == 2, "two groups of two parts or more");
    double dev = 0;
    const int byStep = fv::chooseGroup(groups, ng, cis, fW, uW, fS, uS, 3.0, 30.0, &dev);
    check(byStep >= 0 && groups[byStep].quat[0] == ship[0] && dev < 0.1, "the group that keeps the recent swing is the ship");
    float fS2[3], uS2[3];
    float qoff[4];
    axisAngle(1, 0, 0, 6, qoff);                       // a swing 6 degrees from every group's
    fv::turn(qoff, fS, fS2);
    fv::turn(qoff, uS, uS2);
    check(fv::chooseGroup(groups, ng, cis, fW, uW, fS2, uS2, 3.0, 30.0) < 0, "none when every group jumps the swing 3+ degrees");
    fv::Group far[2] = {{{gimbal[0], gimbal[1]}, 9, 26.0f}, {{ship[0], ship[1]}, 4, 3.0f}};
    fv::CameraInShip wide;
    const int bySize = fv::chooseGroup(far, 2, wide, fW, uW, nullptr, nullptr, 3.0, 180.0);
    check(bySize == 1, "without a recent swing a nearby group beats a larger one 26 m off");
    char text[256];
    fv::describeGroups(recs, 5, cis, fW, uW, nullptr, text, sizeof(text));
    check(std::string(text).find("[m=3") == 0, "the log lists the largest group first");
}

float speedOf(const float v[3]) { return std::sqrt(fv::dot3(v, v)); }

// The camera is read several times a frame. In a boost or a hard brake the repeats are not byte-identical (the eye jitters),
// so each one is kept, and the real movement lands in one step of the group. That step can also exceed kMaxStepSpeed and be
// dropped. The median of the steps is then ~0 and the overlay hides; the position slope is the speed the ship actually has.
void dropoutTests() {
    const double dt = 1.0 / 90.0;
    fv::Velocity vel;
    float worstPublished = 1.0e9f, worstMedian = 0.0f;
    int seen = 0;
    double pos = 0.0, shown = 0.0;
    for (int i = 0; i < 250; ++i) {
        const double t = i * dt;
        const double spd = t < 1.0 ? 300.0 : (t < 1.4 ? 300.0 + 500.0 * ((t - 1.0) / 0.4) : 800.0);
        pos += spd * dt;
        // The eye moves on every third read. The reads in between repeat it, a couple of centimetres off, which is what a
        // boost does to samples that used to be byte-identical and were therefore dropped.
        if (i % 3 == 0) shown = pos;
        const float eye[3] = {i % 3 ? 0.02f : 0.0f, i % 3 == 2 ? -0.01f : 0.0f, static_cast<float>(shown)};
        vel.add(eye, t);
        if (t < 1.15 || spd < 400.0) continue;
        float published[3], median[3];
        const bool haveP = fv::readVelocity(vel, published);
        const bool haveM = vel.get(median);
        check(haveP && haveM, "both estimators answer during a boost with repeated eye samples");
        if (!haveP || !haveM) return;
        const float ps = speedOf(published), ms = speedOf(median);
        if (ps < worstPublished) worstPublished = ps;
        if (ms > worstMedian) worstMedian = ms;
        ++seen;
    }
    check(seen > 50, "the boost was sampled");
    check(worstMedian < 15.0f, "the step median collapses toward 0 while boosting (the old speed, which the deadzone hides)");
    check(worstPublished > 200.0f, "the published speed stays on the boost, well above the deadzone");

    // Same pattern while slowing hard from 600 m/s: still fast, so the indicator must stay up.
    fv::Velocity brake;
    pos = 0.0;
    shown = 0.0;
    float slowest = 1.0e9f;
    for (int i = 0; i < 200; ++i) {
        const double t = i * dt;
        const double spd = t < 1.0 ? 600.0 : std::max(80.0, 600.0 - 700.0 * (t - 1.0));
        pos += spd * dt;
        if (i % 3 == 0) shown = pos;
        const float eye[3] = {i % 3 ? 0.015f : 0.0f, 0.0f, static_cast<float>(shown)};
        brake.add(eye, t);
        if (t < 1.1 || spd < 200.0) continue;
        float published[3];
        check(fv::readVelocity(brake, published), "a hard brake still has a velocity");
        slowest = std::min(slowest, speedOf(published));
    }
    check(slowest > 120.0f, "slowing hard does not publish a near-stop while the ship is still fast");

    // Two eyes a fixed distance apart, ship not moving: the steps alternate by hundreds of m/s. The slope is ~0.
    fv::Velocity hover;
    const float hop = static_cast<float>(783.0 * dt);
    float hoverPub = 0.0f, hoverMed = 0.0f;
    bool hoverOk = true;
    for (int i = 0; i < 90; ++i) {
        const float eye[3] = {(i % 2) ? hop : 0.0f, 0.0f, 0.0f};
        hover.add(eye, i * dt);
        float published[3], median[3];
        if (i > 40 && fv::readVelocity(hover, published) && hover.get(median)) {
            hoverPub = std::max(hoverPub, speedOf(published));
            hoverMed = std::max(hoverMed, speedOf(median));
        } else if (i > 40) {
            hoverOk = false;
        }
    }
    check(hoverOk, "a hover has both estimates");
    check(hoverPub < 5.0f, "alternating eyes while hovering publish ~0, so the indicator stays hidden");
    check(hoverMed > 100.0f, "the step median of that hover reaches the false hundreds of m/s the slope replaces");

    // A real stop, sample by sample, must be believed. One impossible frame in the middle must not be.
    fv::VelocityHold hold;
    float out[3];
    double t = 0.0;
    for (int i = 0; i < 30; ++i) {
        const float v[3] = {400.0f, 0.0f, 0.0f};
        t += dt;
        check(hold.apply(v, true, t, out) && closeTo(speedOf(out), 400.0f, 1.0f), "cruise is published as cruise");
    }
    const float glitch[3] = {0.0f, 0.0f, 0.0f};
    t += dt;
    check(hold.apply(glitch, true, t, out) && speedOf(out) > 300.0f, "one frame of speed 0 while fast does not blank the indicator");
    const float back[3] = {400.0f, 0.0f, 0.0f};
    t += dt;
    check(hold.apply(back, true, t, out) && closeTo(speedOf(out), 400.0f, 1.0f), "the next real frame is taken");
    for (int i = 0; i < 90; ++i) {
        const float spd = std::max(0.0f, 400.0f - 400.0f * (i / 60.0f));
        const float v[3] = {spd, 0.0f, 0.0f};
        t += 1.0 / 60.0;
        hold.apply(v, true, t, out);
    }
    check(speedOf(out) < 5.0f, "a real stop, slowing every frame, is published and the deadzone can hide it");
    // The fit says stopped but the eye is still doing 400 m/s: keep the last velocity the whole time.
    fv::VelocityHold movingEye;
    t = 0.0;
    for (int i = 0; i < 10; ++i) {
        const float v[3] = {400.0f, 0.0f, 0.0f};
        t += 0.016;
        movingEye.apply(v, true, t, out, 400.0f);
    }
    for (int i = 0; i < 40; ++i) {                 // 0.64 s of a false zero, longer than the old give-up
        t += 0.016;
        const float stopped[3] = {0.0f, 0.0f, 0.0f};
        check(movingEye.apply(stopped, true, t, out, 400.0f) && speedOf(out) > 300.0f,
              "a zero fit while the eye is still moving does not blank the indicator");
    }
    for (int i = 0; i < 10; ++i) {                 // the eye really has stopped
        t += 0.016;
        const float stopped[3] = {0.0f, 0.0f, 0.0f};
        movingEye.apply(stopped, true, t, out, 0.0f);
    }
    check(speedOf(out) < 5.0f, "once the eye stops too, the stop is published");

    // Direction still follows a turn: the long window is mostly the old way, the published vector is the new way.
    fv::Velocity turn;
    for (int i = 0; i <= 60; ++i) {
        const float eye[3] = {i <= 50 ? 3.0f * i : 150.0f, 0.0f, i <= 50 ? 0.0f : 3.0f * (i - 50)};
        turn.add(eye, i / 60.0);
    }
    float turned[3];
    check(fv::readVelocity(turn, turned) && turned[2] > 100.0f && std::fabs(turned[0]) < 40.0f,
          "after a turn the published direction is the new one and the speed is still a flight speed");
}

void gateTests() {
    check(fv::cameraMotionAdd(5.0f) == 5.0f, "a real step counts toward which camera is the ship's");
    check(fv::cameraMotionAdd(5000.0f) == 0.0f && fv::cameraMotionAdd(0.001f) == 0.0f,
          "a teleport and sub-centimetre noise do not, so a jumping view cannot outscore the ship");

    // 1700 m/s, the eye speed in the bad windows of the 2026-12-13 flight. The old 1500 m/s gate rejected every sample and
    // then stayed silent for a second. Every sample here is the same camera and must be kept.
    fv::EyeTrack fast;
    int rejected = 0, accepted = 0;
    for (int i = 0; i < 200; ++i) {
        const float eye[3] = {0.0f, 0.0f, 1700.0f * static_cast<float>(i) / 120.0f};
        const fv::EyeTrack::Result r = fast.propose(eye, i / 120.0);
        if (r == fv::EyeTrack::Reject) ++rejected;
        else { fast.commit(); ++accepted; }
    }
    check(rejected == 0 && accepted == 200, "a boost faster than 1500 m/s is still the ship's camera on every frame");

    // One outlier, then the ship again: the outlier is ignored and does not move the eye we trust.
    fv::EyeTrack ship;
    for (int i = 0; i < 10; ++i) {
        const float eye[3] = {0.0f, 0.0f, 8.0f * static_cast<float>(i)};
        check(ship.propose(eye, i * 0.016) == fv::EyeTrack::Accept, "steady flight is accepted");
        ship.commit();
    }
    const float outlier[3] = {0.0f, 0.0f, 200.0f};
    check(ship.propose(outlier, 10 * 0.016) == fv::EyeTrack::Reject, "one far sample is not a new camera");
    const float back[3] = {0.0f, 0.0f, 8.0f * 11};
    check(ship.propose(back, 11 * 0.016) == fv::EyeTrack::Accept, "the ship, still on its line, is accepted again");
    ship.commit();
    check(std::fabs(ship.last[2] - 88.0f) < 0.1f, "the outlier never became the eye we follow");

    // Latched onto a bad eye: the real camera is 80 m away and moves smoothly. Take it on the third sample, not after a second.
    fv::EyeTrack latched;
    const float bad[3] = {0.0f, 0.0f, 0.0f};
    check(latched.propose(bad, 0.0) == fv::EyeTrack::Accept, "the first eye is accepted");
    latched.commit();
    int switches = 0;
    for (int i = 1; i <= 5; ++i) {
        const float eye[3] = {80.0f, 0.0f, 6.0f * static_cast<float>(i)};
        const fv::EyeTrack::Result r = latched.propose(eye, i * 0.016);
        if (r == fv::EyeTrack::Reanchor) { latched.commit(); ++switches; check(i == 5, "the real camera is taken on its fifth sample"); }
        else if (i < 5) check(r == fv::EyeTrack::Reject, "the first four samples of a new camera are not taken yet");
        else { check(r == fv::EyeTrack::Accept, "once switched, the new camera is followed"); latched.commit(); }
    }
    check(switches == 1 && std::fabs(latched.last[0] - 80.0f) < 0.1f, "after the switch we follow the new camera");

    // The camera we trust is doing 400 m/s. A stationary eye 80 m away must not be taken: that published speed 0
    // and the deadzone hid the indicator (flight 2026-12-13).
    fv::EyeTrack moving;
    for (int i = 0; i < 8; ++i) {
        const float eye[3] = {0.0f, 0.0f, 6.4f * static_cast<float>(i)};   // 400 m/s at 16 ms
        check(moving.propose(eye, i * 0.016) == fv::EyeTrack::Accept, "cruise is the camera we trust");
        moving.commit();
    }
    int stolen = 0;
    for (int i = 0; i < 6; ++i) {
        const float parked[3] = {80.0f, 0.0f, 6.4f * 7.0f};
        const fv::EyeTrack::Result r = moving.propose(parked, (8 + i) * 0.016);
        if (r == fv::EyeTrack::Reanchor) ++stolen;
        check(r == fv::EyeTrack::Reject, "a stationary view is not a new camera while the ship is moving");
    }
    check(stolen == 0 && std::fabs(moving.last[2] - 6.4f * 7.0f) < 0.1f, "the moving eye is still the one we follow");

    // The world's origin moves to the ship at 400 m/s: the same flight, taken on the third new eye though each comes six times a frame.
    fv::EyeTrack sail;
    fv::Velocity path;
    fv::TravelViews views;
    const float speed[3] = {0.0f, 0.0f, 400.0f};
    int shiftedAt = -1, viewsLost = 0;
    float worstV = 0;
    for (int f = 0; f < 60; ++f) for (int k = 0; k < 6; ++k) {
        const double now = 1.0 + f / 120.0 + k / 720.0;
        const float eye[3] = {f < 30 ? 4000.0f : 10.0f, 0.0f, 400.0f * f / 120.0f + (f < 30 ? 3000.0f : -90.0f)};
        if (sail.have && fv::distance(eye, sail.last) == 0.0f) continue;   // a frame's repeats, skipped by the publisher too
        const fv::EyeTrack::Result r = sail.propose(eye, now, f > 5 ? speed : nullptr);
        check(r != fv::EyeTrack::Reanchor, "an origin shift is not another camera");
        if (r == fv::EyeTrack::Reject) continue;
        if (r == fv::EyeTrack::Shift) { shiftedAt = f; path.shift(sail.shiftBy); views.shift(sail.shiftBy); }
        sail.commit();
        if (!views.keep(eye, now)) ++viewsLost;
        path.add(eye, now);
        float v[3];
        if (f > 5 && fv::readVelocity(path, v)) worstV = std::max(worstV, fv::distance(v, speed));
        else if (f > 5) worstV = 1e9f;
    }
    check(shiftedAt == 32 && sail.shifts == 1, "an origin shift is recognised on the third new eye");
    check(worstV < 15.0f, "the velocity goes on through an origin shift");
    check(viewsLost == 0, "the ship's view keeps its travel through an origin shift");

    // A late frame at speed: 60 ms at 400 m/s is 24 m. And a parked view close by is still never the ship's.
    fv::TravelViews late;
    double at = 1.0;
    int refused = 0, parkedKept = 0;
    for (int f = 0; f < 200; ++f) {
        at += f % 40 == 39 ? 0.06 : 1.0 / 120;
        const float eye[3] = {0.0f, 0.0f, static_cast<float>(400.0 * at)}, parkedEye[3] = {30.0f, 0.0f, 500.0f};
        if (!late.keep(eye, at)) ++refused;
        if (f > 5 && late.keep(parkedEye, at + 0.001)) ++parkedKept;
    }
    check(refused == 0, "a late frame does not make the ship's camera another view");
    check(parkedKept == 0, "a parked view beside the ship's is refused");

    fv::OrientLock turning;
    const float ahead[3] = {0, 0, 1}, up[3] = {0, 1, 0};
    check(turning.accept(ahead, up, 0.0), "the first orientation is the lock");
    for (int i = 1; i <= 30; ++i) {
        const float a = 3.0f * static_cast<float>(i) * 0.0174533f;   // 3 degrees a frame, ~190 deg/s
        const float f[3] = {std::sin(a), 0.0f, std::cos(a)};
        check(turning.accept(f, up, i * 0.016), "a fast but continuous turn is not refused");
    }
    fv::OrientLock orient;
    check(orient.accept(ahead, up, 0.0), "a second lock starts ahead");
    const float flipped[3] = {0, 0, -1};   // 180 degrees off, and it stays: the old lock took ~0.5 s to allow that
    check(!orient.accept(flipped, up, 0.016) && !orient.accept(flipped, up, 0.032), "one or two frames of a reversed view are refused");
    check(orient.accept(flipped, up, 0.048), "a view that stays is taken on its third frame, not half a second later");
    const float backAhead[3] = {0, 0, 1};
    check(!orient.accept(backAhead, up, 0.064) && !orient.accept(backAhead, up, 0.080) && !orient.accept(backAhead, up, 0.096),
          "flipping straight back is refused until the view has actually settled");

    // 500 deg/s continuous turn is accepted without triggering the switch lockout.
    fv::OrientLock fastTurn;
    check(fastTurn.accept(ahead, up, 0.0), "fast turn starts ahead");
    for (int i = 1; i <= 20; ++i) {
        const float a = (500.0f * static_cast<float>(i) * 0.016f) * 0.0174533f;
        const float f[3] = {std::sin(a), 0.0f, std::cos(a)};
        check(fastTurn.accept(f, up, i * 0.016), "500 deg/s continuous turn is accepted");
    }
    // Smooth continuation across a hitch skips the 0.3 s switch lockout.
    fv::OrientLock cont;
    const float f0[3] = {0.0f, 0.0f, 1.0f};
    const float a1 = 10.0f * 0.0174533f;
    const float f1[3] = {std::sin(a1), 0.0f, std::cos(a1)};
    check(cont.accept(f0, up, 0.0), "cont starts");
    check(cont.accept(f1, up, 0.05), "cont moves at 200 deg/s");
    const float a2 = 40.0f * 0.0174533f;  // 0.15 s later at same 200 deg/s -> +30 deg
    const float f2[3] = {std::sin(a2), 0.0f, std::cos(a2)};
    check(cont.accept(f2, up, 0.20), "smooth angular continuation across a brief hitch is accepted");
}

void spinDropoutTests() {
    // Ship flying at 20 m/s along +Z while spinning at 150 deg/s about Y with a 10 m cockpit offset along +Z.
    fv::CenterFit cf;
    fv::Velocity velCorrected, velRaw;
    const double dt = 1.0 / 60.0;
    const float rBody[3] = {0.0f, 0.0f, 10.0f};
    float minCorrectedSpeed = 1e9f, minRawShortSpeed = 1e9f;
    for (int i = 0; i < 360; ++i) {
        const double t = i * dt;
        const float angDeg = static_cast<float>(150.0 * t);
        float q[4];
        axisAngle(0, 1, 0, angDeg, q);
        uint32_t qb[2];
        packQuat(q, qb);
        float qu[4], rWorld[3];
        fv::unpackQuat(qb, qu);
        fv::turn(qu, rBody, rWorld);
        const float eye[3] = {rWorld[0], rWorld[1], static_cast<float>(20.0 * t) + rWorld[2]};
        cf.add(t, eye, qb);
        if (i % 20 == 19) cf.fit();
        float cpos[3];
        cf.center(eye, qb, cpos);
        velCorrected.add(cpos, t);
        velRaw.add(eye, t);
        if (i >= 180) {
            float v[3];
            if (fv::readVelocity(velCorrected, v, 150.0f)) {
                minCorrectedSpeed = std::min(minCorrectedSpeed, speedOf(v));
            }
            if (fv::readVelocity(velRaw, v, 150.0f)) {
                minRawShortSpeed = std::min(minRawShortSpeed, speedOf(v));
            }
        }
    }
    check(cf.trustworthy() && cf.locked, "CenterFit converges and locks on a 10 m cockpit offset at 150 deg/s");
    check(std::fabs(cf.r[2] - 10.0) < 0.6 && std::fabs(cf.r[0]) < 0.6, "CenterFit recovers the 10 m cockpit offset");
    check(minCorrectedSpeed > 17.0f && minCorrectedSpeed < 23.0f, "corrected spin speed stays ~20 m/s instead of collapsing");
    check(minRawShortSpeed > 5.0f, "short window under 150 deg/s spin stays near physical |v - w*r| floor (~6.2 m/s)");

    // CenterFit rejects |r| > 15 m and high linear acceleration (> 60 m/s^2), falling back to raw eye when untrustworthy.
    fv::CenterFit badR;
    const float hugeR[3] = {0.0f, 0.0f, 22.0f};
    for (int i = 0; i < 40; ++i) {
        const double t = i * dt;
        float q[4]; axisAngle(0, 1, 0, static_cast<float>(90.0 * t), q);
        uint32_t qb[2]; packQuat(q, qb);
        float qu[4], rw[3]; fv::unpackQuat(qb, qu); fv::turn(qu, hugeR, rw);
        badR.add(t, rw, qb);
    }
    check(!badR.fit() && badR.rejectedR > 0 && !badR.trustworthy(), "CenterFit rejects offsets beyond 15 m");
    const float sampleEye[3] = {1.0f, 2.0f, 3.0f};
    float outEye[3]; uint32_t idQ[2]; float qId[4] = {0, 0, 0, 1}; packQuat(qId, idQ);
    badR.center(sampleEye, idQ, outEye);
    check(outEye[0] == 1.0f && outEye[1] == 2.0f && outEye[2] == 3.0f, "untrustworthy CenterFit falls back to raw eye");

    fv::CenterFit highAccel;
    for (int i = 0; i < 40; ++i) {
        const double t = i * dt;
        float q[4]; axisAngle(0, 1, 0, static_cast<float>(90.0 * t), q);
        uint32_t qb[2]; packQuat(q, qb);
        float qu[4], rw[3]; fv::unpackQuat(qb, qu); fv::turn(qu, rBody, rw);
        const float eye[3] = {rw[0], rw[1], static_cast<float>(0.5 * 120.0 * t * t) + rw[2]};
        highAccel.add(t, eye, qb);
    }
    check(!highAccel.fit() && highAccel.rejectedAccel > 0, "CenterFit rejects fits under high linear acceleration");

    // VelocityHold lowered floor: 20 m/s is protected from a sudden collapse to 0 when the eye is still moving.
    fv::VelocityHold hold20;
    float out[3];
    const float v20[3] = {0.0f, 0.0f, 20.0f};
    const float v0[3] = {0.0f, 0.0f, 0.0f};
    hold20.apply(v20, true, 1.0, out, 20.0f);
    hold20.apply(v0, true, 1.05, out, 20.0f);
    check(speedOf(out) > 15.0f, "VelocityHold protects 20 m/s motion from a sudden 0-speed glitch");
}
}  // namespace




void centreOffsetTests() {
    // Small refinements are always kept.
    check(fv::centreOffsetJumpAllowed(0.0f, 0.4), "a small centre-offset change is kept while stopped");
    check(fv::centreOffsetJumpAllowed(2.0f, 0.75), "a change of 0.75 m is not treated as a jump");
    // 22:40:07 PT: eye fixed, offset fell from about 5 m to 0.
    check(!fv::centreOffsetJumpAllowed(0.0f, 5.0), "a 5 m offset change is refused while the eye is stopped");
    // 22:40:32 PT: eye creeping at a few m/s, offset jumped to 11 m.
    check(!fv::centreOffsetJumpAllowed(5.0f, 11.1), "an 11 m offset jump is refused while the eye creeps");
    check(!fv::centreOffsetJumpAllowed(14.9f, 3.0), "a large offset change is refused just under 15 m/s");
    // Moving fast enough that the fit is about the ship's travel, not head-look.
    check(fv::centreOffsetJumpAllowed(15.0f, 3.0), "a large offset change is allowed at 15 m/s");
    check(fv::centreOffsetJumpAllowed(400.0f, 8.0), "a large offset change is allowed in fast flight");
}

void dualCameraTests() {
    // 0.2.1-test: a second copy of the camera. Live 2026-12-31 the copy arrived about once a frame beside the ship's camera.
    // Model: 120 fps, ship at 430 m/s along +z. The copy is a fixed 40 m to the side, moving with the ship.
    const float v = 430.0f;
    const double dt = 1.0 / 120.0;
    auto shipAt = [&](double t, float out[3]) { out[0] = 0.0f; out[1] = 0.0f; out[2] = v * static_cast<float>(t); };
    auto copyAt = [&](double t, float out[3]) { out[0] = 40.0f; out[1] = 0.0f; out[2] = v * static_cast<float>(t); };

    // 1. Alternating ship / copy after the lock was lost for 0.5 s. The ship's camera must be re-acquired within a few frames.
    {
        fv::EyeTrack tr;
        const float vel[3] = {0.0f, 0.0f, v};
        double t = 0.0;
        for (int i = 0; i < 60; ++i, t += dt) { float e[3]; shipAt(t, e); tr.propose(e, t, vel, 1.47f); tr.commit(); }
        t += 0.5;   // gap: nothing accepted
        int reacquiredAt = -1, wrong = 0;
        for (int i = 0; i < 40; ++i) {
            float e[3];
            const bool copy = (i % 2) == 1;
            if (copy) copyAt(t, e); else shipAt(t, e);
            const fv::EyeTrack::Result r = tr.propose(e, t, vel, copy ? 1.51f : 1.47f);
            if (r != fv::EyeTrack::Reject) {
                tr.commit();
                if (copy) ++wrong;
                else if (reacquiredAt < 0) reacquiredAt = i;
            }
            t += dt / 2.0;   // two submissions a frame
        }
        check(reacquiredAt >= 0 && reacquiredAt <= 12, "alternating ship and copy after a gap: the ship's camera is re-acquired within about 6 frames");
        check(wrong == 0, "alternating ship and copy after a gap: the copy never becomes the lock");
        std::printf("dual: alternating reacquired at sample %d, copy taken %d times\n", reacquiredAt, wrong);
    }

    // 2. The copy interleaved during steady flight must not knock the lock out.
    {
        fv::EyeTrack tr;
        const float vel[3] = {0.0f, 0.0f, v};
        double t = 0.0;
        int lost = 0, copyTaken = 0, shipAccepted = 0;
        for (int i = 0; i < 240; ++i) {
            float e[3];
            shipAt(t, e);
            fv::EyeTrack::Result r = tr.propose(e, t, vel, 1.47f);
            if (r == fv::EyeTrack::Accept) { tr.commit(); ++shipAccepted; } else ++lost;
            if (i >= 60) {
                copyAt(t + dt / 2.0, e);
                r = tr.propose(e, t + dt / 2.0, vel, 1.51f);
                if (r != fv::EyeTrack::Reject) { tr.commit(); ++copyTaken; }
            }
            t += dt;
        }
        check(lost == 0 && shipAccepted == 240, "steady flight with the copy interleaved: every ship sample stays accepted");
        check(copyTaken == 0, "steady flight with the copy interleaved: the copy is rejected, not taken");
        check(std::fabs(tr.last[0]) < 0.1f, "steady flight with the copy interleaved: the followed eye stays on the ship");
    }

    // 3. A real origin shift: the world origin moves, the eye jumps by kilometres but keeps its velocity. Still recognised.
    {
        fv::EyeTrack tr;
        const float vel[3] = {0.0f, 0.0f, v};
        double t = 0.0;
        for (int i = 0; i < 60; ++i, t += dt) { float e[3]; shipAt(t, e); tr.propose(e, t, vel, 1.47f); tr.commit(); }
        int shiftAt = -1;
        for (int i = 0; i < 12; ++i, t += dt) {
            float e[3]; shipAt(t, e); e[2] -= 5000.0f; e[0] += 300.0f;
            const fv::EyeTrack::Result r = tr.propose(e, t, vel, 1.47f);
            if (r == fv::EyeTrack::Shift) { shiftAt = i; tr.commit(); break; }
            if (r != fv::EyeTrack::Reject) tr.commit();
        }
        check(shiftAt >= 0 && shiftAt <= 4, "a real origin shift is still recognised within a few frames");
        std::printf("dual: origin shift recognised at sample %d\n", shiftAt);
    }

    // 4. A real teleport to a new moving camera, no velocity known: re-acquired on the fifth agreeing sample, as before.
    {
        fv::EyeTrack tr;
        double t = 0.0;
        for (int i = 0; i < 60; ++i, t += dt) { float e[3]; shipAt(t, e); tr.propose(e, t, nullptr, 1.47f); tr.commit(); }
        t += 0.3;
        int at = -1;
        for (int i = 0; i < 10; ++i, t += dt) {
            const float e[3] = {900.0f, 50.0f, 200.0f + v * static_cast<float>(i) * static_cast<float>(dt)};
            const fv::EyeTrack::Result r = tr.propose(e, t, nullptr, 1.47f);
            if (r == fv::EyeTrack::Reanchor) { at = i; tr.commit(); break; }
        }
        check(at == 4, "a real teleport is re-acquired on its fifth agreeing sample");
    }

    // 5. Two candidates a few centimetres apart (well inside one camera's own step) are one cluster, not two.
    {
        fv::EyeTrack tr;
        const float vel[3] = {0.0f, 0.0f, v};
        double t = 0.0;
        for (int i = 0; i < 60; ++i, t += dt) { float e[3]; shipAt(t, e); tr.propose(e, t, vel, 1.47f); tr.commit(); }
        t += 0.4;
        int at = -1;
        for (int i = 0; i < 12; ++i) {
            float e[3]; shipAt(t, e);
            if (i % 2) e[0] += 0.065f;   // a copy 6.5 cm to the side
            const fv::EyeTrack::Result r = tr.propose(e, t, vel, 1.47f);
            if (r != fv::EyeTrack::Reject && at < 0) at = i;
            if (r != fv::EyeTrack::Reject) tr.commit();
            t += dt / 2.0;
        }
        check(at >= 0 && at <= 8, "samples a few centimetres apart count as one camera and re-acquire promptly");
    }
}

int main() {
    cameraTests();
    nearestTests();
    strideTests();
    steadinessTests();
    swingTests();
    speedTests();
    velocityTests();
    dropoutTests();
    gateTests();
    spinDropoutTests();
    shipPickTests();
    frameTests();
    directionFilterTests();
    pairTests();
    offsetTests();
    centerTests();
    faOffTests();
    mixedRotationTests();
    fovTests();
    clipRowsTests();
    followTests();
    cameraPickTests();
    centreOffsetTests();
    dualCameraTests();
    std::printf("fv_core_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
