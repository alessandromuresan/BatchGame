#include "characters.hpp"

#include <algorithm>
#include <string>

#include "runtime.hpp"

namespace psx {

using andesite::Action;

namespace {

/// The camera as in View::setCamera, but for (x, up, y): the order the models use.
constexpr int Camera[3][3] = {{-2896, 0, 2896}, {-2373, -2349, -2373}, {1661, -3355, 1661}};
constexpr int CameraDistance = 1600;
/// Towards the light, in the same order, 4096 = 1: above, a little to the left of the camera.
constexpr int Light[3] = {-1200, 3750, -1100};

/// 1 KB of memory inside the CPU: as fast as a register, almost.
struct FastMemory {
    gte::ScreenPoint points[126];
    uint16_t depths[126];
};
static_assert(sizeof(FastMemory) <= 1024);
FastMemory& fast() { return *reinterpret_cast<FastMemory*>(0x1F800000); }

/// Between two keys of a bone (`w` of 4096 towards b): the rotation's columns (4096 = 1), then the translation.
/// Neighbouring keys' quaternions always have the same sign: the tool sees to it.
inline void blend(const model::BoneKey& a, const model::BoneKey& b, int w, gte::Vertex (&column)[4]) {
    const int q0 = a.rotation[0] + ((b.rotation[0] - a.rotation[0]) * w >> 12), q1 = a.rotation[1] + ((b.rotation[1] - a.rotation[1]) * w >> 12);
    const int q2 = a.rotation[2] + ((b.rotation[2] - a.rotation[2]) * w >> 12), q3 = a.rotation[3] + ((b.rotation[3] - a.rotation[3]) * w >> 12);
    // Not of unit length after blending: divide by the squared length instead of normalizing.
    const int squared = (q0 * q0 + q1 * q1 + q2 * q2 + q3 * q3) >> 12;
    const int s = squared > 4080 && squared < 4112 ? 8192 : squared > 0 ? (2 * 4096 * 4096) / squared : 8192;
    const int xs = q0 * s >> 12, ys = q1 * s >> 12, zs = q2 * s >> 12;
    const int wx = q3 * xs >> 12, wy = q3 * ys >> 12, wz = q3 * zs >> 12;
    const int xx = q0 * xs >> 12, xy = q0 * ys >> 12, xz = q0 * zs >> 12;
    const int yy = q1 * ys >> 12, yz = q1 * zs >> 12, zz = q2 * zs >> 12;
    auto set = [](gte::Vertex& v, int x, int y, int z) {
        v.x = static_cast<int16_t>(x);
        v.y = static_cast<int16_t>(y);
        v.z = static_cast<int16_t>(z);
    };
    set(column[0], 4096 - yy - zz, xy + wz, xz - wy);
    set(column[1], xy - wz, 4096 - xx - zz, yz + wx);
    set(column[2], xz + wy, yz - wx, 4096 - xx - yy);
    set(column[3], a.x + ((b.x - a.x) * w >> 12), a.y + ((b.y - a.y) * w >> 12), a.z + ((b.z - a.z) * w >> 12));
}

/// A bone ready for drawing.
struct Placed {
    gte::Matrix matrix;
    int32_t move[3];
    int32_t light[3];
};

} // namespace

void Characters::setLights() {
    gte::setLightColor(3000);
    gte::setAmbient(1900);
}

void Characters::load(const void* data, const andesite::GameData& game) {
    file_ = model::File(data);
    if (!file_.valid() || file_.header().bones > 20) halt("BAD MODEL FILE");
    auto percent = [](andesite::Num n) { return static_cast<int>(n.num * 100 / n.den); };
    kinds_.resize(game.characters().size());
    for (size_t c = 0; c < kinds_.size(); c++) {
        const andesite::CharacterStats& stats = game.characters()[c];
        Kind& kind = kinds_[c];
        size_t slash = 0;
        for (size_t i = 0; i < stats.mesh.size(); i++)
            if (stats.mesh[i] == '/') slash = i + 1;
        kind.model = static_cast<int16_t>(file_.findModel(stats.mesh.c_str() + slash));
        kind.scale = static_cast<int16_t>(4096 / model::UnitsPerWorldUnit * percent(stats.meshScale) / 100);
        kind.moveSpeed = percent(stats.moveSpeed) / 100;
        kind.moveAnimSpeed = std::max(1, percent(stats.moveAnimSpeed) / 100);
        for (int i = 0; i < Motions; i++) {
            const std::string name = i == Idle ? "Idle" : i == Move ? "Move" : i == Run ? "Run" : andesite::actionName(static_cast<Action>(i));
            const auto clip = stats.animations.find(name);
            if (clip == stats.animations.end()) continue;
            const int index = file_.findClip(clip->second.c_str());
            if (index < 0) continue;
            const auto rate = stats.animRates.find(name);
            const int speed = rate == stats.animRates.end() ? 100 : std::max(5, percent(rate->second));
            kind.plays[i] = {static_cast<int16_t>(index), static_cast<uint16_t>(file_.clip(index)->extra * speed / 100)};
        }
    }
    tracks_.resize(32);
}

void Characters::beginFrame(int ticks) {
    frame_++;
    ticks_ = ticks;
}

Characters::Track& Characters::track(const Body& body) {
    Track* oldest = &tracks_[0];
    for (Track& t : tracks_) {
        if (t.key == body.key && frame_ - t.seenAt <= 4) return t;
        if (t.seenAt < oldest->seenAt) oldest = &t;
    }
    // New here (or away for a while): don't replay whatever happened before we saw it.
    *oldest = Track{};
    oldest->key = body.key;
    oldest->x = body.worldX;
    oldest->y = body.worldY;
    oldest->lastSeq = body.actionSeq;
    oldest->time = static_cast<uint32_t>(body.key * 1777) & 8191; // not all in step
    if (body.dead) {
        start(*oldest, static_cast<int>(Action::Death));
        oldest->time = 0xFFFFFF; // a corpse from before: its last frame
        oldest->dead = true;
    }
    return *oldest;
}

void Characters::start(Track& t, int what) const {
    t.playing = static_cast<uint8_t>(what);
    t.time = 0;
}

void Characters::advance(Track& t, const Kind& kind, const Body& body) const {
    const int dx = std::abs(body.worldX - t.x), dy = std::abs(body.worldY - t.y);
    t.x = body.worldX;
    t.y = body.worldY;
    const int moved = std::max(dx, dy) + std::min(dx, dy) * 3 / 8; // close to the real length
    const int speed = moved > 400 ? 0 : moved * 60 / ticks_;        // a jump is travel, not speed
    t.speed += (speed - t.speed) * std::min(ticks_, 4) / 5;

    if (body.dead && !t.dead) start(t, static_cast<int>(Action::Death));
    if (!body.dead && t.dead) start(t, Idle);
    if (body.dead != t.dead) t.acting = false;
    t.dead = body.dead;
    if (body.actionSeq != t.lastSeq) {
        t.lastSeq = body.actionSeq;
        const int action = static_cast<int>(body.action);
        // A hit does not interrupt an attack or a spell.
        const bool ignored = body.action == Action::Hit && t.acting && t.playing != static_cast<int>(Action::Hit);
        if (!t.dead && body.action != Action::None && body.action != Action::Death && action < Actions && kind.plays[action].clip >= 0 && !ignored) {
            start(t, action);
            t.acting = true;
        }
    }

    const Playable& now = kind.plays[t.playing];
    uint32_t step = now.step * static_cast<uint32_t>(ticks_);
    if (t.playing == Move) step = step * static_cast<uint32_t>(std::clamp(t.speed * 256 / kind.moveAnimSpeed, 128, 512)) >> 8;
    t.time += step;
    if (t.dead) return;
    if (t.acting) {
        const uint32_t end = now.clip < 0 ? 0 : static_cast<uint32_t>(file_.clip(now.clip)->count - 1) << 12;
        const bool interrupted = t.playing == static_cast<int>(Action::Hit) && t.speed > 100; // hits give way to walking
        if (t.time < end && !interrupted) return;
        t.acting = false;
    }
    int motion = t.speed > 20 ? Move : Idle;
    if (t.speed * 10 > kind.moveSpeed * 16 && kind.plays[Run].clip >= 0) motion = Run;
    if (t.playing != motion) start(t, motion);
}

bool Characters::draw(Screen& screen, const Body& body) {
    const Kind& kind = kinds_[static_cast<size_t>(body.character)];
    if (kind.model < 0) return false;

    // Where its feet are for the camera; nothing more if that is far off the screen.
    int feet[3];
    for (int r = 0; r < 3; r++) feet[r] = (Camera[r][0] * body.x + Camera[r][2] * body.y) >> 12;
    feet[2] += CameraDistance;
    const int size = 260 * kind.scale / 1024;
    if (feet[2] < 200 || std::abs(feet[0]) - size > feet[2] * 160 / 386 || feet[1] < -(feet[2] * 120 / 386) - size / 2 || feet[1] - size > feet[2] * 120 / 386) return true;

    Track& t = track(body);
    advance(t, kind, body);
    t.seenAt = frame_;

    const model::Entry& entry = *file_.model(kind.model);
    const Playable& playing = kind.plays[t.playing].clip >= 0 ? kind.plays[t.playing] : kind.plays[Idle];
    if (playing.clip < 0) return false;
    const model::Entry& clip = *file_.clip(playing.clip);
    const uint32_t end = static_cast<uint32_t>(clip.count - 1) << 12;
    uint32_t time = t.time;
    if (time >= end) {
        const bool holds = t.dead || t.acting;
        time = holds ? end - 1 : time % end;
        if (!holds) t.time = time;
    }
    const model::BoneKey* a = file_.key(clip, static_cast<int>(time >> 12));
    const model::BoneKey* b = a + file_.header().bones;
    const int w = static_cast<int>(time & 4095);

    // Turned to its facing: left = (sin, -cos), forward = (cos, sin).
    const int turn[3][3] = {{body.dirY, 0, body.dirX}, {0, 4096, 0}, {-body.dirX, 0, body.dirY}};
    gte::Matrix view; // character to camera, scaled
    int light[3];     // the light as the character sees it
    for (int c = 0; c < 3; c++) {
        light[c] = (turn[0][c] * Light[0] + turn[1][c] * Light[1] + turn[2][c] * Light[2]) >> 12;
        for (int r = 0; r < 3; r++)
            view.m[r][c] = ((Camera[r][0] * turn[0][c] + Camera[r][1] * turn[1][c] + Camera[r][2] * turn[2][c]) >> 12) * kind.scale >> 12;
    }

    // First every bone, with the whole character's matrix in the GTE; then the drawing, which
    // needs each bone's there.
    static Placed placed[20];
    const model::Group* const first = file_.groups(entry);
    gte::setCamera(view, feet[0], feet[1], feet[2]);
    const model::Group* group = first;
    for (int g = 0; g < entry.count; g++, group = model::File::next(*group)) {
        gte::Vertex column[4];
        blend(a[group->bone], b[group->bone], w, column);
        Placed& p = placed[g];
        for (int c = 0; c < 3; c++) {
            int32_t turned[3];
            gte::transform<false>(column[c], turned);
            p.matrix.m[0][c] = turned[0];
            p.matrix.m[1][c] = turned[1];
            p.matrix.m[2][c] = turned[2];
            p.light[c] = (light[0] * column[c].x + light[1] * column[c].y + light[2] * column[c].z) >> 12;
        }
        gte::transform<true>(column[3], p.move);
    }
    group = first;
    for (int g = 0; g < entry.count; g++, group = model::File::next(*group)) {
        const Placed& p = placed[g];
        gte::setCamera(p.matrix, p.move[0], p.move[1], p.move[2]);
        gte::setLightDirection(p.light[0], p.light[1], p.light[2]);
        screen.group(*group, fast().points, fast().depths);
    }
    return true;
}

} // namespace psx
