// font45 — fonts for the MEGA65 (#466): bitmap fonts (BDF, PSF, C64
// charsets, hand-drawn glyphs) as 8x8 text-mode charsets or the library's
// proportional fonts (<font.h>), written as C, ca45 assembly or binary.
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>
#include "Font45.hpp"
#include "Pack45.hpp"
#include "Logger.hpp"
#include "SelfPath.hpp"
#include "Version.hpp"

namespace {

bool readFile(const std::string& path, std::vector<uint8_t>& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

bool writeFile(const std::string& path, const std::string& s) {
    std::ofstream out(path, std::ios::binary);
    out << s;
    return (bool)out;
}

bool writeBytes(const std::string& path, const std::vector<uint8_t>& d) {
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char*>(d.data()), (std::streamsize)d.size());
    return (bool)out;
}

bool parseOrder(const std::string& s, font45::Order& o) {
    if (s == "ascii") o = font45::Order::Ascii;
    else if (s == "screencode") o = font45::Order::ScreenCode;
    else if (s == "petscii") o = font45::Order::Petscii;
    else return false;
    return true;
}

bool parseNum(const std::string& s, long& v) {
    if (s.empty()) return false;
    char* end = nullptr;
    if (s[0] == '$') v = std::strtol(s.c_str() + 1, &end, 16);
    else v = std::strtol(s.c_str(), &end, 0);
    return end && *end == 0;
}

void usage() {
    std::cout <<
        "Usage: font45 convert <font> [options] -o <output>\n"
        "       font45 list <font> [options]\n"
        "       font45 preview <font> [options] -o <image.png>\n"
        "       font45 path [NAME]   the library's vector font NAME (futural, ...): its path;\n"
        "                            without NAME, the fonts' directory (#1289)\n"
        "Fonts for the MEGA65 (#466): a bitmap font as an 8x8 text-mode charset, or as\n"
        "<font.h>'s proportional font (font_from, font_draw_bitmap).\n"
        "Inputs (by extension, or --format): .bdf (X11), .psf / .psfu (PSF1 / PSF2),\n"
        ".bin / .64c / .chr (a C64 / C65 charset, 2048 or 4096 bytes, load address or not),\n"
        ".txt (hand-drawn glyphs: \"<code>: 01110 10001 ...\", a row of 0/1 or ./# each),\n"
        ".ttf / .otf (TrueType, OpenType: --size), .jhf (Hershey stroke fonts), .vfn (TGI vector fonts), .png / .bmp / .gif / .jpg / .tga (a glyph\n"
        "sheet: --grid or --marker), a MEGA65 ROM image (128 KB: its character set), and\n"
        "font45's own fonts (a binary file, or the .c / .s45 it wrote).\n"
        "  -o FILE            the output: .c (and its .h), .s45 / .asm, .bin / .prg (binary)\n"
        "  --c, --asm, --bin  the output's form, whatever its name\n"
        "  --name NAME        the array's / label's name (default: the output's base name)\n"
        "  --charset ORDER    an 8x8 1 bpp charset (VIC-IV text mode) in this order: ascii,\n"
        "                     screencode (the C64's lower/upper case set; 128-255 inverse)\n"
        "                     or petscii; --count 256 (default) or 512\n"
        "  --tall             --charset: 8x16 characters (256, 4096 bytes) for CHARY16, the\n"
        "                     even rows first, the odd rows 2048 bytes later; a charset\n"
        "                     input: read as 8x16 (4096 bytes); --fcm / --ncm: 16-row\n"
        "                     cells (8x16 / 16x16), two characters each (font_put_cells)\n"
        "  --bpp 1|2|4        a <font.h> font, 1, 2 or 4 bits a pixel (coverage levels)\n"
        "  --vfn              a TGI vector font (.vfn, tgi_load_vectorfont): a Hershey font's\n"
        "                     strokes; any other font (TrueType: --size) filled with strokes,\n"
        "                     a line a row of pixels, solid when drawn at a text scale of 1\n"
        "  --encoding E       the font's codes: petscii (default: cc45's string literals),\n"
        "                     ascii (#pragma encoding ascii) or screencode\n"
        "  --proportional     a width per glyph (default: fixed, the widest glyph's cell)\n"
        "  --fixed W          a fixed cell W pixels wide\n"
        "  --range A-B        only codes A..B (also the font's first / last)\n"
        "  --map FROM=TO      a code's glyph also under another code (repeatable)\n"
        "  --bold, --italic, --outline   a derived variant\n"
        "  --load-at ADDR     binary: a two-byte load address in front (cbm_load / load_far)\n"
        "  --format F         the input's format: bdf, psf, charset, text, truetype, hershey, vfn, image, rom, font45\n"
        "  --from ORDER       a charset input's order: screencode (default), petscii, ascii\n"
        "  --size N           TrueType: the line's height in pixels (default 16); Hershey:\n"
        "                     scaled to N units from the lowest point to the highest\n"
        "  --grid WxH         an image: glyph cells W x H pixels, rows first (--order columns)\n"
        "  --first N          an image, a Hershey font: the first glyph's code (default 32)\n"
        "  --marker           an image: one row of glyphs, each starting at a mark in the top row\n"
        "  --invert           an image: its commonest colour is the ink, not the background\n"
        "  --baseline N       an image: the baseline's row (default: under the cell)\n"
        "  --upper            a ROM image: the upper case / graphics set ($29000), not lower / upper\n"
        "  --center           --charset: a narrow glyph centred across its 8 columns\n"
        "  --fcm, --ncm       a glyph set: each glyph drawn into full-colour (8x8, a byte a pixel)\n"
        "                     or nibble-colour (16x8) characters, for font_put_cells\n"
        "  --palette B,L      a glyph set: coverage levels 1..L as palette entries B..B+L-1 (1,1)\n"
        "  --gradient N       a glyph set: N ramps down the glyph (ramp r: B + r * L ...)\n"
        "  --shadow C, --edge C   a glyph set: a drop shadow / an outline in palette entry C\n"
        "  --segments 7|14|16 no input: a segment display's font, --size pixels high; unlit\n"
        "                     segments dim (coverage a third: --bpp 2's level 1; --no-ghost)\n"
        "  --pack ADDR        the output a pack45 stream that unpacks to ADDR (font_load)\n"
        "  --scale N          preview: pixels a pixel (default 4); --text \"...\": a sample line;\n"
        "                     with --fcm / --ncm the glyph set's bytes as the VIC-IV shows them\n"
        "  -V, --version      the version\n";
}

std::string baseName(const std::string& path) {
    auto slash = path.find_last_of('/');
    std::string b = slash == std::string::npos ? path : path.substr(slash + 1);
    auto dot = b.find('.');
    if (dot != std::string::npos) b = b.substr(0, dot);
    std::string out;
    for (char c : b) out += (std::isalnum((unsigned char)c) ? c : '_');
    if (out.empty() || std::isdigit((unsigned char)out[0])) out = "font_" + out;
    return out;
}

std::string extOf(const std::string& path) {
    auto dot = path.find_last_of('.');
    if (dot == std::string::npos) return "";
    std::string e = path.substr(dot + 1);
    for (auto& c : e) c = (char)std::tolower((unsigned char)c);
    return e;
}

// font45 path [NAME] (#1289): the library's vector fonts (the Hershey fonts, #1286) are found as the other tools
// find the library: beside the binary, the build tree's bin/../lib/build/fonts, else an installed bin/../lib/cc45/fonts
int fontPath(int argc, char** argv) {
    namespace fs = std::filesystem;
    if (argc > 3) { std::cerr << "font45: path takes one font name\n"; return 1; }
    std::string bin = selfpath::exeDir(argv[0]);
    fs::path dir;
    std::error_code ec;
    for (const char* d : {"../lib/build/fonts", "../lib/cc45/fonts"})
        if (!bin.empty() && fs::exists(fs::path(bin + d) / "COPYING", ec)) { dir = fs::weakly_canonical(fs::path(bin + d), ec); break; }
    if (dir.empty()) {
        std::cerr << "font45: the library's fonts are not beside " << (bin.empty() ? "font45" : bin) << " (../lib/build/fonts: make lib; ../lib/cc45/fonts: installed)\n";
        return 1;
    }
    if (argc == 2) { std::cout << dir.string() << "\n"; return 0; }
    std::string want = argv[2];
    if (want.size() > 4 && extOf(want) == "vfn") want.resize(want.size() - 4);
    fs::path f = dir / (want + ".vfn");
    if (want.find('/') == std::string::npos && fs::is_regular_file(f, ec)) { std::cout << f.string() << "\n"; return 0; }
    std::vector<std::string> names;
    for (auto& e : fs::directory_iterator(dir, ec))
        if (e.path().extension() == ".vfn") names.push_back(e.path().stem().string());
    std::sort(names.begin(), names.end());
    std::cerr << "font45: no font " << argv[2] << " in " << dir.string() << "; the fonts:";
    for (auto& n : names) std::cerr << " " << n;
    std::cerr << "\n";
    return 1;
}

}  // namespace

int main(int argc, char** argv) {
    Logger::setTool("font45");
    argc = Logger::takeFlags(argc, argv);
    if (answerStandardFlags(argc, argv, "font45", [] { usage(); })) return 0;
    if (argc < 2) { usage(); return 1; }
    std::string cmd = argv[1];
    if (cmd == "path") return fontPath(argc, argv);
    if (cmd != "convert" && cmd != "list" && cmd != "preview") { std::cerr << "font45: unknown command " << cmd << " (convert, list, preview, path)\n"; return 1; }

    std::string input, output, name, format, form, charset, encoding = "petscii", from = "screencode", text = "The quick brown fox";
    int size = 16, scale = 4, segments = 0;
    bool sizeSet = false, vfn = false, tall = false;
    bool ghost = true;
    long packAt = -1;
    font45::CellOptions cells;
    bool cellSet = false;
    bool upperSet = false, center = false;
    font45::ImageOptions img;
    int bpp = 0, count = 256, fixedW = 0;
    long loadAt = -1, lo = -1, hi = -1;
    bool proportional = false, bold = false, italic = false, outline = false;
    std::vector<std::pair<int, int>> maps;
    for (int i = 2; i < argc; i++) {
        std::string a = argv[i];
        auto need = [&](const char* what) -> std::string {
            if (i + 1 >= argc) { std::cerr << "font45: " << a << " needs " << what << "\n"; std::exit(1); }
            return argv[++i];
        };
        if (a == "-o") output = need("a file");
        else if (a == "--name") name = need("a name");
        else if (a == "--format") format = need("a format (bdf, psf, charset, text)");
        else if (a == "--c" || a == "--asm" || a == "--bin") form = a.substr(2);
        else if (a == "--size") { long v; if (!parseNum(need("pixels"), v) || v < 4 || v > 255) { std::cerr << "font45: --size is 4-255 pixels\n"; return 1; } size = (int)v; sizeSet = true; }
        else if (a == "--vfn") vfn = true;
        else if (a == "--tall") tall = true;
        else if (a == "--grid") {
            std::string g = need("WxH");
            auto x = g.find_first_of("xX");
            long w, h;
            if (x == std::string::npos || !parseNum(g.substr(0, x), w) || !parseNum(g.substr(x + 1), h) || w < 1 || h < 1 || w > 255 || h > 255) {
                std::cerr << "font45: --grid needs WxH (1-255)\n"; return 1;
            }
            img.cellW = (int)w; img.cellH = (int)h;
        }
        else if (a == "--first") { long v; if (!parseNum(need("a code"), v) || v < 0 || v > 0xFFFF) { std::cerr << "font45: --first needs a code\n"; return 1; } img.first = (int)v; }
        else if (a == "--order") { std::string o = need("rows or columns"); if (o != "rows" && o != "columns") { std::cerr << "font45: --order is rows or columns\n"; return 1; } img.columns = o == "columns"; }
        else if (a == "--marker") img.marker = true;
        else if (a == "--fcm" || a == "--ncm") { cellSet = true; cells.ncm = a == "--ncm"; }
        else if (a == "--palette") {
            std::string v = need("B,L");
            auto c = v.find(',');
            long b, l;
            if (c == std::string::npos || !parseNum(v.substr(0, c), b) || !parseNum(v.substr(c + 1), l) || b < 0 || b > 255 || l < 1 || l > 15) {
                std::cerr << "font45: --palette needs B,L (an entry 0-255, 1-15 levels)\n"; return 1;
            }
            cells.base = (int)b; cells.levels = (int)l;
        }
        else if (a == "--gradient") { long v; if (!parseNum(need("ramps"), v) || v < 1 || v > 16) { std::cerr << "font45: --gradient is 1-16 ramps\n"; return 1; } cells.gradient = (int)v; }
        else if (a == "--shadow") { long v; if (!parseNum(need("an entry"), v) || v < 0 || v > 255) { std::cerr << "font45: --shadow needs a palette entry\n"; return 1; } cells.shadow = (int)v; }
        else if (a == "--edge") { long v; if (!parseNum(need("an entry"), v) || v < 0 || v > 255) { std::cerr << "font45: --edge needs a palette entry\n"; return 1; } cells.edge = (int)v; }
        else if (a == "--segments") { long v; if (!parseNum(need("7, 14 or 16"), v) || (v != 7 && v != 14 && v != 16)) { std::cerr << "font45: --segments is 7, 14 or 16\n"; return 1; } segments = (int)v; }
        else if (a == "--no-ghost") ghost = false;
        else if (a == "--pack") { if (!parseNum(need("an address"), packAt) || packAt < 0 || packAt > 0xFFFFFFF) { std::cerr << "font45: --pack needs a 28-bit address\n"; return 1; } }
        else if (a == "--invert") img.invert = true;
        else if (a == "--baseline") { long v; if (!parseNum(need("a row"), v) || v < 0 || v > 255) { std::cerr << "font45: --baseline needs a row\n"; return 1; } img.baseline = (int)v; }
        else if (a == "--upper") upperSet = true;
        else if (a == "--center") center = true;
        else if (a == "--scale") { long v; if (!parseNum(need("1-16"), v) || v < 1 || v > 16) { std::cerr << "font45: --scale is 1-16\n"; return 1; } scale = (int)v; }
        else if (a == "--text") text = need("a sample line");
        else if (a == "--encoding") encoding = need("an encoding (petscii, ascii, screencode)");
        else if (a == "--from") from = need("an order (screencode, petscii, ascii)");
        else if (a == "--charset") charset = need("an order (ascii, screencode, petscii)");
        else if (a == "--count") { long v; if (!parseNum(need("256 or 512"), v) || (v != 256 && v != 512)) { std::cerr << "font45: --count is 256 or 512\n"; return 1; } count = (int)v; }
        else if (a == "--bpp") { long v; if (!parseNum(need("1, 2 or 4"), v) || (v != 1 && v != 2 && v != 4)) { std::cerr << "font45: --bpp is 1, 2 or 4\n"; return 1; } bpp = (int)v; }
        else if (a == "--proportional") proportional = true;
        else if (a == "--fixed") { long v; if (!parseNum(need("a width"), v) || v < 1 || v > 255) { std::cerr << "font45: --fixed needs a width 1-255\n"; return 1; } fixedW = (int)v; }
        else if (a == "--range") {
            std::string r = need("A-B");
            auto dash = r.find('-', 1);
            if (dash == std::string::npos || !parseNum(r.substr(0, dash), lo) || !parseNum(r.substr(dash + 1), hi) || lo > hi || hi > 255) {
                std::cerr << "font45: --range needs A-B (0-255)\n"; return 1;
            }
        } else if (a == "--map") {
            std::string m = need("FROM=TO");
            auto eq = m.find('=');
            long f, t;
            if (eq == std::string::npos || !parseNum(m.substr(0, eq), f) || !parseNum(m.substr(eq + 1), t)) {
                std::cerr << "font45: --map needs FROM=TO (codes)\n"; return 1;
            }
            maps.push_back({(int)f, (int)t});
        } else if (a == "--bold") bold = true;
        else if (a == "--italic") italic = true;
        else if (a == "--outline") outline = true;
        else if (a == "--load-at") { if (!parseNum(need("an address"), loadAt) || loadAt < 0 || loadAt > 0xFFFF) { std::cerr << "font45: --load-at needs an address 0-$FFFF\n"; return 1; } }
        else if (!a.empty() && a[0] == '-') { std::cerr << "font45: unknown option " << a << "\n"; return 1; }
        else if (input.empty()) input = a;
        else { std::cerr << "font45: one font at a time (" << a << ")\n"; return 1; }
    }
    if (input.empty() && !segments) { std::cerr << "font45: no font given\n"; return 1; }

    std::vector<uint8_t> data;
    if (segments) {
        if (!input.empty()) { std::cerr << "font45: --segments makes a font: no input (" << input << ")\n"; return 1; }
        input = std::to_string(segments) + "-segment";
        format = "segments";
    } else {
        if (!readFile(input, data)) { std::cerr << "font45: cannot read " << input << "\n"; return 1; }
        if (format.empty()) format = font45::formatOf(input);
    }
    if (cells.ncm && cellSet && cells.base + cells.levels * std::max(1, cells.gradient) - 1 > 15)
        std::cerr << "font45: warning: --ncm's entries are 0-15 (a character's 16): the ramp goes past 15\n";
    font45::Font f;
    font45::VectorFont strokes;   // (a Hershey font's)
    std::string err;
    bool ok;
    img.proportional = proportional;
    // (font45's own binary fonts and MEGA65 ROM images have charsets' extensions)
    bool f4 = data.size() > 4 && ((data[0] == 'F' && data[1] == '4') || (data[2] == 'F' && data[3] == '4'));
    if (format == "charset" && f4) format = "font45bin";
    if (format == "charset" && data.size() == 131072) format = "rom";
    if (format == "segments") ok = font45::makeSegmentFont(segments, size, ghost, f, err);
    else if (format == "bdf") ok = font45::readBDF(data, f, err);
    else if (format == "truetype") ok = font45::readTrueType(data, size, f, err);
    else if (format == "hershey") {
        ok = font45::readHershey(std::string(data.begin(), data.end()), img.first, sizeSet ? size : 0, strokes, err);
        if (ok) f = font45::rasterize(strokes);
    }
    else if (format == "vfn") {
        ok = font45::readVfn(data, strokes, err);
        if (ok) f = font45::rasterize(strokes);
    }
    else if (format == "image") ok = font45::readImage(data, img, f, err);
    else if (format == "rom") ok = font45::readRom(data, upperSet, f, err);
    else if (format == "font45bin") ok = font45::readFont45(data, f, err);
    else if (format == "font45") ok = font45::readFont45Source(std::string(data.begin(), data.end()), f, err);
    else if (format == "psf") ok = font45::readPSF(data, f, err);
    else if (format == "charset") ok = font45::readCharset(data, f, err, tall);
    else if (format == "text") ok = font45::readGlyphText(std::string(data.begin(), data.end()), f, err);
    else { std::cerr << "font45: " << input << ": an unknown format (--format bdf, psf, charset, text, truetype, hershey, vfn, image, rom, font45)\n"; return 1; }
    if (!ok) { std::cerr << "font45: " << input << ": " << err << "\n"; return 1; }
    font45::Order fromOrder, encOrder;
    if (!parseOrder(from, fromOrder)) { std::cerr << "font45: --from is screencode, petscii or ascii\n"; return 1; }
    if (!parseOrder(encoding, encOrder)) { std::cerr << "font45: --encoding is petscii, ascii or screencode\n"; return 1; }
    if (format == "charset" || format == "rom") font45::decodeCharset(f, format == "rom" ? font45::Order::ScreenCode : fromOrder);
    // (a <font.h> font's codes are the program's: PETSCII unless told; an 8x8
    // charset's order is --charset's, from the character codes)
    // (font45's own fonts are in their codes already)
    bool own = format == "font45" || format == "font45bin";
    // (a .vfn's characters are ASCII, as the font's codes)
    // (a glyph set's preview too: in the codes convert gives it, #1291)
    if (charset.empty() && (cmd == "convert" || (cmd == "preview" && cellSet)) && !own && !vfn) font45::reencode(f, encOrder);

    for (auto [from, to] : maps) {
        font45::remap(f, from, to);
        if (strokes.glyphs.count(from)) strokes.glyphs[to] = strokes.glyphs[from];
    }
    if (lo >= 0) {
        font45::keepRange(f, (int)lo, (int)hi);
        for (auto it = strokes.glyphs.begin(); it != strokes.glyphs.end();)
            it = it->first < lo || it->first > hi ? strokes.glyphs.erase(it) : std::next(it);
    }
    // (a variant is of the bitmap: a Hershey font's then filled, not stroked)
    if (bold || italic || outline) strokes.glyphs.clear();
    if (bold) font45::makeBold(f);
    if (italic) font45::makeItalic(f);
    if (outline) font45::makeOutline(f);

    if (cmd == "list") { std::cout << font45::describe(f); return 0; }
    if (cmd == "preview") {
        if (output.empty()) { std::cerr << "font45: no output (-o FILE.png)\n"; return 1; }
        if (f.glyphs.empty()) { std::cerr << "font45: no glyphs left (--range)\n"; return 1; }
        // (a sample text in the font's codes: PETSCII's letters for font45's PETSCII fonts)
        std::string sample = text;
        if (own) {
            bool petscii = f.glyphs.count(0xC1) && !f.glyphs.count('a');
            if (petscii)
                for (auto& ch : sample) {
                    unsigned char u = (unsigned char)ch;
                    if (u >= 'A' && u <= 'Z') ch = (char)(u - 'A' + 0xC1);
                    else if (u >= 'a' && u <= 'z') ch = (char)(u - 'a' + 'A');
                }
        }
        std::vector<uint8_t> png;
        if (cellSet) {
            // a glyph set (#1291): made as convert makes it, then drawn back from its bytes as the VIC-IV shows them
            if (bpp || !charset.empty()) { std::cerr << "font45: preview --fcm / --ncm: not with --bpp or --charset\n"; return 1; }
            int first = lo >= 0 ? (int)lo : f.glyphs.begin()->first, last = hi >= 0 ? (int)hi : f.glyphs.rbegin()->first;
            if (first > 255 || last > 255) { std::cerr << "font45: codes above 255 (" << last << "): --range to choose 256 of them\n"; return 1; }
            cells.tall = tall;
            if (!own) {                          // (the sample in the set's codes, as a program's string would be)
                std::string enc;
                for (unsigned char ch : sample) {
                    int code = font45::encodeChar(ch, encOrder);
                    if (code >= 0) enc += (char)code;
                }
                sample = enc;
            }
            if (!font45::writeCellPreview(font45::cellData(f, cells, proportional, first, last), scale, sample, png, err)) {
                std::cerr << "font45: " << err << "\n";
                return 1;
            }
            if (!writeBytes(output, png)) { std::cerr << "font45: cannot write " << output << "\n"; return 1; }
            std::cout << "font45: " << input << ": a glyph set, " << (cells.ncm ? "NCM" : "FCM") << (tall ? " (tall)" : "") << ", "
                      << (last - first + 1) << " glyphs -> " << output << std::endl;
            return 0;
        }
        if (!font45::writePreview(f, bpp ? (1 << bpp) - 1 : 0, scale, sample, png, err)) { std::cerr << "font45: " << err << "\n"; return 1; }
        if (!writeBytes(output, png)) { std::cerr << "font45: cannot write " << output << "\n"; return 1; }
        std::cout << "font45: " << input << ": " << f.glyphs.size() << " glyphs -> " << output << std::endl;
        return 0;
    }

    if (output.empty()) { std::cerr << "font45: no output (-o FILE)\n"; return 1; }
    if (form.empty()) {
        std::string e = extOf(output);
        form = (e == "c" || e == "h") ? "c" : (e == "s45" || e == "asm" || e == "s") ? "asm" : "bin";
    }
    if (name.empty()) name = baseName(output);
    if (f.glyphs.empty()) { std::cerr << "font45: no glyphs left (--range)\n"; return 1; }

    std::vector<uint8_t> out;
    std::string what;
    bool isFont = charset.empty();
    if (vfn) {
        if (!charset.empty() || bpp || cellSet || packAt >= 0 || loadAt >= 0 || form != "bin") {
            std::cerr << "font45: --vfn writes a .vfn file for tgi_load_vectorfont: not with --charset, --bpp, --fcm / --ncm, "
                         "--pack, --load-at, --c or --asm\n";
            return 1;
        }
        const bool stroked = !strokes.glyphs.empty();
        const font45::VectorFont vf = stroked ? strokes : font45::fillStrokes(f);
        if (!font45::vfnData(vf, out, err)) { std::cerr << "font45: " << input << ": " << err << "\n"; return 1; }
        int n = 0;
        for (int c = 0x20; c <= 0x7E; c++) n += vf.glyphs.count(c) ? 1 : 0;
        what = std::string("a vector font (.vfn), ") + (stroked ? "stroked" : "filled") + ", " + std::to_string(n) +
               " of the 95 characters $20-$7E, " + std::to_string(vf.top) + " up and " + std::to_string(vf.bottom) +
               " down from the baseline";
        if (!writeBytes(output, out)) { std::cerr << "font45: cannot write " << output << "\n"; return 1; }
        std::cout << "font45: " << input << ": " << what << ", " << out.size() << " bytes -> " << output << std::endl;
        return 0;
    }
    if (!isFont) {
        font45::Order order;
        if (charset == "ascii") order = font45::Order::Ascii;
        else if (charset == "screencode") order = font45::Order::ScreenCode;
        else if (charset == "petscii") order = font45::Order::Petscii;
        else { std::cerr << "font45: --charset is ascii, screencode or petscii\n"; return 1; }
        if (tall) {
            if (count != 256) { std::cerr << "font45: --tall: 256 characters (CHARY16 shows the character ROM's 4 KB)\n"; return 1; }
            if (f.height > 16) std::cerr << "font45: warning: glyphs " << f.height << " rows high: the top 16 used\n";
            out = font45::charset8x16(f, order, center);
            what = "an 8x16 charset (CHARY16), 256 characters, " + charset + " order";
        } else {
            if (f.height > 8) std::cerr << "font45: warning: glyphs " << f.height << " rows high: the top 8 used (--tall: 8x16)\n";
            out = font45::charset8x8(f, order, count, center);
            what = "an 8x8 charset, " + std::to_string(count) + " characters, " + charset + " order";
        }
    } else {
        if (!bpp) bpp = 1;
        int first = lo >= 0 ? (int)lo : f.glyphs.begin()->first, last = hi >= 0 ? (int)hi : f.glyphs.rbegin()->first;
        if (first > 255 || last > 255) {
            std::cerr << "font45: codes above 255 (" << last << "): --range to choose 256 of them\n";
            return 1;
        }
        if (f.height > 255) { std::cerr << "font45: glyphs over 255 rows high\n"; return 1; }
        if (tall && !cellSet && format != "charset") {
            std::cerr << "font45: --tall is for --charset (8x16 characters) or --fcm / --ncm (16-row cells)\n";
            return 1;
        }
        if (cellSet) {
            cells.tall = tall;
            out = font45::cellData(f, cells, proportional, first, last);
            what = std::string(proportional ? "a proportional" : "a fixed") + " glyph set, " + (cells.ncm ? "NCM" : "FCM") +
                   (tall ? (cells.ncm ? " 16x16 (CHARY16)" : " 8x16 (CHARY16)") : "") +
                   " characters " + std::to_string(out[10]) + " x " + std::to_string(out[11]) + " a glyph, codes " +
                   std::to_string(first) + "-" + std::to_string(last);
        } else {
            out = font45::fontData(f, bpp, proportional, first, last, fixedW);
            what = std::string(proportional ? "a proportional" : "a fixed") + " font, " + std::to_string(bpp) +
                   " bpp, codes " + std::to_string(first) + "-" + std::to_string(last) + ", " + std::to_string(f.height) +
                   " rows";
        }
    }

    if (packAt >= 0) {
        auto pk = pack45::pack(out, (uint32_t)packAt);
        what += ", packed to unpack at $" + [&] { char b[16]; std::snprintf(b, sizeof b, "%lX", packAt); return std::string(b); }() +
                " (" + std::to_string(out.size()) + " bytes)";
        out = pk.stream;
        isFont = false;
    }
    if (form == "c") {
        std::string h = output;
        auto dot = h.find_last_of('.');
        h = (dot == std::string::npos ? h : h.substr(0, dot)) + ".h";
        if (!writeFile(output, font45::asC(out, name, what)) || !writeFile(h, font45::asHeader(out, name, what, isFont))) {
            std::cerr << "font45: cannot write " << output << "\n"; return 1;
        }
    } else if (form == "asm") {
        if (!writeFile(output, font45::asAsm(out, name, what))) { std::cerr << "font45: cannot write " << output << "\n"; return 1; }
    } else {
        if (!writeBytes(output, font45::asBinary(out, (int)loadAt))) { std::cerr << "font45: cannot write " << output << "\n"; return 1; }
    }
    std::cout << "font45: " << input << ": " << what << ", " << out.size() << " bytes -> " << output << std::endl;
    return 0;
}
