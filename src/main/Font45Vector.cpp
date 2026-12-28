// Font45Vector.cpp — font45's vector fonts: cc65's TGI .vfn files (<tgi.h>'s
// tgi_load_vectorfont), from Hershey fonts' strokes or from any bitmap font
// (TrueType included) filled with strokes when it is converted.
#include "Font45.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace font45 {

namespace {

// top / bottom from the points: the highest above the baseline, the lowest below it
void measure(VectorFont& vf) {
    int top = 0, bottom = 0;
    for (const auto& [c, g] : vf.glyphs)
        for (const auto& s : g.strokes)
            for (auto [x, y] : s) {
                top = std::max(top, y);
                bottom = std::max(bottom, -y);
            }
    vf.top = top;
    vf.bottom = bottom;
}

}  // namespace

bool readHershey(const std::string& text, int first, int size, VectorFont& vf, std::string& err) {
    // the records: a record's text may go on over the lines after it
    std::vector<std::string> lines;
    {
        std::string cur;
        for (size_t i = 0; i <= text.size(); i++) {
            char c = i < text.size() ? text[i] : '\n';
            if (c == '\r') continue;
            if (c == '\n') { lines.push_back(cur); cur.clear(); }
            else cur += c;
        }
    }
    struct Raw { int left, right; std::vector<std::vector<std::pair<int, int>>> strokes; };
    std::vector<Raw> raw;
    for (size_t i = 0; i < lines.size(); i++) {
        std::string rec = lines[i];
        if (rec.find_first_not_of(" \t") == std::string::npos) continue;
        if (rec.size() < 8) { err = "line " + std::to_string(i + 1) + ": not a Hershey glyph (\"nnnnnPPP\" and coordinates)"; return false; }
        int pairs = std::atoi(rec.substr(5, 3).c_str());
        if (pairs < 1) { err = "line " + std::to_string(i + 1) + ": a glyph of no coordinates"; return false; }
        const size_t need = 8 + 2 * (size_t)pairs;
        while (rec.size() < need && i + 1 < lines.size()) rec += lines[++i];
        if (rec.size() < need) { err = "line " + std::to_string(i + 1) + ": the glyph's coordinates end early"; return false; }
        Raw r;
        r.left = rec[8] - 'R';
        r.right = rec[9] - 'R';
        bool up = true;
        for (int p = 1; p < pairs; p++) {
            char a = rec[8 + 2 * p], b = rec[9 + 2 * p];
            if (a == ' ' && b == 'R') { up = true; continue; }
            if (up) r.strokes.emplace_back();
            up = false;
            r.strokes.back().push_back({a - 'R', b - 'R'});
        }
        raw.push_back(std::move(r));
    }
    if (raw.empty()) { err = "no glyphs"; return false; }
    // the baseline (Hershey's y is down): the lowest point of 'H'
    int base = 9;
    if ('H' >= first && (size_t)('H' - first) < raw.size()) {
        int lowest = -1000;
        for (const auto& s : raw['H' - first].strokes)
            for (auto [x, y] : s) lowest = std::max(lowest, y);
        if (lowest > -1000) base = lowest;
    }
    vf.glyphs.clear();
    for (size_t n = 0; n < raw.size(); n++) {
        StrokeGlyph g;
        g.advance = std::max(0, raw[n].right - raw[n].left);
        for (const auto& s : raw[n].strokes) {
            g.strokes.emplace_back();
            for (auto [x, y] : s) g.strokes.back().push_back({x - raw[n].left, base - y});
        }
        vf.glyphs[first + (int)n] = std::move(g);
    }
    measure(vf);
    if (size > 0 && vf.top + vf.bottom > 0) {
        const double k = (double)size / (vf.top + vf.bottom);
        auto sc = [k](int v) { return (int)std::lround(v * k); };
        for (auto& [c, g] : vf.glyphs) {
            g.advance = sc(g.advance);
            for (auto& s : g.strokes)
                for (auto& p : s) p = {sc(p.first), sc(p.second)};
        }
        measure(vf);
    }
    return true;
}

VectorFont fillStrokes(const Font& f) {
    VectorFont vf;
    for (const auto& [c, g] : f.glyphs) {
        auto on = [&](int x, int y) { return g.at(x, y) >= 128; };
        // a pixel row r is y = baseline - 1 - r: the feet on the baseline's line (y 0)
        auto yOf = [&](int r) { return f.baseline - 1 - r; };
        std::vector<std::vector<std::pair<int, int>>> rows, cols;
        for (int r = 0; r < g.h; r++)
            for (int x = 0; x < g.w; x++)
                if (on(x, r)) {
                    int e = x;
                    while (e + 1 < g.w && on(e + 1, r)) e++;
                    rows.push_back({{x, yOf(r)}, {e, yOf(r)}});
                    x = e;
                }
        for (int x = 0; x < g.w; x++)
            for (int r = 0; r < g.h; r++)
                if (on(x, r)) {
                    int e = r;
                    while (e + 1 < g.h && on(x, e + 1)) e++;
                    cols.push_back({{x, yOf(r)}, {x, yOf(e)}});
                    r = e;
                }
        StrokeGlyph s;
        s.advance = g.advance;
        s.strokes = cols.size() < rows.size() ? std::move(cols) : std::move(rows);
        vf.glyphs[c] = std::move(s);
    }
    measure(vf);
    return vf;
}

Font rasterize(const VectorFont& vf) {
    Font f;
    f.height = vf.top + vf.bottom + 1;
    f.baseline = vf.top + 1;
    for (const auto& [c, s] : vf.glyphs) {
        int w = std::max(1, s.advance);
        for (const auto& st : s.strokes)
            for (auto [x, y] : st) w = std::max(w, x + 1);
        Glyph g;
        g.w = w;
        g.h = f.height;
        g.advance = s.advance;
        g.px.assign((size_t)w * g.h, 0);
        auto plot = [&](int x, int y) {
            int r = vf.top - y;
            if (x >= 0 && x < w && r >= 0 && r < g.h) g.px[(size_t)r * w + x] = 255;
        };
        for (const auto& st : s.strokes) {
            if (st.size() == 1) plot(st[0].first, st[0].second);
            for (size_t i = 1; i < st.size(); i++) {
                // Bresenham, both ends drawn (as the library's lines)
                int x0 = st[i - 1].first, y0 = st[i - 1].second, x1 = st[i].first, y1 = st[i].second;
                int dx = std::abs(x1 - x0), dy = -std::abs(y1 - y0), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, e = dx + dy;
                for (;;) {
                    plot(x0, y0);
                    if (x0 == x1 && y0 == y1) break;
                    int e2 = 2 * e;
                    if (e2 >= dy) { e += dy; x0 += sx; }
                    if (e2 <= dx) { e += dx; y0 += sy; }
                }
            }
        }
        f.glyphs[c] = std::move(g);
    }
    return f;
}

bool vfnData(const VectorFont& vf, std::vector<uint8_t>& out, std::string& err) {
    constexpr int kFirst = 0x20, kLast = 0x7E, kCount = kLast - kFirst + 1;
    if (vf.top > 127 || vf.bottom > 127) { err = "the font is over 127 units above or below the baseline (a smaller --size)"; return false; }
    std::vector<uint8_t> widths, offsets, ops;
    for (int c = kFirst; c <= kLast; c++) {
        auto it = vf.glyphs.find(c);
        int adv = it == vf.glyphs.end() ? 0 : it->second.advance;
        if (adv > 255) { err = "character " + std::to_string(c) + " is " + std::to_string(adv) + " units wide (255 at most: a smaller --size)"; return false; }
        widths.push_back((uint8_t)adv);
        offsets.push_back((uint8_t)(ops.size() & 0xFF));
        offsets.push_back((uint8_t)(ops.size() >> 8));
        const size_t start = ops.size();
        bool have = false;
        std::pair<int, int> pen{0, 0};
        if (it != vf.glyphs.end())
            for (const auto& st : it->second.strokes) {
                for (size_t i = 0; i < st.size(); i++) {
                    auto [x, y] = st[i];
                    if (x < -64 || x > 63 || y < -64 || y > 63) {
                        err = "character " + std::to_string(c) + " ('" + std::string(1, (char)c) + "') has a point at (" +
                              std::to_string(x) + ", " + std::to_string(y) + "): .vfn points are -64..63 (a smaller --size)";
                        return false;
                    }
                    bool draw = i > 0 || st.size() == 1;
                    // a stroke starting where the pen is needs no move (a single point: the pen there, then a line to it)
                    if (i == 0 && have && pen == st[0] && st.size() > 1) continue;
                    if (i == 0 && st.size() == 1 && !(have && pen == st[0])) {
                        ops.push_back((uint8_t)(x & 0x7F));
                        ops.push_back((uint8_t)(y & 0x7F));
                    }
                    ops.push_back((uint8_t)(x & 0x7F));
                    ops.push_back((uint8_t)((y & 0x7F) | (draw ? 0x80 : 0)));
                    have = true;
                    pen = st[i];
                }
            }
        if (ops.size() == start) { ops.push_back(0); ops.push_back(0); }
        ops[ops.size() - 2] |= 0x80;   // the character's last operation
    }
    const size_t size = 3 + kCount + 2 * kCount + ops.size();
    if (size > 0xFFFF) { err = "the font's data is over 64 KB (a smaller --size)"; return false; }
    out = {'T', 'C', 'H', 0, (uint8_t)(size & 0xFF), (uint8_t)(size >> 8),
           (uint8_t)vf.top, (uint8_t)vf.bottom, (uint8_t)std::min(255, vf.top + vf.bottom)};
    out.insert(out.end(), widths.begin(), widths.end());
    out.insert(out.end(), offsets.begin(), offsets.end());
    out.insert(out.end(), ops.begin(), ops.end());
    return true;
}

bool readVfn(const std::vector<uint8_t>& d, VectorFont& vf, std::string& err) {
    constexpr int kFirst = 0x20, kCount = 95;
    if (d.size() < 6 || d[0] != 'T' || d[1] != 'C' || d[2] != 'H') { err = "not a .vfn file (no \"TCH\")"; return false; }
    if (d[3] != 0) { err = "a .vfn file of version " + std::to_string(d[3]) + " (0 known)"; return false; }
    const size_t size = d[4] | (size_t)d[5] << 8, base = 6, ops = base + 3 + kCount + 2 * kCount;
    if (size < 3 + kCount + 2 * kCount || d.size() < base + size) { err = "the .vfn file is shorter than its size says"; return false; }
    auto val = [](uint8_t b) { return (b & 0x40) ? (int)(b & 0x7F) - 128 : (int)(b & 0x7F); };
    vf.glyphs.clear();
    for (int i = 0; i < kCount; i++) {
        size_t at = ops + (d[base + 3 + kCount + 2 * i] | (size_t)d[base + 3 + kCount + 2 * i + 1] << 8);
        StrokeGlyph g;
        g.advance = d[base + 3 + i];
        std::pair<int, int> pen{0, 0};
        bool open = false;
        for (;;) {
            if (at + 1 >= base + size) { err = "character " + std::to_string(kFirst + i) + "'s operations run past the data"; return false; }
            const uint8_t bx = d[at], by = d[at + 1];
            at += 2;
            std::pair<int, int> p{val(bx), val(by)};
            if (by & 0x80) {
                if (!open) { g.strokes.push_back({pen}); open = true; }
                g.strokes.back().push_back(p);
            } else open = false;
            pen = p;
            if (bx & 0x80) break;
        }
        vf.glyphs[kFirst + i] = std::move(g);
    }
    measure(vf);
    vf.top = std::max(vf.top, (int)d[base]);
    vf.bottom = std::max(vf.bottom, (int)d[base + 1]);
    return true;
}

}  // namespace font45
