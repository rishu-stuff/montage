#include "PacketUse.h"

#include <algorithm>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
}

namespace montage {

namespace {
// Bits of a unit's payload, its emulation prevention bytes taken out.
class Bits {
public:
    Bits(const uint8_t* p, size_t n) {
        d_.reserve(n);
        for (size_t i = 0, zeros = 0; i < n; ++i) {
            if (zeros >= 2 && p[i] == 3) {
                zeros = 0;
                continue;
            }
            zeros = p[i] ? 0 : zeros + 1;
            d_.push_back(p[i]);
        }
    }
    unsigned bit() {
        if (at_ >= d_.size() * 8) {
            past_ = true;
            return 0;
        }
        const unsigned b = (d_[at_ >> 3] >> (7 - (at_ & 7))) & 1;
        ++at_;
        return b;
    }
    unsigned bits(int n) {
        unsigned v = 0;
        while (n-- > 0) v = v << 1 | bit();
        return v;
    }
    unsigned ue() {
        int zeros = 0;
        while (!bit()) {
            if (past_ || ++zeros > 31) {
                past_ = true;
                return 0;
            }
        }
        return zeros ? (1u << zeros) - 1 + bits(zeros) : 0;
    }
    int se() {
        const unsigned v = ue();
        return v & 1 ? int((v + 1) / 2) : -int(v / 2);
    }
    bool past() const { return past_; }
    const std::vector<uint8_t>& bytes() const { return d_; }

private:
    std::vector<uint8_t> d_;
    size_t at_ = 0;
    bool past_ = false;
};

// Whether an H.264 sequence parameter set (after its unit header) codes frames, never fields, and says how many pictures
// can be shown out of order: where it does not, FFmpeg's decoder learns it from the B pictures it is given, and all of
// them have to reach it. False also where it cannot be read.
bool plainlyOrdered(const uint8_t* p, size_t n) {
    Bits b(p, n);
    const unsigned profile = b.bits(8);
    b.bits(16);  // (constraints, level)
    b.ue();      // seq_parameter_set_id
    for (unsigned high : {100u, 110u, 122u, 244u, 44u, 83u, 86u, 118u, 128u, 138u, 139u, 134u, 135u})
        if (profile == high) {
            const unsigned chroma = b.ue();
            if (chroma == 3) b.bit();
            b.ue();
            b.ue();
            b.bit();
            if (b.bit())  // seq_scaling_matrix_present_flag
                for (int i = 0; i < (chroma != 3 ? 8 : 12); ++i)
                    if (b.bit()) {
                        int last = 8, next = 8;
                        for (int j = 0; j < (i < 6 ? 16 : 64); ++j) {
                            if (next) next = (last + b.se() + 256) % 256;
                            last = next ? next : last;
                        }
                    }
            break;
        }
    b.ue();  // log2_max_frame_num_minus4
    if (const unsigned poc = b.ue(); poc == 0) {
        b.ue();
    } else if (poc == 1) {
        b.bit();
        b.se();
        b.se();
        const unsigned cycle = b.ue();
        if (cycle > 255) return false;
        for (unsigned i = 0; i < cycle; ++i) b.se();
    }
    b.ue();   // max_num_ref_frames
    b.bit();  // gaps_in_frame_num_value_allowed_flag
    b.ue();   // the picture's size
    b.ue();
    if (!b.bit()) return false;  // frame_mbs_only_flag
    b.bit();                     // direct_8x8_inference_flag
    if (b.bit())                 // frame_cropping_flag
        for (int i = 0; i < 4; ++i) b.ue();
    if (!b.bit()) return false;  // vui_parameters_present_flag
    if (b.bit() && b.bits(8) == 255) b.bits(32);  // the pixels' shape
    if (b.bit()) b.bit();                         // overscan
    if (b.bit()) {                                // video_signal_type_present_flag
        b.bits(4);
        if (b.bit()) b.bits(24);
    }
    if (b.bit()) {  // chroma_loc_info_present_flag
        b.ue();
        b.ue();
    }
    if (b.bit()) {  // timing_info_present_flag
        b.bits(32);
        b.bits(32);
        b.bit();
    }
    bool rates = false;
    for (int kind = 0; kind < 2; ++kind)  // nal_hrd_parameters, vcl_hrd_parameters
        if (b.bit()) {
            rates = true;
            const unsigned last = b.ue();
            if (last > 31) return false;
            b.bits(8);
            for (unsigned i = 0; i <= last; ++i) {
                b.ue();
                b.ue();
                b.bit();
            }
            b.bits(20);
        }
    if (rates) b.bit();
    b.bit();  // pic_struct_present_flag
    if (!b.bit()) return false;  // bitstream_restriction_flag
    b.bit();
    for (int i = 0; i < 6; ++i) b.ue();  // (the fifth is max_num_reorder_frames)
    return !b.past();
}

// Whether remarks (SEI, after the unit header) are about their own picture alone: its time, the maker's own text, its
// captions. Others hold for later pictures too (a display's settings), and FFmpeg goes by them. `grain`: some are film
// grain to be put on this and later pictures.
bool ownRemarksOnly(const uint8_t* p, size_t n, bool* grain = nullptr) {
    Bits b(p, n);
    const std::vector<uint8_t>& d = b.bytes();
    size_t end = d.size(), at = 0;
    while (end > 0 && !d[end - 1]) --end;
    if (end > 0 && d[end - 1] == 0x80) --end;
    bool own = true;
    while (at < end) {
        size_t type = 0, size = 0;
        for (size_t* v : {&type, &size}) {
            for (; at < end && d[at] == 255; ++at) *v += 255;
            if (at == end) return false;
            *v += d[at++];
        }
        if (size > end - at) return false;
        const uint8_t* m = d.data() + at;
        const bool captions = type == 4 && size > 8 && m[0] == 0xb5 && !m[1] && m[2] == 0x31 && m[3] == 'G' && m[4] == 'A' &&
                              m[5] == '9' && m[6] == '4' && m[7] == 3;
        own = own && (type == 1 || type == 5 || captions);
        // (its own kind of message, or AOM's in one of the registered ones)
        if (grain && (type == 19 || (type == 4 && size > 2 && m[0] == 0xb5 && m[1] == 0x58 && m[2] == 0x90))) *grain = true;
        at += size;
    }
    return own;
}

// The next start code (00 00 01) from `at` on; `size` when there is none.
size_t startCode(const uint8_t* d, size_t size, size_t at) {
    for (; at + 3 <= size; ++at) {
        if (d[at + 2] > 1) at += 2;
        else if (!d[at] && !d[at + 1] && d[at + 2] == 1) return at;
    }
    return size;
}
}  // namespace

PacketUse::PacketUse(const AVCodecParameters* par) {
    if (!par) return;
    const uint8_t* x = par->extradata;
    const size_t n = x && par->extradata_size > 0 ? size_t(par->extradata_size) : 0;
    if (par->codec_id == AV_CODEC_ID_MPEG2VIDEO) {
        kind_ = Kind::Mpeg2;
    } else if (par->codec_id == AV_CODEC_ID_H264) {
        kind_ = Kind::H264;
        if (n >= 7 && x[0] == 1) {  // (avcC)
            lengthSize_ = (x[4] & 3) + 1;
            size_t at = 6;
            for (int left = x[5] & 31; left > 0 && at + 2 <= n; --left) {
                const size_t len = size_t(x[at]) << 8 | x[at + 1];
                at += 2;
                if (len > n - at) break;
                parameterSets(x + at, len);
                at += len;
            }
        } else {
            eachNal(x, n, [this](const uint8_t* d, size_t s) { return parameterSets(d, s), true; });
        }
    } else if (par->codec_id == AV_CODEC_ID_HEVC) {
        kind_ = Kind::Hevc;
        if (n >= 23 && x[0] == 1) {  // (hvcC)
            lengthSize_ = (x[21] & 3) + 1;
            size_t at = 23;
            for (int arrays = x[22]; arrays > 0 && at + 3 <= n; --arrays) {
                int units = x[at + 1] << 8 | x[at + 2];
                at += 3;
                for (; units > 0 && at + 2 <= n; --units) {
                    const size_t len = size_t(x[at]) << 8 | x[at + 1];
                    at += 2;
                    if (len > n - at) return;
                    parameterSets(x + at, len);
                    at += len;
                }
            }
        } else {
            eachNal(x, n, [this](const uint8_t* d, size_t s) { return parameterSets(d, s), true; });
        }
    }
}

template <class F>
bool PacketUse::eachNal(const uint8_t* data, size_t size, F&& f) const {
    if (!data || !size) return false;
    if (lengthSize_ > 0) {
        for (size_t at = 0; at < size;) {
            if (size - at < size_t(lengthSize_)) return false;
            size_t len = 0;
            for (int i = 0; i < lengthSize_; ++i) len = len << 8 | data[at + size_t(i)];
            at += size_t(lengthSize_);
            if (!len || len > size - at) return false;
            if (!f(data + at, len)) return false;
            at += len;
        }
        return true;
    }
    size_t at = startCode(data, size, 0);
    if (at == size) return false;
    while (at < size) {
        const size_t from = at + 3, next = startCode(data, size, from);
        size_t to = next;
        while (to > from && !data[to - 1]) --to;  // (zeros before the next start code are not the unit's)
        if (to > from && !f(data + from, to - from)) return false;
        at = next;
    }
    return true;
}

void PacketUse::parameterSets(const uint8_t* d, size_t size) {
    if (kind_ == Kind::H264 && size > 4 && (d[0] & 31) == 7) {
        const bool plain = plainlyOrdered(d + 1, size - 1);
        wholeFrames_ = plain && (!seenSet_ || wholeFrames_);
        seenSet_ = true;
    } else if (kind_ == Kind::Hevc && size > 3 && ((d[0] >> 1) & 63) == 33) {
        // sps_max_sub_layers_minus1, after the parameter set's 4-bit video parameter set id
        topLayer_ = std::max(topLayer_, (d[2] >> 1) & 7);
    }
}

bool PacketUse::nalUnused(const uint8_t* d, size_t size, bool& picture) {
    if (kind_ == Kind::H264) {
        const int type = d[0] & 31;
        if (type == 1) {
            picture = true;
            return !(d[0] >> 5 & 3);  // nal_ref_idc
        }
        // (delimiters and filler can go with it, and remarks about it alone)
        return type == 9 || type == 12 || (type == 6 && ownRemarksOnly(d + 1, size - 1));
    }
    if (size < 2) return false;
    const int type = (d[0] >> 1) & 63, layer = (d[0] & 1) << 5 | d[1] >> 3, temporal = (d[1] & 7) - 1;
    if (layer || temporal < 0) return false;
    // The even types to 14 are not used by pictures of their own temporal layer; those above it could still use them.
    if (type <= 14) {
        picture = true;
        return !(type & 1) && temporal == topLayer_;
    }
    return type == 35 || type == 38 || type == 40 || (type == 39 && ownRemarksOnly(d + 2, size - 2, &grain_));
}

bool PacketUse::unused(const uint8_t* data, size_t size) {
    if (kind_ == Kind::None || !data || !size) return false;
    if (kind_ == Kind::Mpeg2) {
        // One frame picture of type B, without a sequence or group header before it.
        int pictures = 0;
        bool frame = false;
        for (size_t at = startCode(data, size, 0); at < size; at = startCode(data, size, at + 3)) {
            if (at + 4 > size) return false;
            const uint8_t code = data[at + 3];
            if (code >= 1 && code <= 0xaf) {
                // (the slices follow the headers; a second field's header would come after the first one's)
                if (pictures != 1 || !frame) return false;
                continue;
            }
            if (code == 0) {
                if (++pictures > 1 || at + 6 > size || (data[at + 5] >> 3 & 7) != 3) return false;
            } else if (code == 0xb5) {
                // Its coding extension alone: quantiser matrices would hold for later pictures.
                if (at + 7 > size || data[at + 4] >> 4 != 8) return false;
                frame = (data[at + 6] & 3) == 3;  // picture_structure
            } else if (code != 0xb2) {
                return false;
            }
        }
        return pictures == 1 && frame;
    }
    bool picture = false, unused = true;
    // (all of it is read, for a parameter set further on)
    const bool whole = eachNal(data, size, [&](const uint8_t* d, size_t n) {
        parameterSets(d, n);
        unused = nalUnused(d, n, picture) && unused;
        return true;
    });
    // FFmpeg keeps an HEVC stream's film grain in one of its decoding threads: which pictures get it depends on how many
    // were decoded before.
    if (grain_) kind_ = Kind::None;
    return kind_ != Kind::None && whole && picture && unused && (kind_ != Kind::H264 || (seenSet_ && wholeFrames_));
}

}  // namespace montage
