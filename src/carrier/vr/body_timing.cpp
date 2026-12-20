// Timing of the tracked body's inputs — see body_timing.hpp.

#include "vr/body_timing.hpp"

namespace mc2vr::body_timing {

BodySample from_shm(const poser_shm::Body &b)
{
    BodySample s;
    s.time = b.time;
    s.grid = b.grid;
    s.seq = b.seq;
    s.window_frames = b.window_frames;
    for (int j = 0; j < kJoints; j++) {
        const float *g = b.joint[j].global_rot;
        s.rot[j] = math::normalized({g[0], g[1], g[2], g[3]});
        s.pos[j] = {b.joint[j].pos[0], b.joint[j].pos[1], b.joint[j].pos[2]};
    }
    return s;
}

bool continues(const BodySample &prev, const BodySample &next)
{
    if (next.grid <= prev.grid || next.time <= prev.time || next.window_frames < 2) return false;
    const int64_t grown = (int64_t)prev.window_frames + (next.grid - prev.grid);
    const int64_t want = grown < (int64_t)poser_shm::kWindowFrames ? grown : (int64_t)poser_shm::kWindowFrames;
    return (int64_t)next.window_frames == want;
}

bool BodyHistory::push(const BodySample &b)
{
    if (n_ > 0 && b.seq == newest().seq) return false;
    const bool fresh = n_ == 0 || !continues(newest(), b);
    if (fresh) n_ = 0;
    if (n_ == kKeep) {
        for (int i = 1; i < kKeep; i++) b_[i - 1] = b_[i];
        n_--;
    }
    b_[n_++] = b;
    return fresh;
}

void BodyHistory::evaluate(int64_t time, Resampled &out) const
{
    const BodySample &last = newest();
    out.offset_ns = time - last.time;
    out.extrapolated_ns = 0;
    const BodySample *a = &b_[0], *b = &b_[0];
    double u = 0.0;
    if (n_ == 1 || time <= b_[0].time) {
        a = b = time <= b_[0].time ? &b_[0] : &last;
    } else if (time >= last.time) {
        // Past the newest: the last interval's velocity, ramped to zero over
        // kMaxExtrapolationNs (the displacement h - h^2 / 2H: continuous with
        // the newest body's velocity at h = 0, at rest from h = H on).
        a = &b_[n_ - 2];
        b = &last;
        const double H = (double)kMaxExtrapolationNs;
        const double h = (double)(time - last.time) < H ? (double)(time - last.time) : H;
        out.extrapolated_ns = (int64_t)h;
        u = 1.0 + (h - h * h / (2.0 * H)) / (double)(last.time - a->time);
    } else {
        int i = 0;
        while (b_[i + 1].time < time) i++;  // b_[i].time < time <= b_[i + 1].time
        a = &b_[i];
        b = &b_[i + 1];
        u = (double)(time - a->time) / (double)(b->time - a->time);
    }
    const float uf = (float)u;
    for (int j = 0; j < kJoints; j++) {
        out.rot[j] = a == b ? a->rot[j] : math::slerp(a->rot[j], b->rot[j], uf);
        out.pos[j] = a == b ? a->pos[j] : a->pos[j] + (b->pos[j] - a->pos[j]) * uf;
    }
}

void HandLatch::update(const FramePoses &f)
{
    if (!f.head.valid) return;
    head_pos_ = f.head.pos;
    for (int side = 0; side < 2; side++) {
        if (!f.grip[side].valid) continue;
        grip_[side] = f.grip[side];
        time_[side] = f.time;
    }
}

void HandLatch::apply(body_retarget::Inputs &in, const float weight[2]) const
{
    for (int side = 0; side < 2; side++) {
        in.grip[side].valid = time_[side] != 0;
        in.grip[side].rot = math::normalized(grip_[side].rot);
        in.grip[side].pos = grip_[side].pos;
        in.grip[side].weight = weight[side];
    }
    in.hand_origin = head_pos_;
}

int64_t PlaybackDelay::update(int64_t display_time, int64_t lag)
{
    lags_[head_] = lag;
    head_ = (head_ + 1) % kWindowFrames;
    if (n_ < kWindowFrames) n_++;
    int64_t worst = lags_[0];
    for (int i = 1; i < n_; i++) worst = lags_[i] > worst ? lags_[i] : worst;
    const int64_t target = (worst > 0 ? worst : 0) + kMarginNs;
    const int64_t dt = last_time_ != 0 && display_time > last_time_ ? display_time - last_time_ : 0;
    last_time_ = display_time;
    if (target >= delay_) {
        delay_ = target;
    } else {
        const int64_t fall = (int64_t)((double)dt * kFallRate);
        delay_ = delay_ - fall > target ? delay_ - fall : target;
    }
    return delay_;
}

} // namespace mc2vr::body_timing
