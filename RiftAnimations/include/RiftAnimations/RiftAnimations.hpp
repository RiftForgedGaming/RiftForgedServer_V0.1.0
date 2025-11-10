// File: RiftAnimations.hpp
#pragma once
#include <string>
#include <vector>
#include <memory>
#include <filesystem>

// ozz public API
#include <ozz/base/io/archive.h>
#include <ozz/base/io/stream.h>
#include <ozz/base/span.h>

#include <ozz/base/maths/soa_transform.h>
#include <ozz/base/maths/soa_float4x4.h>

#include <ozz/animation/runtime/skeleton.h>
#include <ozz/animation/runtime/animation.h>
#include <ozz/animation/runtime/sampling_job.h>
#include <ozz/animation/runtime/local_to_model_job.h>

namespace RF {

    // ---------- tiny I/O helper (header-only template) ----------
    template <typename T>
    inline bool LoadOzz(const char* path, T& out) {
        ozz::io::File f(path, "rb");
        if (!f.opened()) return false;
        ozz::io::IArchive ar(&f);
        ar >> out;
        return true;
    }

    // ---------- Rig (skeleton + pose buffers) ----------
    struct Rig {
        ozz::animation::Skeleton               skeleton;
        std::vector<ozz::math::SoaTransform>   locals;   // SoA local pose per joint
        std::vector<ozz::math::Float4x4>       models;   // model-space matrices per joint
        ozz::animation::SamplingJob::Context   ctx;      // ozz sampling scratch
        std::vector<int16_t>                   parents;  // cached parents (size = num_joints)

        bool loadSkeleton(const std::string& skeletonPath);
        int  numJoints() const;
        int  numSoaJoints() const;
        ozz::span<const int16_t> jointParents() const;
    };

    // ---------- Clip ----------
    struct Clip {
        std::unique_ptr<ozz::animation::Animation> anim;
        float duration() const;
        int   tracks() const;
        bool  validFor(const Rig& rig) const; // tracks == rig.num_soa_joints()
    };

    // ---------- Clip bank ----------
    class ClipBank {
    public:
        bool loadClip(const std::string& name, const std::string& path);
        const ozz::animation::Animation* get(const std::string& name) const;
        const ozz::animation::Animation* getByIndex(size_t i) const;
        size_t count() const;
        const std::vector<std::string>& names() const;
        void clear();
    private:
        std::vector<std::string>                                names_;
        std::vector<std::unique_ptr<ozz::animation::Animation>> clips_;
    };

    // ---------- Player (single-clip controller) ----------
    class Player {
    public:
        bool  bind(Rig* rig, const ozz::animation::Animation* clip);
        void  unbind();
        bool  valid() const;

        void  setSpeed(float s);      // playback speed (1 = real time)
        void  setLoop(bool l);        // loop at clip end
        void  seekNormalized(float r);// r in [0..1]
        void  tick(float dt);         // advance by dt seconds (affected by speed/loop)
        void  sampleOnce(float r);    // sample at normalized ratio (no time advance)

        const ozz::math::Float4x4* palette() const; // model-space matrices
        int   paletteSize() const;

        float time() const;
        float duration() const;
        float ratio() const;

    private:
        void  evaluate(float ratio);

        Rig* rig_ = nullptr; // writes locals/models/ctx
        const ozz::animation::Animation* clip_ = nullptr;
        float                                 time_ = 0.f;
        float                                 duration_ = 0.f;
        float                                 speed_ = 1.f;
        bool                                  loop_ = true;
        float                                 lastRatio_ = -1.f; // to early-out identical samples
    };

    // ---------- Convenience package loader ----------
    struct RigPackage {
        Rig      rig;
        ClipBank bank;

        // `skeletonRel` is relative to `root` unless absolute; default matches your Godot export.
        bool load(const std::string& root,
            const std::vector<std::pair<std::string, std::string>>& nameToFile,
            const std::string& skeletonRel = "Animations/AnimationLibrary_Godot_Standard/skeleton.ozz");
    };

} // namespace RF
