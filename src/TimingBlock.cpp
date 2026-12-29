#include "TimingBlock.h"

#include "DigitRead.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include <QDateTime>
#include <QPainter>
#include <QPolygonF>
#include <QTimeZone>
#include <QTransform>

namespace {
//================================================================================
int grayEncode(int value) {
    return value ^ (value >> 1);
}

//================================================================================
int grayDecode(int bits) {
    int value = bits;
    value ^= value >> 1;
    value ^= value >> 2;
    value ^= value >> 4;
    value ^= value >> 8;
    return value;
}

//================================================================================
void mapCell(int col, int row, int rotation, bool mirror, int* imageCol, int* imageRow) {
    if (mirror) {
        col = kTimingGridCols - 1 - col;
    }
    switch (rotation & 3) {
    case 0:
        *imageCol = col;
        *imageRow = row;
        break;
    case 1:
        *imageCol = kTimingGridRows - 1 - row;
        *imageRow = col;
        break;
    case 2:
        *imageCol = kTimingGridCols - 1 - col;
        *imageRow = kTimingGridRows - 1 - row;
        break;
    default:
        *imageCol = row;
        *imageRow = kTimingGridCols - 1 - col;
        break;
    }
}

//================================================================================
struct View {
    const uchar* bits = nullptr;
    int width = 0;
    int height = 0;
    int stride = 0;
    int threshold = 128;
    // A filmed screen can be a couple of degrees off square. Sample as if the
    // view were turned back by this angle around the pivot. Zero leaves every
    // pixel where it is.
    double radians = 0;
    int pivotX = 0;
    int pivotY = 0;

//================================================================================
    int at(int x, int y) const {
        if (radians != 0) {
            const double dx = static_cast<double>(x - pivotX);
            const double dy = static_cast<double>(y - pivotY);
            const double cosine = std::cos(radians);
            const double sine = std::sin(radians);
            x = static_cast<int>(std::lround(pivotX + dx * cosine - dy * sine));
            y = static_cast<int>(std::lround(pivotY + dx * sine + dy * cosine));
        }
        if (x < 0 || y < 0 || x >= width || y >= height) {
            return 0;
        }
        return bits[y * stride + x];
    }
};

//================================================================================
struct GridMap {
    int boxCols = kTimingGridCols;
    int boxRows = kTimingGridRows;
    int frameCol[18] = {};
    int frameRow[18] = {};
    bool frameWhite[18] = {};
    int frameCount = 0;
    int quick[4] = {};
    int dataCol[12] = {};
    int dataRow[12] = {};
};

//================================================================================
GridMap makeMap(int rotation, bool mirror) {
    GridMap map;
    map.boxCols = (rotation & 1) != 0 ? kTimingGridRows : kTimingGridCols;
    map.boxRows = (rotation & 1) != 0 ? kTimingGridCols : kTimingGridRows;
    for (int row = 0; row < kTimingGridRows; ++row) {
        for (int col = 0; col < kTimingGridCols; ++col) {
            const bool frame = col == 0 || row == 0 || col == kTimingGridCols - 1 || row == kTimingGridRows - 1;
            if (frame == false) {
                continue;
            }
            int imageCol = 0;
            int imageRow = 0;
            mapCell(col, row, rotation, mirror, &imageCol, &imageRow);
            map.frameCol[map.frameCount] = imageCol;
            map.frameRow[map.frameCount] = imageRow;
            map.frameWhite[map.frameCount] = (col == 0 && row == 0) == false;
            ++map.frameCount;
        }
    }
    int data = 0;
    for (int row = 0; row < 4; ++row) {
        for (int col = 0; col < 3; ++col) {
            mapCell(col + 1, row + 1, rotation, mirror, &map.dataCol[data], &map.dataRow[data]);
            ++data;
        }
    }
    // The four frame cells nearest the top-left of this orientation. They stay
    // inside the right square when the cell size is only close.
    int order[18];
    for (int index = 0; index < map.frameCount; ++index) {
        order[index] = index;
    }
    std::sort(order, order + map.frameCount, [&](int left, int right) {
        const int leftKey = map.frameCol[left] + map.frameRow[left];
        const int rightKey = map.frameCol[right] + map.frameRow[right];
        return leftKey < rightKey;
    });
    for (int probe = 0; probe < 4; ++probe) {
        map.quick[probe] = order[probe];
    }
    return map;
}

//================================================================================
int cellCenter(int origin, int index, int cell) {
    return origin + index * cell + cell / 2;
}

//================================================================================
// The white frame is painted on the outer edge of each border cell. A photo
// makes that bar thinner than half a cell, so the cell centre can fall in the
// black gap. Sample the outer edge instead.
void framePoint(int originX, int originY, int col, int row, int boxCols, int boxRows, int cell, int* x, int* y) {
    const int inset = std::max(1, cell / 5);
    *x = cellCenter(originX, col, cell);
    *y = cellCenter(originY, row, cell);
    if (row == 0) {
        *y = originY + inset;
    } else if (row == boxRows - 1) {
        *y = originY + row * cell + cell - 1 - inset;
    }
    if (col == 0) {
        *x = originX + inset;
    } else if (col == boxCols - 1) {
        *x = originX + col * cell + cell - 1 - inset;
    }
}

//================================================================================
bool quickProbe(const View& view, const GridMap& map, int originX, int originY, int cell) {
    for (int probe = 0; probe < 4; ++probe) {
        const int index = map.quick[probe];
        int sampleX = 0;
        int sampleY = 0;
        framePoint(originX, originY, map.frameCol[index], map.frameRow[index], map.boxCols, map.boxRows, cell,
                   &sampleX, &sampleY);
        const int lum = view.at(sampleX, sampleY);
        const bool white = lum > view.threshold;
        if (white != map.frameWhite[index]) {
            return false;
        }
    }
    return true;
}

//================================================================================
struct Match {
    int value = -1;
    int contrast = 0;
    int edges = 0;
    QRect bounds;
};

//================================================================================
std::optional<Match> tryMatch(const View& view, const GridMap& map, int originX, int originY, int cell) {
    if (cell < 3) {
        return std::nullopt;
    }
    if (originX < 0 || originY < 0) {
        return std::nullopt;
    }
    if (originX + map.boxCols * cell > view.width || originY + map.boxRows * cell > view.height) {
        return std::nullopt;
    }
    int whiteSum = 0;
    int whiteCount = 0;
    int blackSum = 0;
    for (int index = 0; index < map.frameCount; ++index) {
        int sampleX = 0;
        int sampleY = 0;
        framePoint(originX, originY, map.frameCol[index], map.frameRow[index], map.boxCols, map.boxRows, cell,
                   &sampleX, &sampleY);
        const int lum = view.at(sampleX, sampleY);
        const bool white = lum > view.threshold;
        if (white != map.frameWhite[index]) {
            return std::nullopt;
        }
        if (map.frameWhite[index]) {
            whiteSum += lum;
            ++whiteCount;
        } else {
            blackSum += lum;
        }
    }
    const int contrast = whiteCount == 0 ? 0 : whiteSum / whiteCount - blackSum;
    if (contrast < 40) {
        return std::nullopt;
    }
    // Sample solid frame, not the outer pixel a photo blurs. The pixel just
    // outside the box has to be much darker. A box shifted inward compares two
    // white pixels here and is rejected.
    const int into = std::max(1, std::min(3, cell / 4));
    const int midX = originX + map.boxCols * cell / 2;
    const int midY = originY + map.boxRows * cell / 2;
    const int lastX = originX + map.boxCols * cell - 1;
    const int lastY = originY + map.boxRows * cell - 1;
    const int edge[4][4] = {
            {midX, originY + into, midX, originY - 1},
            {midX, lastY - into, midX, lastY + 1},
            {originX + into, midY, originX - 1, midY},
            {lastX - into, midY, lastX + 1, midY},
    };
    int edgeScore = 0;
    for (const auto& side : edge) {
        if (view.at(side[0], side[1]) - view.at(side[2], side[3]) >= 80) {
            ++edgeScore;
        }
    }

    int bits = 0;
    int ambiguous = 0;
    const int band = std::max(8, contrast / 6);
    for (int index = 0; index < 12; ++index) {
        const int lum = view.at(cellCenter(originX, map.dataCol[index], cell),
                                cellCenter(originY, map.dataRow[index], cell));
        const int bit = 11 - index;
        if (lum <= view.threshold) {
            continue;
        }
        if (lum < view.threshold + band) {
            ambiguous |= 1 << bit;
            continue;
        }
        bits |= 1 << bit;
    }
    // Every data cell white is a bright blob such as a digit stroke, not a
    // reading. Only a box with four sharp sides is trusted to say so.
    if (bits == 0xFFF && edgeScore < 4) {
        return std::nullopt;
    }
    int value = -1;
    if (ambiguous == 0) {
        value = grayDecode(bits);
    } else if ((ambiguous & (ambiguous - 1)) == 0) {
        const int low = grayDecode(bits);
        const int high = grayDecode(bits ^ ambiguous);
        if (std::abs(low - high) == 1) {
            value = std::min(low, high);
        }
    }
    if (value < 0 || value >= kTimingModulus) {
        return std::nullopt;
    }
    Match match;
    match.value = value;
    match.contrast = contrast;
    match.edges = edgeScore;
    match.bounds = QRect(originX, originY, map.boxCols * cell, map.boxRows * cell);
    return match;
}

//================================================================================
int otsu(const View& view) {
    int hist[256] = {};
    for (int y = 0; y < view.height; ++y) {
        const uchar* row = view.bits + y * view.stride;
        for (int x = 0; x < view.width; ++x) {
            ++hist[row[x]];
        }
    }
    const int total = view.width * view.height;
    double sum = 0;
    for (int level = 0; level < 256; ++level) {
        sum += static_cast<double>(level) * hist[level];
    }
    double backgroundSum = 0;
    int background = 0;
    double best = -1;
    int threshold = 128;
    for (int level = 0; level < 256; ++level) {
        background += hist[level];
        if (background == 0) {
            continue;
        }
        const int foreground = total - background;
        if (foreground == 0) {
            break;
        }
        backgroundSum += static_cast<double>(level) * hist[level];
        const double backgroundMean = backgroundSum / background;
        const double foregroundMean = (sum - backgroundSum) / foreground;
        const double variance = background * static_cast<double>(foreground) * (backgroundMean - foregroundMean) *
                                (backgroundMean - foregroundMean);
        if (variance > best) {
            best = variance;
            threshold = level;
        }
    }
    return best <= 0 ? -1 : threshold;
}

//================================================================================
std::optional<Match> searchView(const View& view, bool deskew);

//================================================================================
// The axis-aligned search can miss a frame that is only a couple of degrees
// off square: one bar sample lands in the gap. Turn a crop around that weak
// box and keep the reading with the sharper sides. The sides of these photos
// stay straight within a pixel or two, so this is a turn, not a barrel or
// trapezoid warp.
std::optional<Match> searchTurned(const View& view, const Match& weak) {
    const int pad = std::max(8, std::min(weak.bounds.width(), weak.bounds.height()));
    const int left = std::max(0, weak.bounds.left() - pad);
    const int top = std::max(0, weak.bounds.top() - pad);
    const int right = std::min(view.width, weak.bounds.left() + weak.bounds.width() + pad);
    const int bottom = std::min(view.height, weak.bounds.top() + weak.bounds.height() + pad);
    if (right - left < kTimingGridCols * 3 || bottom - top < kTimingGridRows * 3) {
        return std::nullopt;
    }
    View crop = view;
    crop.bits = view.bits + top * view.stride + left;
    crop.width = right - left;
    crop.height = bottom - top;
    crop.pivotX = crop.width / 2;
    crop.pivotY = crop.height / 2;
    std::optional<Match> turned;
    for (const int degrees : {3, -3}) {
        crop.radians = degrees * 3.14159265358979323846 / 180.0;
        std::optional<Match> match = searchView(crop, false);
        if (match.has_value() == false) {
            continue;
        }
        match->bounds.translate(left, top);
        if (match->edges == 4 && match->contrast >= 140) {
            return match;
        }
        if (turned.has_value() == false || match->edges > turned->edges) {
            turned = match;
        }
    }
    return turned;
}

//================================================================================
std::optional<Match> searchView(const View& view, bool deskew) {
    if (view.threshold < 0 || view.width < kTimingGridCols * 3 || view.height < kTimingGridRows * 3) {
        return std::nullopt;
    }
    GridMap maps[8];
    for (int rotation = 0; rotation < 4; ++rotation) {
        maps[rotation] = makeMap(rotation, false);
        maps[4 + rotation] = makeMap(rotation, true);
    }
    std::optional<Match> best;
    bool ambiguous = false;
    // A screen photo is dimmer than a clean render, so the frame-to-notch
    // contrast lands under 200. Four sharp sides still mean the grid, and they
    // outrank a larger bright shape whose data cells are all white.
    const auto strong = [](const Match& match) { return match.edges == 4 && match.contrast >= 140; };
    auto consider = [&](const std::optional<Match>& match) {
        if (match.has_value() == false) {
            return;
        }
        // A few bright pixels can satisfy a 3-pixel cell. The real block is a
        // large fraction of a screen photo. A drawing that is only the block
        // still passes, because it fills its own picture.
        const int shortSide = std::min(match->bounds.width(), match->bounds.height());
        const int imageShort = std::min(view.width, view.height);
        if (shortSide * 16 < imageShort) {
            return;
        }
        const bool matchStrong = strong(*match);
        const bool bestStrong = best.has_value() && strong(*best);
        if (matchStrong == false && bestStrong) {
            return;
        }
        const int area = match->bounds.width() * match->bounds.height();
        const int bestArea = best.has_value() ? best->bounds.width() * best->bounds.height() : 0;
        const bool moreEdges = best.has_value() && match->edges > best->edges && match->contrast + 15 >= best->contrast;
        // A brighter frame beats a larger dim one. Digit strokes are big and faint.
        const bool brighter = best.has_value() && match->edges == best->edges && matchStrong == bestStrong &&
                              match->contrast > best->contrast + 15;
        if (best.has_value() == false || (matchStrong && bestStrong == false) || moreEdges || brighter ||
            (match->edges == best->edges && matchStrong == bestStrong && match->contrast + 15 >= best->contrast &&
             area > bestArea)) {
            best = match;
            ambiguous = false;
            return;
        }
        if (match->edges != best->edges || matchStrong != bestStrong || area * 6 / 5 < bestArea) {
            return;
        }
        if (match->value != best->value && match->contrast + 15 >= best->contrast) {
            // A tilted photo reads the same frame a few pixels apart. Those
            // boxes overlap, and throwing both away drops a block that is there.
            // A second shape that does not overlap still cancels the reading.
            const QRect overlap = best->bounds.intersected(match->bounds);
            const int smaller = std::min(area, bestArea);
            if (overlap.isEmpty() || smaller <= 0 || overlap.width() * overlap.height() * 2 < smaller) {
                ambiguous = true;
            }
        }
    };
    const auto foundEnough = [&]() {
        return best.has_value() && ambiguous == false && strong(*best);
    };
    for (const GridMap& map : maps) {
        if (view.width % map.boxCols == 0 && view.height == map.boxRows * (view.width / map.boxCols)) {
            consider(tryMatch(view, map, 0, 0, view.width / map.boxCols));
        }
    }
    if (foundEnough()) {
        return best;
    }
    // The frame's outer edge is a sharp step. Follow those edges instead of
    // trying every pixel, then test the few boxes that fit each edge.
    const auto propose = [&](int originX, int originY, int cell) {
        if (cell < 3 || originX < 0 || originY < 0 || foundEnough()) {
            return;
        }
        for (const GridMap& map : maps) {
            if (originX + map.boxCols * cell > view.width || originY + map.boxRows * cell > view.height) {
                continue;
            }
            if (quickProbe(view, map, originX, originY, cell) == false) {
                continue;
            }
            consider(tryMatch(view, map, originX, originY, cell));
            if (foundEnough()) {
                return;
            }
        }
    };
    const auto proposeRun = [&](int start, int across, int run, bool horizontal, bool boxStartsHere) {
        if (run < 16) {
            return;
        }
        // A slanted photo keeps the sharp step on one row for only part of
        // the side, so the run can be shorter than the side. Try cell sizes
        // from a fifth of the run to a little past it. Large cells step by a
        // few percent, which the frame sampling tolerates, so a camera frame
        // with cells over 100 pixels is searched as quickly as a small one.
        const int smallest = std::max(3, run / 5);
        const int largest = std::max(smallest, run + run / 5);
        for (int near = smallest; near <= largest; near += std::max(1, near / 32)) {
            for (const int notch : {0, near}) {
                const int along = start - notch;
                const int slides[] = {0, std::max(1, near / 4), near / 2, (3 * near) / 4};
                for (int slideIndex = 0; slideIndex < 4; ++slideIndex) {
                    const int slide = slides[slideIndex];
                    if (slideIndex > 0 && slide == slides[slideIndex - 1]) {
                        continue;
                    }
                    if (horizontal) {
                        const int originY = boxStartsHere ? across : across - kTimingGridRows * near;
                        // The sharp piece of a slanted side is not always the corner.
                        propose(along - slide, originY, near);
                        propose(along - slide, originY - slide, near);
                        propose(along - slide, originY + slide, near);
                        propose(along, boxStartsHere ? across : across - kTimingGridCols * near, near);
                    } else {
                        const int originX = boxStartsHere ? across : across - kTimingGridCols * near;
                        propose(originX, along - slide, near);
                        propose(originX - slide, along - slide, near);
                        propose(originX + slide, along - slide, near);
                        propose(boxStartsHere ? across : across - kTimingGridRows * near, along, near);
                    }
                    if (foundEnough()) {
                        return;
                    }
                }
            }
        }
    };
    // A photographed edge is sharp for only part of its length. The white frame
    // itself is a long run, and that length gives the cell size.
    for (int y = 1; y < view.height && foundEnough() == false; ++y) {
        int x = 0;
        while (x < view.width && foundEnough() == false) {
            if (view.at(x, y) < 140 || view.at(x, y - 1) >= 140) {
                ++x;
                continue;
            }
            const int x0 = x;
            while (x < view.width && view.at(x, y) >= 140 && view.at(x, y - 1) < 140) {
                ++x;
            }
            proposeRun(x0, y, x - x0, true, true);
        }
    }
    for (int x = 1; x < view.width && foundEnough() == false; ++x) {
        int y = 0;
        while (y < view.height && foundEnough() == false) {
            if (view.at(x, y) < 140 || view.at(x - 1, y) >= 140) {
                ++y;
                continue;
            }
            const int y0 = y;
            while (y < view.height && view.at(x, y) >= 140 && view.at(x - 1, y) < 140) {
                ++y;
            }
            proposeRun(y0, x, y - y0, false, true);
        }
    }
    for (int y = 1; y < view.height && foundEnough() == false; ++y) {
        int x = 0;
        while (x < view.width) {
            const int rise = view.at(x, y) - view.at(x, y - 1);
            const int fall = -rise;
            if (rise < 80 && fall < 80) {
                ++x;
                continue;
            }
            const bool rising = rise >= 80;
            const int x0 = x;
            while (x < view.width) {
                const int step = view.at(x, y) - view.at(x, y - 1);
                if ((rising && step < 80) || (rising == false && step > -80)) {
                    break;
                }
                ++x;
            }
            proposeRun(x0, y, x - x0, true, rising);
        }
    }
    for (int x = 1; x < view.width && foundEnough() == false; ++x) {
        int y = 0;
        while (y < view.height) {
            const int rise = view.at(x, y) - view.at(x - 1, y);
            if (rise < 80 && rise > -80) {
                ++y;
                continue;
            }
            const bool rising = rise >= 80;
            const int y0 = y;
            while (y < view.height) {
                const int step = view.at(x, y) - view.at(x - 1, y);
                if ((rising && step < 80) || (rising == false && step > -80)) {
                    break;
                }
                ++y;
            }
            proposeRun(y0, x, y - y0, false, rising);
        }
    }
    // A photo that is a few degrees off square has sharp-edge runs far shorter
    // than a side, so they say nothing about the cell size. The frame is also
    // one large bright shape with a hollow middle. Find that shape on a coarse
    // grid, then search cell sizes and offsets around its bounding box.
    if (foundEnough() == false) {
        const int step = std::max(1, std::max(view.width, view.height) / 640);
        const int gridWidth = view.width / step;
        const int gridHeight = view.height / step;
        std::vector<uint8_t> bright(static_cast<size_t>(gridWidth) * gridHeight, 0);
        for (int y = 0; y < gridHeight; ++y) {
            for (int x = 0; x < gridWidth; ++x) {
                bright[static_cast<size_t>(y) * gridWidth + x] =
                        view.at(x * step + step / 2, y * step + step / 2) > view.threshold ? 1 : 0;
            }
        }
        std::vector<int> pending;
        for (int startY = 0; startY < gridHeight && foundEnough() == false; ++startY) {
            for (int startX = 0; startX < gridWidth && foundEnough() == false; ++startX) {
                const size_t startIndex = static_cast<size_t>(startY) * gridWidth + startX;
                if (bright[startIndex] != 1) {
                    continue;
                }
                int minX = startX;
                int maxX = startX;
                int minY = startY;
                int maxY = startY;
                int count = 0;
                bright[startIndex] = 2;
                pending.assign(1, static_cast<int>(startIndex));
                while (pending.empty() == false) {
                    const int index = pending.back();
                    pending.pop_back();
                    const int x = index % gridWidth;
                    const int y = index / gridWidth;
                    ++count;
                    minX = std::min(minX, x);
                    maxX = std::max(maxX, x);
                    minY = std::min(minY, y);
                    maxY = std::max(maxY, y);
                    const int next[4] = {x > 0 ? index - 1 : -1, x + 1 < gridWidth ? index + 1 : -1,
                                         y > 0 ? index - gridWidth : -1, y + 1 < gridHeight ? index + gridWidth : -1};
                    for (const int neighbour : next) {
                        if (neighbour >= 0 && bright[static_cast<size_t>(neighbour)] == 1) {
                            bright[static_cast<size_t>(neighbour)] = 2;
                            pending.push_back(neighbour);
                        }
                    }
                }
                const int boxWidth = maxX - minX + 1;
                const int boxHeight = maxY - minY + 1;
                if (boxWidth < 6 || boxHeight < 6) {
                    continue;
                }
                const double aspect = static_cast<double>(boxWidth) / boxHeight;
                const double fill = static_cast<double>(count) / (static_cast<double>(boxWidth) * boxHeight);
                const bool upright = std::abs(aspect - 5.0 / 6.0) <= 0.2;
                const bool turned = std::abs(aspect - 6.0 / 5.0) <= 0.25;
                if ((upright == false && turned == false) || fill < 0.2 || fill > 0.65) {
                    continue;
                }
                const int left = minX * step;
                const int top = minY * step;
                const int wide = boxWidth * step;
                const int tall = boxHeight * step;
                // Upright is 5 cells wide, turned is 6. The box is a little
                // larger than the grid when the photo is tilted.
                const int cellGuess = upright ? (wide / 5 + tall / 6) / 2 : (wide / 6 + tall / 5) / 2;
                const int reach = std::max(1, cellGuess / 2);
                // A close-up frame is hundreds of pixels and the matching grid
                // sits in a window a couple of pixels wide. Small shapes keep
                // the coarse step; a large frame is searched one pixel at a time.
                const bool closeUp = std::min(wide, tall) >= 120;
                const int offsetStep = closeUp ? 1 : std::max(1, cellGuess / 12);
                const int cellStep = closeUp ? 1 : std::max(1, cellGuess / 32);
                for (int cell = cellGuess * 80 / 100; cell <= cellGuess * 120 / 100 && foundEnough() == false;
                     cell += cellStep) {
                    for (int originY = top - reach; originY <= top + reach; originY += offsetStep) {
                        for (int originX = left - reach; originX <= left + reach; originX += offsetStep) {
                            propose(originX, originY, cell);
                        }
                    }
                }
            }
        }
    }
    // A close-up frame is already a large part of the picture. Turning it does
    // not fix the small tilt this pass is for, and the crop would be the whole
    // frame.
    if (deskew && ambiguous == false && best.has_value() && best->edges < 4 &&
        std::min(best->bounds.width(), best->bounds.height()) < 400) {
        const std::optional<Match> turned = searchTurned(view, *best);
        if (turned.has_value() && turned->edges > best->edges && turned->contrast >= 140) {
            best = turned;
            ambiguous = false;
        }
    }
    // Four sharp sides are certain. A filmed block often loses one side to the
    // edge of the picture or to glare, so two sharp sides and a bright frame
    // still count. Anything fainter is a digit or a reflection.
    if (ambiguous || best.has_value() == false || best->edges < 2 || best->contrast < 140) {
        return std::nullopt;
    }
    return best;
}

//================================================================================
uint8_t sampleBilinear(const QImage& gray, double x, double y) {
    if (x < 0.0 || y < 0.0 || x >= gray.width() - 1 || y >= gray.height() - 1) {
        return 0;
    }
    const int x0 = static_cast<int>(x);
    const int y0 = static_cast<int>(y);
    const double fx = x - x0;
    const double fy = y - y0;
    const uint8_t* row0 = gray.constScanLine(y0);
    const uint8_t* row1 = gray.constScanLine(y0 + 1);
    const double top = row0[x0] * (1.0 - fx) + row0[x0 + 1] * fx;
    const double bot = row1[x0] * (1.0 - fx) + row1[x0 + 1] * fx;
    return static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(top * (1.0 - fy) + bot * fy)), 0, 255));
}

//================================================================================
std::optional<Match> decodeQuad(const QImage& gray, const QPolygonF& quad, const QRect& bounds) {
    constexpr int kCell = 12;
    constexpr int kMargin = kCell;
    GridMap maps[8];
    int mapIndex = 0;
    for (int rotation = 0; rotation < 4; ++rotation) {
        maps[mapIndex++] = makeMap(rotation, false);
        maps[mapIndex++] = makeMap(rotation, true);
    }

    const int dims[2][2] = {
            {kTimingGridCols, kTimingGridRows},
            {kTimingGridRows, kTimingGridCols},
    };
    std::optional<Match> best;
    for (int d = 0; d < 2; ++d) {
        const int cols = dims[d][0];
        const int rows = dims[d][1];
        const int innerW = cols * kCell;
        const int innerH = rows * kCell;
        const QPolygonF src({
                QPointF(kMargin, kMargin),
                QPointF(kMargin + innerW, kMargin),
                QPointF(kMargin + innerW, kMargin + innerH),
                QPointF(kMargin, kMargin + innerH),
        });
        QTransform homography;
        if (QTransform::quadToQuad(src, quad, homography) == false) {
            continue;
        }
        const int patchW = innerW + 2 * kMargin;
        const int patchH = innerH + 2 * kMargin;
        QImage patch(patchW, patchH, QImage::Format_Grayscale8);
        for (int py = 0; py < patchH; ++py) {
            uint8_t* dst = patch.scanLine(py);
            for (int px = 0; px < patchW; ++px) {
                const QPointF mapped = homography.map(QPointF(px + 0.5, py + 0.5));
                dst[px] = sampleBilinear(gray, mapped.x(), mapped.y());
            }
        }
        View view;
        view.bits = patch.constBits();
        view.width = patch.width();
        view.height = patch.height();
        view.stride = patch.bytesPerLine();
        view.threshold = otsu(view);
        for (const GridMap& map : maps) {
            if (map.boxCols != cols || map.boxRows != rows) {
                continue;
            }
            for (int dy = -2; dy <= 2; ++dy) {
                for (int dx = -2; dx <= 2; ++dx) {
                    std::optional<Match> hit = tryMatch(view, map, kMargin + dx, kMargin + dy, kCell);
                    if (hit.has_value() == false || hit->value == 2730 || hit->edges < 3) {
                        continue;
                    }
                    hit->bounds = bounds;
                    if (best.has_value() == false
                        || hit->edges > best->edges
                        || (hit->edges == best->edges && hit->contrast > best->contrast)) {
                        best = hit;
                    }
                }
            }
        }
    }
    return best;
}

//================================================================================
std::optional<Match> searchQuads(const QImage& gray, int baseThreshold) {
    const int width = gray.width();
    const int height = gray.height();
    const int totalArea = width * height;
    const int thresholds[3] = {
            baseThreshold,
            std::min(220, baseThreshold + 35),
            std::max(60, baseThreshold - 35),
    };

    std::vector<uint8_t> visited(static_cast<size_t>(width) * height, 0);
    std::vector<int> stack;
    std::optional<Match> best;

    for (int tIndex = 0; tIndex < 3; ++tIndex) {
        const int threshold = thresholds[tIndex];
        std::fill(visited.begin(), visited.end(), 0);
        for (int y = 0; y < height; ++y) {
            const uint8_t* row = gray.constScanLine(y);
            for (int x = 0; x < width; ++x) {
                const int idx = y * width + x;
                if (visited[idx] != 0 || row[x] < threshold) {
                    continue;
                }
                visited[idx] = 1;
                stack.clear();
                stack.push_back(idx);

                int minX = x;
                int maxX = x;
                int minY = y;
                int maxY = y;
                int pixelCount = 0;
                QPointF tl(x, y);
                QPointF tr(x, y);
                QPointF br(x, y);
                QPointF bl(x, y);
                int minSum = x + y;
                int maxSum = x + y;
                int maxDiff = x - y;
                int minDiff = x - y;

                while (stack.empty() == false) {
                    const int cur = stack.back();
                    stack.pop_back();
                    ++pixelCount;
                    const int cx = cur % width;
                    const int cy = cur / width;
                    if (cx < minX) {
                        minX = cx;
                    }
                    if (cx > maxX) {
                        maxX = cx;
                    }
                    if (cy < minY) {
                        minY = cy;
                    }
                    if (cy > maxY) {
                        maxY = cy;
                    }
                    const int sum = cx + cy;
                    const int diff = cx - cy;
                    if (sum < minSum) {
                        minSum = sum;
                        tl = QPointF(cx, cy);
                    }
                    if (sum > maxSum) {
                        maxSum = sum;
                        br = QPointF(cx, cy);
                    }
                    if (diff > maxDiff) {
                        maxDiff = diff;
                        tr = QPointF(cx, cy);
                    }
                    if (diff < minDiff) {
                        minDiff = diff;
                        bl = QPointF(cx, cy);
                    }

                    const int nx[4] = {cx - 1, cx + 1, cx, cx};
                    const int ny[4] = {cy, cy, cy - 1, cy + 1};
                    for (int k = 0; k < 4; ++k) {
                        if (nx[k] < 0 || nx[k] >= width || ny[k] < 0 || ny[k] >= height) {
                            continue;
                        }
                        const int nIdx = ny[k] * width + nx[k];
                        if (visited[nIdx] != 0) {
                            continue;
                        }
                        if (gray.constScanLine(ny[k])[nx[k]] >= threshold) {
                            visited[nIdx] = 1;
                            stack.push_back(nIdx);
                        }
                    }
                }

                const int bw = maxX - minX + 1;
                const int bh = maxY - minY + 1;
                if (bw < kTimingGridCols * 3 || bh < kTimingGridRows * 3) {
                    continue;
                }
                if (bw * bh > totalArea * 9 / 10) {
                    continue;
                }
                if (pixelCount * 100 > bw * bh * 75) {
                    continue;
                }
                const double aspect = static_cast<double>(bw) / bh;
                if (aspect < 0.35 || aspect > 2.8) {
                    continue;
                }

                const QRect bounds(minX, minY, bw, bh);
                const QPolygonF candidates[5] = {
                        QPolygonF({tl, tr, br, bl}),
                        QPolygonF({tr + bl - br, tr, br, bl}),
                        QPolygonF({tl, tl + br - bl, br, bl}),
                        QPolygonF({tl, tr, tr + bl - tl, bl}),
                        QPolygonF({tl, tr, br, tl + br - tr}),
                };
                for (int c = 0; c < 5; ++c) {
                    const std::optional<Match> hit = decodeQuad(gray, candidates[c], bounds);
                    if (hit.has_value() == false) {
                        continue;
                    }
                    if (best.has_value() == false
                        || hit->edges > best->edges
                        || (hit->edges == best->edges
                            && hit->bounds.width() * hit->bounds.height()
                                       > best->bounds.width() * best->bounds.height())) {
                        best = hit;
                    }
                }
            }
        }
        if (best.has_value() && best->edges >= 4) {
            break;
        }
    }
    return best;
}

//================================================================================
std::optional<Match> searchGray(const QImage& gray) {
    View view;
    view.bits = gray.constBits();
    view.width = gray.width();
    view.height = gray.height();
    view.stride = gray.bytesPerLine();
    view.threshold = otsu(view);
    const std::optional<Match> axisHit = searchView(view, true);
    if (axisHit.has_value()) {
        return axisHit;
    }
    return searchQuads(gray, view.threshold);
}

}  // namespace

//================================================================================
TimingPlacement placeTimingBlock(const QRect& band, int digitWidth, int digitHeight, const QRect& avoid) {
    TimingPlacement placed;
    placed.digits = band;
    if (band.width() < kTimingGridCols * 4 || band.height() < kTimingGridRows * 4) {
        return placed;
    }
    const int gap = std::max(4, std::min(band.width(), band.height()) / 40);
    digitWidth = std::clamp(digitWidth, 1, band.width());
    digitHeight = std::clamp(digitHeight, 1, band.height());
    const int sideSlack = band.width() - digitWidth;
    const int verticalSlack = band.height() - digitHeight;
    const bool avoidOnRight = avoid.isEmpty() == false && avoid.center().x() >= band.center().x();

    auto placeSide = [&](int cell, bool onRight, TimingPlacement* out) {
        if (cell < 4) {
            return false;
        }
        const int blockWidth = kTimingGridCols * cell;
        const int blockHeight = kTimingGridRows * cell;
        if (blockWidth + gap + digitWidth > band.width() || blockHeight > band.height()) {
            return false;
        }
        const int x = onRight ? band.right() - blockWidth + 1 : band.left();
        const int y = band.top() + (band.height() - blockHeight) / 2;
        const QRect block(x, y, blockWidth, blockHeight);
        if (avoid.isEmpty() == false && block.intersects(avoid)) {
            return false;
        }
        QRect digits;
        if (onRight) {
            digits = QRect(band.left(), band.top(), block.left() - gap - band.left(), band.height());
        } else {
            const int left = block.right() + 1 + gap;
            digits = QRect(left, band.top(), band.right() - left + 1, band.height());
        }
        if (digits.width() < digitWidth || digits.height() < digitHeight) {
            return false;
        }
        out->block = block;
        out->digits = digits;
        return true;
    };
    auto placeBelow = [&](int cell, bool onRight, TimingPlacement* out) {
        if (cell < 4) {
            return false;
        }
        const int blockWidth = kTimingGridCols * cell;
        const int blockHeight = kTimingGridRows * cell;
        if (blockHeight + gap + digitHeight > band.height() || blockWidth > band.width()) {
            return false;
        }
        const int y = band.top() + digitHeight + gap;
        if (y + blockHeight - 1 > band.bottom()) {
            return false;
        }
        const int x = onRight ? band.right() - blockWidth + 1 : band.left();
        const QRect block(x, y, blockWidth, blockHeight);
        if (avoid.isEmpty() == false && block.intersects(avoid)) {
            return false;
        }
        const QRect digits(band.left(), band.top(), band.width(), digitHeight);
        if (digits.intersects(block)) {
            return false;
        }
        out->block = block;
        out->digits = digits;
        return true;
    };

    const int sideCell = std::min(band.height() / kTimingGridRows, (sideSlack - gap) / kTimingGridCols);
    const int belowCell = std::min(band.width() / kTimingGridCols, (verticalSlack - gap) / kTimingGridRows);
    const bool preferSide = sideSlack >= verticalSlack;
    const bool firstRight = avoidOnRight == false;
    if (preferSide && (placeSide(sideCell, firstRight, &placed) || placeSide(sideCell, !firstRight, &placed))) {
        return placed;
    }
    if (placeBelow(belowCell, firstRight, &placed) || placeBelow(belowCell, !firstRight, &placed)) {
        return placed;
    }
    if (preferSide == false && (placeSide(sideCell, firstRight, &placed) || placeSide(sideCell, !firstRight, &placed))) {
        return placed;
    }
    return placed;
}

//================================================================================
void paintTimingBlock(QPainter& painter, const QRect& bounds, int value) {
    if (value < 0 || value >= kTimingModulus || bounds.width() < kTimingGridCols || bounds.height() < kTimingGridRows) {
        return;
    }
    const int cell = std::min(bounds.width() / kTimingGridCols, bounds.height() / kTimingGridRows);
    if (cell < 1) {
        return;
    }
    painter.fillRect(bounds, Qt::black);
    // The border is the same thickness as a time square. The gap between squares
    // stays wide enough that a slightly soft photo does not merge them.
    const int gap = cell >= 8 ? std::max(1, cell / 5) : 0;
    const int bar = cell - 2 * gap;
    const int gray = grayEncode(value);
    const int lastCol = kTimingGridCols - 1;
    const int lastRow = kTimingGridRows - 1;
    for (int row = 0; row < kTimingGridRows; ++row) {
        for (int col = 0; col < kTimingGridCols; ++col) {
            const bool frame = col == 0 || row == 0 || col == lastCol || row == lastRow;
            if (frame == false || (col == 0 && row == 0)) {
                continue;
            }
            const int left = bounds.left() + col * cell;
            const int top = bounds.top() + row * cell;
            if (row == 0) {
                painter.fillRect(QRect(left, top, cell, bar), Qt::white);
            } else if (row == lastRow) {
                painter.fillRect(QRect(left, top + cell - bar, cell, bar), Qt::white);
            }
            if (col == 0) {
                painter.fillRect(QRect(left, top, bar, cell), Qt::white);
            } else if (col == lastCol) {
                painter.fillRect(QRect(left + cell - bar, top, bar, cell), Qt::white);
            }
        }
    }
    for (int row = 0; row < 4; ++row) {
        for (int col = 0; col < 3; ++col) {
            const int bit = 11 - (row * 3 + col);
            if ((gray & (1 << bit)) == 0) {
                continue;
            }
            painter.fillRect(QRect(bounds.left() + (col + 1) * cell + gap, bounds.top() + (row + 1) * cell + gap, bar, bar),
                             Qt::white);
        }
    }
}

//================================================================================
QImage renderTimingBlock(int value, int cellPx) {
    QImage image(kTimingGridCols * std::max(1, cellPx), kTimingGridRows * std::max(1, cellPx), QImage::Format_RGB32);
    image.fill(Qt::black);
    QPainter painter(&image);
    paintTimingBlock(painter, image.rect(), value);
    return image;
}

//================================================================================
std::optional<TimingHit> findTimingBlock(const QImage& image) {
    if (image.isNull() || image.width() < kTimingGridCols * 3 || image.height() < kTimingGridRows * 3) {
        return std::nullopt;
    }
    const QImage gray = image.convertToFormat(QImage::Format_Grayscale8);
    const std::optional<Match> found = searchGray(gray);
    if (found.has_value() == false) {
        return std::nullopt;
    }
    TimingHit hit;
    hit.value = found->value;
    hit.bounds = found->bounds;
    return hit;
}

//================================================================================
QString clockText(int hour, int minute, int second, int millis) {
    return QStringLiteral("%1:%2:%3.%4")
            .arg(hour, 2, 10, QLatin1Char('0'))
            .arg(minute, 2, 10, QLatin1Char('0'))
            .arg(second, 2, 10, QLatin1Char('0'))
            .arg(millis, 3, 10, QLatin1Char('0'));
}

//================================================================================
LatencyReading measureLatency(const QImage& otherScreen, int clockValue, qint64 clockDisplayMs) {
    LatencyReading reading;
    reading.clockValue = clockValue;
    if (clockValue < 0 || clockValue >= kTimingModulus) {
        return reading;
    }
    const std::optional<TimingHit> hit = findTimingBlock(otherScreen);
    if (hit.has_value() == false) {
        if (clockDisplayMs < 0) {
            return reading;
        }
        const PaintedClock painted = readPaintedClockAnywhere(otherScreen);
        if (painted.timeOk == false || painted.millisOk == false) {
            return reading;
        }
        const QTimeZone zone = QTimeZone::systemTimeZone();
        const QDateTime clock = QDateTime::fromMSecsSinceEpoch(clockDisplayMs, zone);
        const QTime otherTime(painted.hour, painted.minute, painted.second, painted.millis);
        if (clock.isValid() == false || otherTime.isValid() == false) {
            return reading;
        }
        const QDateTime other(clock.date(), otherTime, zone);
        if (other.isValid() == false) {
            return reading;
        }
        qint64 delta = clock.toMSecsSinceEpoch() - other.toMSecsSinceEpoch();
        constexpr qint64 kDayMs = 24LL * 60 * 60 * 1000;
        if (delta > kDayMs / 2) {
            delta -= kDayMs;
        } else if (delta < -kDayMs / 2) {
            delta += kDayMs;
        }
        if (delta < -120000 || delta > 120000) {
            return reading;
        }
        reading.ok = true;
        reading.milliseconds = static_cast<int>(delta);
        reading.otherValue = (painted.second % 4) * 1000 + painted.millis;
        reading.otherClock = clockText(painted.hour, painted.minute, painted.second, painted.millis);
        const QTime shown = clock.time();
        reading.thisClock = clockText(shown.hour(), shown.minute(), shown.second(), shown.msec());
        return reading;
    }
    reading.ok = true;
    reading.otherValue = hit->value;
    reading.milliseconds = latencyMs(clockValue, hit->value);
    // The block repeats every four seconds, so a millisecond rollover into the
    // next second can look like the opposite gap. The painted HH:mm:ss is the
    // time we subtract whenever it can be read. The three millisecond digits
    // replace the block's milliseconds when they are clear too.
    const PaintedClock painted = readPaintedClock(otherScreen, hit->bounds);
    // The squares on a tilted photo land off the cells, so the block's
    // milliseconds are the scrambled part. The three painted digits replace
    // them even when the hour line cannot be read.
    if (painted.millisOk && (painted.timeOk == false || clockDisplayMs < 0)) {
        reading.otherValue = (hit->value / 1000) * 1000 + painted.millis;
        reading.milliseconds = latencyMs(clockValue, reading.otherValue);
        return reading;
    }
    if (painted.timeOk == false || clockDisplayMs < 0) {
        return reading;
    }
    const int otherMillis = painted.millisOk ? painted.millis : (hit->value % 1000);
    const QTimeZone zone = QTimeZone::systemTimeZone();
    const QDateTime clock = QDateTime::fromMSecsSinceEpoch(clockDisplayMs, zone);
    const QTime otherTime(painted.hour, painted.minute, painted.second, otherMillis);
    if (clock.isValid() == false || otherTime.isValid() == false) {
        return reading;
    }
    const QDateTime other(clock.date(), otherTime, zone);
    if (other.isValid() == false) {
        return reading;
    }
    qint64 delta = clock.toMSecsSinceEpoch() - other.toMSecsSinceEpoch();
    constexpr qint64 kDayMs = 24LL * 60 * 60 * 1000;
    if (delta > kDayMs / 2) {
        delta -= kDayMs;
    } else if (delta < -kDayMs / 2) {
        delta += kDayMs;
    }
    // A wild digit read must not replace the block. Two minutes covers a
    // filmed screen; an hour-scale gap is a misread.
    if (delta < -120000 || delta > 120000) {
        return reading;
    }
    reading.milliseconds = static_cast<int>(delta);
    reading.otherValue = (painted.second % 4) * 1000 + otherMillis;
    reading.otherClock = clockText(painted.hour, painted.minute, painted.second, otherMillis);
    const QTime shown = clock.time();
    reading.thisClock = clockText(shown.hour(), shown.minute(), shown.second(), shown.msec());
    return reading;
}

//================================================================================
QString latencyLabel(const LatencyReading& reading) {
    if (reading.ok == false) {
        return QStringLiteral("Could not read the timing block in the other picture.");
    }
    const int magnitude = std::abs(reading.milliseconds);
    const auto direction = reading.milliseconds >= 0 ? QStringLiteral("behind") : QStringLiteral("ahead");
    const QString detail = reading.otherClock.isEmpty() == false && reading.thisClock.isEmpty() == false
                                   ? QStringLiteral("%1 other · %2 this").arg(reading.otherClock, reading.thisClock)
                                   : QStringLiteral("%1.%2 other · %3.%4 this")
                                             .arg(reading.otherValue / 1000)
                                             .arg(std::abs(reading.otherValue % 1000), 3, 10, QLatin1Char('0'))
                                             .arg(reading.clockValue / 1000)
                                             .arg(std::abs(reading.clockValue % 1000), 3, 10, QLatin1Char('0'));
    return QStringLiteral("%1 ms %2\n%3").arg(magnitude).arg(direction).arg(detail);
}
