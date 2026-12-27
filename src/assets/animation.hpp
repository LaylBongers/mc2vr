// Skeletal Animation files (type `animation`) and posing a skeleton with them
// (docs/reverse_engineering/animation_binding.md, animation_format.md): the UCFX chunks info / data
// / trnm / evnt, the Havok 5.5 packfile in `data` (header, sections, local / global / virtual
// fixups) holding an hkaAnimationContainer and one animation, decoded as the engine samples it
// (wavelet, delta-compressed, interleaved). Tracks bind to skeleton nodes by bone-name hash.
// Read-only, no GL.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "assets/common.hpp"
#include "assets/preview.hpp"

namespace mc2vr::assets {

class WadReader;

inline const std::uint32_t TYPE_ANIMATION = 0x18166555;   // name_hash("animation")
inline const std::uint32_t ASSET_CLASS_ANIMATION = 16;     // ASET type class of an Animation

// hkQsTransform: translation, rotation (quaternion x y z w), scale.
struct QsTransform {
    std::array<double, 3> t{0, 0, 0};
    std::array<double, 4> q{0, 0, 0, 1};
    std::array<double, 3> s{1, 1, 1};
};

// One skeletal clip. FormatError for a malformed file or a material animation (MANM).
class Animation {
public:
    enum class Kind { Interleaved = 1, Delta = 2, Wavelet = 3 };   // hkaSkeletalAnimation type

    static Animation read(const Bytes &file);

    Kind kind() const { return kind_; }
    const char *kind_name() const;
    double duration() const { return duration_; }   // s
    int frames() const { return poses_; }           // numberOfPoses (first and last included)
    double fps() const { return poses_ > 1 && duration_ > 0 ? (poses_ - 1) / duration_ : 0; }
    std::size_t tracks() const { return bones_.size(); }
    // Track i's bone-name hash (trnm).
    const std::vector<std::uint32_t> &bones() const { return bones_; }
    // The root-motion track (trnm), -1 = none.
    int root_track() const { return root_track_; }

    // The local transform of every track at time t (clamped to [0, duration]): the two frames
    // around it decoded, their values lerped (SkeletalAnim_TimeToFrame), recomposed per track;
    // quaternions normalised.
    std::vector<QsTransform> sample(double t) const;
    // The same at a frame (0 .. frames() - 1).
    std::vector<QsTransform> frame(int f) const;

private:
    // The dynamic DOFs of a frame (wavelet / delta), in DOF order.
    std::vector<double> dofs(int frame) const;
    // Tracks from dynamic DOFs and the static DOFs (AnimCompressed_RecomposeTracks).
    std::vector<QsTransform> recompose(const std::vector<double> &dyn) const;
    std::vector<QsTransform> interleaved(int frame) const;

    Kind kind_ = Kind::Wavelet;
    double duration_ = 0;
    int poses_ = 0;
    std::vector<std::uint32_t> bones_;
    int root_track_ = -1;
    // wavelet / delta
    int block_size_ = 0, preserved_ = 0, bit_width_ = 0;
    std::uint32_t num_dyn_ = 0, offset_idx_ = 0, scale_idx_ = 0, bit_width_idx_ = 0;
    std::uint32_t mask_idx_ = 0, static_idx_ = 0, block_index_idx_ = 0, quantized_idx_ = 0;
    std::uint32_t total_block_size_ = 0;   // delta: bytes per block
    Bytes buffer_;                         // dataBuffer (8 zero bytes appended for the bit reader)
    // interleaved: [pose][track]
    std::vector<QsTransform> transforms_;
};

// A clip applied to a skeleton (the Model's nodes as preview_nodes gives them): each track sets the
// local translation and rotation of the node of its bone hash; nodes without a track and tracks
// without a node keep / do nothing (the reference pose). Model space is rebuilt parents first from
// translation and normalised rotation only (the engine's node matrices drop scale); nodes that
// aren't bones (hardpoints, mesh carriers) follow their parent with their HIER local. Bone_Root's
// translation lock is not applied (docs/reverse_engineering/vehicle_seat_animations.md "Seat
// space"). Returns the nodes with `local` and `rest` posed.
std::vector<PreviewNode> pose_nodes(const std::vector<PreviewNode> &nodes, const Animation &clip,
                                    const std::vector<QsTransform> &tracks);

// Row-vector 4x4 of a translation and rotation (scale dropped).
std::array<double, 16> qs_matrix(const QsTransform &x);

// A wad's skeletal and material Animations (ASET class 16): name hash and the block path that holds
// it (its best quality), for listing.
struct StockAnimation {
    std::uint32_t hash = 0;
    std::string block;
};
std::vector<StockAnimation> stock_animations(const WadReader &wad);

}  // namespace mc2vr::assets
