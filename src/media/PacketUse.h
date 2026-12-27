// Montage — which coded pictures no other picture is made from.
//
// In H.264, HEVC and MPEG-2 some pictures are used by no other (most B pictures). On the way from a key frame to the
// frame wanted, those need not be decoded, and what is decoded after them is the same to the bit. Only what the stream
// itself says is relied on; anything unusual (fields coded apart, layers, parameter sets on the way, settings that hold for
// later pictures) counts as used.
#pragma once

#include <cstddef>
#include <cstdint>

struct AVCodecParameters;

namespace montage {

class PacketUse {
public:
    // For a stream; null (or another codec) never finds a picture unused.
    explicit PacketUse(const AVCodecParameters* par = nullptr);
    // Whether the stream's packets can be told apart at all (it can turn out on the way that they cannot).
    bool known() const { return kind_ != Kind::None; }
    // Whether the packet holds one whole picture that no other needs. Every packet of the stream is to be shown, in
    // order: a parameter set in one of them says how the next ones are read.
    bool unused(const uint8_t* data, size_t size);

private:
    enum class Kind { None, H264, Hevc, Mpeg2 };
    void parameterSets(const uint8_t* data, size_t size);
    bool nalUnused(const uint8_t* nal, size_t size, bool& picture);
    template <class F>
    bool eachNal(const uint8_t* data, size_t size, F&& f) const;  // false where the packet does not add up
    Kind kind_ = Kind::None;
    int lengthSize_ = 0;      // bytes of each unit's length (0: start codes)
    bool wholeFrames_ = false;  // H.264: every sequence parameter set codes frames, never fields, and states their order
    bool seenSet_ = false;
    bool grain_ = false;      // HEVC: film grain is to be put on its pictures
    int topLayer_ = -1;       // HEVC: the highest temporal layer there can be (-1: not known)
};

}  // namespace montage
