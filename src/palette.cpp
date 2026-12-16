#include "palette.hpp"

#include <algorithm>
#include <limits>
#include <vector>

// Exact Commodiesel 256-colour palette. Index 0x00 is transparent; every
// other entry is opaque ARGB8888. Keeping this as a compile-time table avoids
// parsing text at emulator startup and guarantees byte-for-byte colour mapping.
const std::array<std::uint32_t, 256> kPaletteARGB = {{
    0x00000000u,  // 0x00 = 0, 0, 0,
    0xFF1A1A1Au,  // 0x01 = 26, 26, 26,
    0xFF222222u,  // 0x02 = 34, 34, 34,
    0xFF333333u,  // 0x03 = 51, 51, 51,
    0xFF444444u,  // 0x04 = 68, 68, 68,
    0xFF555555u,  // 0x05 = 85, 85, 85,
    0xFF666666u,  // 0x06 = 102, 102, 102,
    0xFF777777u,  // 0x07 = 119, 119, 119,
    0xFF888888u,  // 0x08 = 136, 136, 136,
    0xFF999999u,  // 0x09 = 153, 153, 153,
    0xFFAAAAAAu,  // 0x0A = 170, 170, 170,
    0xFFBBBBBBu,  // 0x0B = 187, 187, 187,
    0xFFD0D0D0u,  // 0x0C = 208, 208, 208,
    0xFFDDDDDDu,  // 0x0D = 221, 221, 221,
    0xFFEEEEEEu,  // 0x0E = 238, 238, 238,
    0xFFFFFFFFu,  // 0x0F = 255, 255, 255,
    0xFF242424u,  // 0x10 = 36, 36, 36,
    0xFF404040u,  // 0x11 = 64, 64, 64,
    0xFF606060u,  // 0x12 = 96, 96, 96,
    0xFF808080u,  // 0x13 = 128, 128, 128,
    0xFF262626u,  // 0x14 = 38, 38, 38,
    0xFF454545u,  // 0x15 = 69, 69, 69,
    0xFF656565u,  // 0x16 = 101, 101, 101,
    0xFF858585u,  // 0x17 = 133, 133, 133,
    0xFF2D2D2Du,  // 0x18 = 45, 45, 45,
    0xFF4D4D4Du,  // 0x19 = 77, 77, 77,
    0xFF6D6D6Du,  // 0x1A = 109, 109, 109,
    0xFFA2A2A2u,  // 0x1B = 162, 162, 162,
    0xFF333333u,  // 0x1C = 51, 51, 51,
    0xFF535353u,  // 0x1D = 83, 83, 83,
    0xFF737373u,  // 0x1E = 115, 115, 115,
    0xFF939393u,  // 0x1F = 147, 147, 147,
    0xFFFF1A1Au,  // 0x20 = 255, 26, 26,
    0xFFFF4D4Du,  // 0x21 = 255, 77, 77,
    0xFFFF8080u,  // 0x22 = 255, 128, 128,
    0xFFFFB3B3u,  // 0x23 = 255, 179, 179,
    0xFFB31717u,  // 0x24 = 179, 23, 23,
    0xFFCC4545u,  // 0x25 = 204, 69, 69,
    0xFFE67474u,  // 0x26 = 230, 116, 116,
    0xFFFFA2A2u,  // 0x27 = 255, 162, 162,
    0xFF801515u,  // 0x28 = 128, 21, 21,
    0xFF993D3Du,  // 0x29 = 153, 61, 61,
    0xFFB36262u,  // 0x2A = 179, 98, 98,
    0xFFCC8686u,  // 0x2B = 204, 134, 134,
    0xFF4D1313u,  // 0x2C = 77, 19, 19,
    0xFF663333u,  // 0x2D = 102, 51, 51,
    0xFF805353u,  // 0x2E = 128, 83, 83,
    0xFF997373u,  // 0x2F = 153, 115, 115,
    0xFFFF731Au,  // 0x30 = 255, 115, 26,
    0xFFFF8F4Du,  // 0x31 = 255, 143, 77,
    0xFFFFAB80u,  // 0x32 = 255, 171, 128,
    0xFFFFC8B3u,  // 0x33 = 255, 200, 179,
    0xFFB35A17u,  // 0x34 = 179, 90, 23,
    0xFFCC7445u,  // 0x35 = 204, 116, 69,
    0xFFE68F74u,  // 0x36 = 230, 143, 116,
    0xFFFFABA2u,  // 0x37 = 255, 171, 162,
    0xFF804015u,  // 0x38 = 128, 64, 21,
    0xFF995B3Du,  // 0x39 = 153, 91, 61,
    0xFFB37662u,  // 0x3A = 179, 118, 98,
    0xFFCC9286u,  // 0x3B = 204, 146, 134,
    0xFF4D2D13u,  // 0x3C = 77, 45, 19,
    0xFF664433u,  // 0x3D = 102, 68, 51,
    0xFF805E53u,  // 0x3E = 128, 94, 83,
    0xFF997873u,  // 0x3F = 153, 120, 115,
    0xFFFFB31Au,  // 0x40 = 255, 179, 26,
    0xFFFFC24Du,  // 0x41 = 255, 194, 77,
    0xFFFFD180u,  // 0x42 = 255, 209, 128,
    0xFFFFE1B3u,  // 0x43 = 255, 225, 179,
    0xFFB38617u,  // 0x44 = 179, 134, 23,
    0xFFCCA345u,  // 0x45 = 204, 163, 69,
    0xFFE6BF74u,  // 0x46 = 230, 191, 116,
    0xFFFFDBA2u,  // 0x47 = 255, 219, 162,
    0xFF806015u,  // 0x48 = 128, 96, 21,
    0xFF99753Du,  // 0x49 = 153, 117, 61,
    0xFFB38A62u,  // 0x4A = 179, 138, 98,
    0xFFCCA086u,  // 0x4B = 204, 160, 134,
    0xFF4D4613u,  // 0x4C = 77, 70, 19,
    0xFF665B33u,  // 0x4D = 102, 91, 51,
    0xFF806F53u,  // 0x4E = 128, 111, 83,
    0xFF998473u,  // 0x4F = 153, 132, 115,
    0xFFFFFF1Au,  // 0x50 = 255, 255, 26,
    0xFFFFFF4Du,  // 0x51 = 255, 255, 77,
    0xFFFFFF80u,  // 0x52 = 255, 255, 128,
    0xFFFFFFB3u,  // 0x53 = 255, 255, 179,
    0xFFB3B317u,  // 0x54 = 179, 179, 23,
    0xFFCCCC45u,  // 0x55 = 204, 204, 69,
    0xFFE6E674u,  // 0x56 = 230, 230, 116,
    0xFFFFFFA2u,  // 0x57 = 255, 255, 162,
    0xFF808015u,  // 0x58 = 128, 128, 21,
    0xFF99993Du,  // 0x59 = 153, 153, 61,
    0xFFB3B362u,  // 0x5A = 179, 179, 98,
    0xFFCCCC86u,  // 0x5B = 204, 204, 134,
    0xFF4D4D13u,  // 0x5C = 77, 77, 19,
    0xFF666633u,  // 0x5D = 102, 102, 51,
    0xFF808053u,  // 0x5E = 128, 128, 83,
    0xFF999973u,  // 0x5F = 153, 153, 115,
    0xFF99FF1Au,  // 0x60 = 153, 255, 26,
    0xFFB3FF4Du,  // 0x61 = 179, 255, 77,
    0xFFCCFF80u,  // 0x62 = 204, 255, 128,
    0xFFE6FFB3u,  // 0x63 = 230, 255, 179,
    0xFF7CB317u,  // 0x64 = 124, 179, 23,
    0xFF93CC45u,  // 0x65 = 147, 204, 69,
    0xFFAAE674u,  // 0x66 = 170, 230, 116,
    0xFFC2FFA2u,  // 0x67 = 194, 255, 162,
    0xFF588015u,  // 0x68 = 88, 128, 21,
    0xFF70993Du,  // 0x69 = 112, 153, 61,
    0xFF88B362u,  // 0x6A = 136, 179, 98,
    0xFFA0CC86u,  // 0x6B = 160, 204, 134,
    0xFF3A4D13u,  // 0x6C = 58, 77, 19,
    0xFF4F6633u,  // 0x6D = 79, 102, 51,
    0xFF658053u,  // 0x6E = 101, 128, 83,
    0xFF7A9973u,  // 0x6F = 122, 153, 115,
    0xFF33FF1Au,  // 0x70 = 51, 255, 26,
    0xFF5CFF4Du,  // 0x71 = 92, 255, 77,
    0xFF85FF80u,  // 0x72 = 133, 255, 128,
    0xFFAFFFB3u,  // 0x73 = 175, 255, 179,
    0xFF2AB317u,  // 0x74 = 42, 179, 23,
    0xFF4CCC45u,  // 0x75 = 76, 204, 69,
    0xFF6FE674u,  // 0x76 = 111, 230, 116,
    0xFF91FFA2u,  // 0x77 = 145, 255, 162,
    0xFF208015u,  // 0x78 = 32, 128, 21,
    0xFF40993Du,  // 0x79 = 64, 153, 61,
    0xFF60B362u,  // 0x7A = 96, 179, 98,
    0xFF80CC86u,  // 0x7B = 128, 204, 134,
    0xFF1A4D13u,  // 0x7C = 26, 77, 19,
    0xFF336633u,  // 0x7D = 51, 102, 51,
    0xFF4D8053u,  // 0x7E = 77, 128, 83,
    0xFF669973u,  // 0x7F = 102, 153, 115,
    0xFF1AFF9Cu,  // 0x80 = 26, 255, 156,
    0xFF4DFFB0u,  // 0x81 = 77, 255, 176,
    0xFF80FFC5u,  // 0x82 = 128, 255, 197,
    0xFFB3FFDAu,  // 0x83 = 179, 255, 218,
    0xFF17B37Eu,  // 0x84 = 23, 179, 126,
    0xFF45CC98u,  // 0x85 = 69, 204, 152,
    0xFF74E6B2u,  // 0x86 = 116, 230, 178,
    0xFFA2FFCBu,  // 0x87 = 162, 255, 203,
    0xFF15805Fu,  // 0x88 = 21, 128, 95,
    0xFF3D9977u,  // 0x89 = 61, 153, 119,
    0xFF62B38Fu,  // 0x8A = 98, 179, 143,
    0xFF86CCA7u,  // 0x8B = 134, 204, 167,
    0xFF134D3Du,  // 0x8C = 19, 77, 61,
    0xFF336655u,  // 0x8D = 51, 102, 85,
    0xFF53806Eu,  // 0x8E = 83, 128, 110,
    0xFF739986u,  // 0x8F = 115, 153, 134,
    0xFF1AE6FFu,  // 0x90 = 26, 230, 255,
    0xFF4DEDFFu,  // 0x91 = 77, 237, 255,
    0xFF80F5FFu,  // 0x92 = 128, 245, 255,
    0xFFB3FBFFu,  // 0x93 = 179, 251, 255,
    0xFF17A0B3u,  // 0x94 = 23, 160, 179,
    0xFF45B9CCu,  // 0x95 = 69, 185, 204,
    0xFF74D2E6u,  // 0x96 = 116, 210, 230,
    0xFFA2EBFFu,  // 0x97 = 162, 235, 255,
    0xFF157080u,  // 0x98 = 21, 112, 128,
    0xFF3D8699u,  // 0x99 = 61, 134, 153,
    0xFF629EB3u,  // 0x9A = 98, 158, 179,
    0xFF86B7CCu,  // 0x9B = 134, 183, 204,
    0xFF13474Du,  // 0x9C = 19, 71, 77,
    0xFF335F66u,  // 0x9D = 51, 95, 102,
    0xFF537780u,  // 0x9E = 83, 119, 128,
    0xFF738F99u,  // 0x9F = 115, 143, 153,
    0xFF1A8FE6u,  // 0xA0 = 26, 143, 230,
    0xFF4DA7EDu,  // 0xA1 = 77, 167, 237,
    0xFF80BFF5u,  // 0xA2 = 128, 191, 245,
    0xFFB3D8FBu,  // 0xA3 = 179, 216, 251,
    0xFF176CA7u,  // 0xA4 = 23, 108, 167,
    0xFF4587C0u,  // 0xA5 = 69, 135, 192,
    0xFF74A1D8u,  // 0xA6 = 116, 161, 216,
    0xFFA2BCEFu,  // 0xA7 = 162, 188, 239,
    0xFF154B80u,  // 0xA8 = 21, 75, 128,
    0xFF3D6399u,  // 0xA9 = 61, 99, 153,
    0xFF627CB3u,  // 0xAA = 98, 124, 179,
    0xFF8694CCu,  // 0xAB = 134, 148, 204,
    0xFF13324Du,  // 0xAC = 19, 50, 77,
    0xFF334966u,  // 0xAD = 51, 73, 102,
    0xFF536180u,  // 0xAE = 83, 97, 128,
    0xFF737999u,  // 0xAF = 115, 121, 153,
    0xFF1A33FFu,  // 0xB0 = 26, 51, 255,
    0xFF4D5CFFu,  // 0xB1 = 77, 92, 255,
    0xFF8085FFu,  // 0xB2 = 128, 133, 255,
    0xFFB3AFFFu,  // 0xB3 = 179, 175, 255,
    0xFF172AB3u,  // 0xB4 = 23, 42, 179,
    0xFF454CCCu,  // 0xB5 = 69, 76, 204,
    0xFF746FE6u,  // 0xB6 = 116, 111, 230,
    0xFFA291FFu,  // 0xB7 = 162, 145, 255,
    0xFF152080u,  // 0xB8 = 21, 32, 128,
    0xFF3D4099u,  // 0xB9 = 61, 64, 153,
    0xFF6260B3u,  // 0xBA = 98, 96, 179,
    0xFF8680CCu,  // 0xBB = 134, 128, 204,
    0xFF131A4Du,  // 0xBC = 19, 26, 77,
    0xFF333366u,  // 0xBD = 51, 51, 102,
    0xFF534D80u,  // 0xBE = 83, 77, 128,
    0xFF736699u,  // 0xBF = 115, 102, 153,
    0xFF731AFFu,  // 0xC0 = 115, 26, 255,
    0xFF8F4DFFu,  // 0xC1 = 143, 77, 255,
    0xFFAB80FFu,  // 0xC2 = 171, 128, 255,
    0xFFC8B3FFu,  // 0xC3 = 200, 179, 255,
    0xFF5A17B3u,  // 0xC4 = 90, 23, 179,
    0xFF7445CCu,  // 0xC5 = 116, 69, 204,
    0xFF8F74E6u,  // 0xC6 = 143, 116, 230,
    0xFFABA2FFu,  // 0xC7 = 171, 162, 255,
    0xFF401580u,  // 0xC8 = 64, 21, 128,
    0xFF5B3D99u,  // 0xC9 = 91, 61, 153,
    0xFF7662B3u,  // 0xCA = 118, 98, 179,
    0xFF9286CCu,  // 0xCB = 146, 134, 204,
    0xFF2D134Du,  // 0xCC = 45, 19, 77,
    0xFF443366u,  // 0xCD = 68, 51, 102,
    0xFF5E5380u,  // 0xCE = 94, 83, 128,
    0xFF787399u,  // 0xCF = 120, 115, 153,
    0xFFB31AFFu,  // 0xD0 = 179, 26, 255,
    0xFFC24DFFu,  // 0xD1 = 194, 77, 255,
    0xFFD180FFu,  // 0xD2 = 209, 128, 255,
    0xFFE1B3FFu,  // 0xD3 = 225, 179, 255,
    0xFF8617B3u,  // 0xD4 = 134, 23, 179,
    0xFFA345CCu,  // 0xD5 = 163, 69, 204,
    0xFFBF74E6u,  // 0xD6 = 191, 116, 230,
    0xFFDBA2FFu,  // 0xD7 = 219, 162, 255,
    0xFF601580u,  // 0xD8 = 96, 21, 128,
    0xFF753D99u,  // 0xD9 = 117, 61, 153,
    0xFF8A62B3u,  // 0xDA = 138, 98, 179,
    0xFFA086CCu,  // 0xDB = 160, 134, 204,
    0xFF46134Du,  // 0xDC = 70, 19, 77,
    0xFF5B3366u,  // 0xDD = 91, 51, 102,
    0xFF6F5380u,  // 0xDE = 111, 83, 128,
    0xFF847399u,  // 0xDF = 132, 115, 153,
    0xFFFF1A99u,  // 0xE0 = 255, 26, 153,
    0xFFFF4DB3u,  // 0xE1 = 255, 77, 179,
    0xFFFF80CCu,  // 0xE2 = 255, 128, 204,
    0xFFFFB3E6u,  // 0xE3 = 255, 179, 230,
    0xFFB3177Cu,  // 0xE4 = 179, 23, 124,
    0xFFCC4593u,  // 0xE5 = 204, 69, 147,
    0xFFE674AAu,  // 0xE6 = 230, 116, 170,
    0xFFFFA2C2u,  // 0xE7 = 255, 162, 194,
    0xFF801558u,  // 0xE8 = 128, 21, 88,
    0xFF993D70u,  // 0xE9 = 153, 61, 112,
    0xFFB36288u,  // 0xEA = 179, 98, 136,
    0xFFCC86A0u,  // 0xEB = 204, 134, 160,
    0xFF4D133Au,  // 0xEC = 77, 19, 58,
    0xFF66334Fu,  // 0xED = 102, 51, 79,
    0xFF805365u,  // 0xEE = 128, 83, 101,
    0xFF99737Au,  // 0xEF = 153, 115, 122,
    0xFFCC1A1Au,  // 0xF0 = 204, 26, 26,
    0xFFD64D4Du,  // 0xF1 = 214, 77, 77,
    0xFFE08080u,  // 0xF2 = 224, 128, 128,
    0xFFEBB3B3u,  // 0xF3 = 235, 179, 179,
    0xFF991717u,  // 0xF4 = 153, 23, 23,
    0xFFB04545u,  // 0xF5 = 176, 69, 69,
    0xFFC67474u,  // 0xF6 = 198, 116, 116,
    0xFFDDA2A2u,  // 0xF7 = 221, 162, 162,
    0xFF661515u,  // 0xF8 = 102, 21, 21,
    0xFF7D3D3Du,  // 0xF9 = 125, 61, 61,
    0xFF936262u,  // 0xFA = 147, 98, 98,
    0xFFAA8686u,  // 0xFB = 170, 134, 134,
    0xFF361313u,  // 0xFC = 54, 19, 19,
    0xFF4D3333u,  // 0xFD = 77, 51, 51,
    0xFF635353u,  // 0xFE = 99, 83, 83,
    0xFF7A7373u,  // 0xFF = 122, 115, 115
}};

namespace {
struct PalettePoint {
    int channel[3]{};
    std::uint8_t index{1};
};

struct PaletteNode {
    PalettePoint point{};
    int axis{0};
    int left{-1};
    int right{-1};
};

class PaletteKdTree {
public:
    PaletteKdTree() {
        std::vector<PalettePoint> points;
        points.reserve(255);
        for (int i = 1; i < 256; ++i) {
            const std::uint32_t argb = kPaletteARGB[static_cast<std::size_t>(i)];
            points.push_back(PalettePoint{{static_cast<int>((argb >> 16) & 0xFFu),
                                           static_cast<int>((argb >> 8) & 0xFFu),
                                           static_cast<int>(argb & 0xFFu)},
                                          static_cast<std::uint8_t>(i)});
        }
        nodes_.reserve(points.size());
        root_ = Build(points, 0, static_cast<int>(points.size()), 0);
    }

    std::uint8_t Nearest(int r, int g, int b) const {
        const int target[3]{r, g, b};
        int bestDistance = (std::numeric_limits<int>::max)();
        std::uint8_t bestIndex = 1;
        Search(root_, target, bestDistance, bestIndex);
        return bestIndex;
    }

private:
    int Build(std::vector<PalettePoint>& points, int begin, int end, int depth) {
        if (begin >= end) return -1;
        const int axis = depth % 3;
        const int mid = begin + (end - begin) / 2;
        std::nth_element(points.begin() + begin, points.begin() + mid, points.begin() + end,
                         [axis](const PalettePoint& a, const PalettePoint& b) {
                             if (a.channel[axis] != b.channel[axis]) return a.channel[axis] < b.channel[axis];
                             return a.index < b.index;
                         });
        const int nodeIndex = static_cast<int>(nodes_.size());
        nodes_.push_back(PaletteNode{});
        nodes_[nodeIndex].point = points[mid];
        nodes_[nodeIndex].axis = axis;
        nodes_[nodeIndex].left = Build(points, begin, mid, depth + 1);
        nodes_[nodeIndex].right = Build(points, mid + 1, end, depth + 1);
        return nodeIndex;
    }

    void Search(int nodeIndex, const int target[3], int& bestDistance, std::uint8_t& bestIndex) const {
        if (nodeIndex < 0) return;
        const PaletteNode& node = nodes_[static_cast<std::size_t>(nodeIndex)];
        const int dr = target[0] - node.point.channel[0];
        const int dg = target[1] - node.point.channel[1];
        const int db = target[2] - node.point.channel[2];
        const int distance = dr * dr + dg * dg + db * db;
        if (distance < bestDistance || (distance == bestDistance && node.point.index < bestIndex)) {
            bestDistance = distance;
            bestIndex = node.point.index;
        }

        const int delta = target[node.axis] - node.point.channel[node.axis];
        const int nearChild = delta < 0 ? node.left : node.right;
        const int farChild = delta < 0 ? node.right : node.left;
        Search(nearChild, target, bestDistance, bestIndex);
        if (delta * delta <= bestDistance) Search(farChild, target, bestDistance, bestIndex);
    }

    std::vector<PaletteNode> nodes_;
    int root_{-1};
};
}  // namespace

std::uint8_t ClosestPaletteIndex(std::uint8_t r, std::uint8_t g, std::uint8_t b) {
    static const PaletteKdTree tree;
    return tree.Nearest(static_cast<int>(r), static_cast<int>(g), static_cast<int>(b));
}
