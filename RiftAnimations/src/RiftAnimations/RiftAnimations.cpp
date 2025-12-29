#include "../../include/RiftAnimations/RiftAnimations.hpp"
#include <cassert>
#include <cmath>
#include <algorithm>

namespace RF {

    // ---------------- Rig ----------------

    bool Rig::loadSkeleton(const std::string& skeletonPath) {
        std::filesystem::path p = skeletonPath;
        // If relative, leave as-is; ozz::io::File will resolve from cwd of the caller.
        if (!LoadOzz(p.string().c_str(), skeleton)) return false;

        const int n = skeleton.num_joints();
        const int nSoa = skeleton.num_soa_joints();
        assert(n > 0 && nSoa > 0);

        locals.resize(nSoa);              // ozz expects SoA count here
        models.resize(n);                 // one matrix per joint
        ctx.Resize(n);

        // cache parents
        parents.resize(n);
        {
            ozz::span<const int16_t> par = skeleton.joint_parents();
            assert(static_cast<int>(par.size()) == n);
            std::copy(par.begin(), par.end(), parents.begin());
        }
        return true;
    }

    int Rig::numJoints() const {
        return skeleton.num_joints();
    }
    int Rig::numSoaJoints() const {
        return skeleton.num_soa_joints();
    }
    ozz::span<const int16_t> Rig::jointParents() const {
        return ozz::span<const int16_t>(parents.data(), parents.size());
    }

    // ---------------- Clip ----------------

    float Clip::duration() const {
        return anim ? anim->duration() : 0.f;
    }
    int Clip::tracks() const {
        return anim ? anim->num_tracks() : 0;
    }
    bool Clip::validFor(const Rig& rig) const {
        return anim && (anim->num_tracks() == rig.numJoints());
    }

    // ---------------- ClipBank ----------------

    bool ClipBank::loadClip(const std::string& name, const std::string& path) {
        auto a = std::make_unique<ozz::animation::Animation>();
        if (!LoadOzz(path.c_str(), *a)) return false;
        names_.push_back(name);
        clips_.push_back(std::move(a));
        return true;
    }

    const ozz::animation::Animation* ClipBank::get(const std::string& name) const {
        for (size_t i = 0; i < names_.size(); ++i)
            if (names_[i] == name) return clips_[i].get();
        return nullptr;
    }

    const ozz::animation::Animation* ClipBank::getByIndex(size_t i) const {
        return (i < clips_.size()) ? clips_[i].get() : nullptr;
    }

    size_t ClipBank::count() const { return clips_.size(); }
    const std::vector<std::string>& ClipBank::names() const { return names_; }
    void ClipBank::clear() { names_.clear(); clips_.clear(); }

    // ---------------- Player ----------------

    bool Player::bind(Rig* rig, const ozz::animation::Animation* clip) {
        rig_ = rig; clip_ = clip; time_ = 0.f; lastRatio_ = -1.f;
        duration_ = (clip_ && clip_->duration() > 0.f) ? clip_->duration() : 0.f;
        if (!(rig_ && clip_ && duration_ > 0.f)) {
            std::fprintf(stderr, "[bind] invalid: rig=%p clip=%p duration=%.3f\n",
                (void*)rig_, (void*)clip_, duration_);
            return false;
        }
        // IMPORTANT: Ozz animations' track count equals skeleton.num_soa_joints().
         if (clip_->num_tracks() != rig_->numJoints()) {
             std::fprintf(stderr, "[bind] track mismatch: clip_tracks=%d  rig_joints=%d\n",
             clip_->num_tracks(), rig_->numJoints());
             return false;
        }
        evaluate(0.f);
        return true;
    }

    void Player::unbind() {
        rig_ = nullptr; clip_ = nullptr;
        time_ = duration_ = 0.f;
        lastRatio_ = -1.f;
    }

    bool Player::valid() const { return rig_ && clip_ && duration_ > 0.f; }

    void Player::setSpeed(float s) { speed_ = s; }
    void Player::setLoop(bool l) { loop_ = l; }

    void Player::seekNormalized(float r) {
        if (!valid()) return;
        r = std::clamp(r, 0.f, 1.f);
        time_ = r * duration_;
        evaluate(r);
    }

    void Player::tick(float dt) {
        if (!valid()) return;
        const float adv = dt * speed_;
        time_ += adv;

        if (loop_) {
            if (time_ >= duration_) {
                time_ = std::fmod(time_, duration_);
            }
            else if (time_ < 0.f) {
                const float k = std::ceil((-time_) / duration_);
                time_ += k * duration_;
            }
        }
        else {
            if (time_ < 0.f) time_ = 0.f;
            if (time_ > duration_) time_ = duration_;
        }

        const float r = (duration_ > 0.f) ? (time_ / duration_) : 0.f;
        evaluate(r);
    }

    void Player::sampleOnce(float r) {
        if (!valid()) return;
        r = std::clamp(r, 0.f, 1.f);
        time_ = r * duration_;
        evaluate(r);
    }

    const ozz::math::Float4x4* Player::palette() const {
        return rig_ ? rig_->models.data() : nullptr;
    }
    int Player::paletteSize() const {
        return rig_ ? rig_->numJoints() : 0;
    }
    float Player::time() const { return time_; }
    float Player::duration() const { return duration_; }
    float Player::ratio() const { return (duration_ > 0.f) ? (time_ / duration_) : 0.f; }

    void Player::evaluate(float ratio) {
        if (!rig_ || !clip_) return;

        // Early-out if ratio unchanged (prevents redundant sampling when driving GPU-only skinning)
        if (ratio == lastRatio_) return;
        lastRatio_ = ratio;

        // 1) sample clip → local SoA
        ozz::animation::SamplingJob s;
        s.animation = clip_;
        s.context = &rig_->ctx; // non-const
        s.ratio = std::clamp(ratio, 0.f, 1.f);
        s.output = ozz::span<ozz::math::SoaTransform>(rig_->locals.data(), rig_->locals.size());
        (void)s.Run();

        // 2) local → model matrices
        ozz::animation::LocalToModelJob l2m;
        l2m.skeleton = &rig_->skeleton;
        l2m.input = ozz::span<const ozz::math::SoaTransform>(rig_->locals.data(), rig_->locals.size());
        l2m.output = ozz::span<ozz::math::Float4x4>(rig_->models.data(), rig_->models.size());
        (void)l2m.Run();
    }

   // ---------------- RigPackage ----------------

static std::filesystem::path ResolveUnder(const std::filesystem::path& root, const std::string& relOrAbs) {
    std::filesystem::path p(relOrAbs);
    if (p.is_absolute()) return p;
    return (root / p).lexically_normal();
}

bool RigPackage::load(const std::string& root,
    const std::vector<std::pair<std::string, std::string>>& nameToFile,
    const std::string& skeletonRel)
{
    const std::filesystem::path rootPath = std::filesystem::path(root).lexically_normal();
    const std::filesystem::path cwd = std::filesystem::current_path();

    auto tryLoadSkeleton = [&](const std::filesystem::path& skelPath) -> bool {
        const bool ex = std::filesystem::exists(skelPath);
        std::fprintf(stderr, "[ozz] try skeleton: '%s' exists=%d (cwd='%s')\n",
            skelPath.string().c_str(), ex ? 1 : 0, cwd.string().c_str());
        if (!ex) return false;
        return rig.loadSkeleton(skelPath.string());
    };

    // 1) primary: root/skeletonRel
    std::filesystem::path skel0 = ResolveUnder(rootPath, skeletonRel);

    // 2) fallback: parent(root)/skeletonRel (covers root == ".../clips")
    std::filesystem::path skel1 = ResolveUnder(rootPath.parent_path(), skeletonRel);

    if (!tryLoadSkeleton(skel0)) {
        if (!tryLoadSkeleton(skel1)) {
            std::fprintf(stderr, "[ozz] FAILED skeleton load. root='%s' skeletonRel='%s'\n",
                rootPath.string().c_str(), skeletonRel.c_str());
            return false;
        }
    }

    int loaded = 0, missing = 0, bad = 0;

    for (const auto& nv : nameToFile) {
        const std::filesystem::path p = ResolveUnder(rootPath, nv.second);
        if (!std::filesystem::exists(p)) {
            ++missing;
            std::fprintf(stderr, "[ozz] missing clip '%s' -> '%s'\n",
                nv.first.c_str(), p.string().c_str());
            continue;
        }

        if (!bank.loadClip(nv.first, p.string())) {
            ++bad;
            std::fprintf(stderr, "[ozz] FAILED clip load '%s' -> '%s'\n",
                nv.first.c_str(), p.string().c_str());
            continue;
        }

        ++loaded;
    }

    std::fprintf(stderr, "[ozz] clips: loaded=%d missing=%d bad=%d\n", loaded, missing, bad);

    if (loaded == 0) {
        std::fprintf(stderr, "[ozz] FAILED: no clips loaded under root='%s'\n",
            rootPath.string().c_str());
        return false;
    }

    return true;
}


} // namespace RF
