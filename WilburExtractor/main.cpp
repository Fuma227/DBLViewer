// DBL unpack/import tool (glTF + PNG). MSVC: cl /EHsc /utf-8 /O2 main.cpp
#define _CRT_SECURE_NO_WARNINGS
#define NOMINMAX
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <cmath>
#include <cstdarg>
#include <string>
#include <vector>
#include <map>
#include <utility>
#include <algorithm>
#include <array>
#include <set>
#ifdef _WIN32
#include <windows.h>
#include <commdlg.h>
#include <wincodec.h>
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "windowscodecs.lib")
#endif
using std::string; using std::vector;
typedef vector<uint8_t> Bytes;

static Bytes g;                       // opened DBL
template<class T> T rd(size_t o) { T v{}; if (o + sizeof v <= g.size()) memcpy(&v, &g[o], sizeof v); return v; }
static uint32_t u32(size_t o) { return rd<uint32_t>(o); }
static uint16_t u16(size_t o) { return rd<uint16_t>(o); }
static float    f32(size_t o) { return rd<float>(o); }
static string fmt(const char* f, ...) { char b[1024]; va_list a; va_start(a, f); vsnprintf(b, sizeof b, f, a); va_end(a); return b; }

static FILE* fopenU(const string& p, const char* mode) {
#ifdef _WIN32
    wchar_t w[1024] = L"", m[8] = L"";
    MultiByteToWideChar(CP_UTF8, 0, p.c_str(), -1, w, 1024); MultiByteToWideChar(CP_UTF8, 0, mode, -1, m, 8);
    return _wfopen(w, m);
#else
    return fopen(p.c_str(), mode);
#endif
}
static bool readFile(const string& p, Bytes& out) {
    FILE* f = fopenU(p, "rb"); if (!f) return false;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    out.assign(n > 0 ? n : 0, 0); if (n > 0) out.resize(fread(out.data(), 1, n, f));
    fclose(f); return true;
}
static bool writeFile(const string& p, const void* d, size_t n) {
    FILE* f = fopenU(p, "wb"); if (!f) return false;
    bool ok = fwrite(d, 1, n, f) == n; return fclose(f) == 0 && ok;
}

// ---------- chunks ----------
struct Chunk { uint16_t type; size_t data, end; };
static vector<Chunk> chunks;
static bool parseDbl() {
    chunks.clear();
    size_t h = 0;
    for (size_t i = 0; i < 8 && i < g.size() && g[i] >= '0' && g[i] <= '9'; i++) h = h * 10 + g[i] - '0';
    int count = u16(h + 24); size_t p = h + 32;
    for (int i = 0; i < count && p + 10 <= g.size(); i++) {
        int flag = u16(p + 2); uint32_t size = u32(p + 4);
        size_t hs = flag == 0x0E || flag == 0x0B ? 64 : flag == 6 ? 42 : flag == 0 ? 10 : 0;
        if (!hs) break;
        size_t e = p + hs + size;
        chunks.push_back({ u16(p), p + hs, e < g.size() ? e : g.size() });
        p = e;
    }
    return !chunks.empty();
}

// ---------- textures (16 bit) ----------
struct Tex { int index; string name; int w, h; size_t data; int fmt; size_t pal; };
static size_t texBytes(int f, int w, int h) { size_t n = (size_t)w * h; return f == 8 ? n / 2 : f == 9 ? n : f == 28 ? n * 4 : n * 2; }
static vector<Tex> findTextures() {
    vector<Tex> out; std::map<string, int> ids; std::map<int, int> frames;
    for (int pass = 0; pass < 2; pass++)
        for (Chunk& c : chunks) {
            bool set = c.type == 130 || c.type == 134;
            if (pass == 0 ? !set : c.type != 135) continue;
            uint32_t n = u32(c.data + (set ? 0 : 12)); if (n > 512) continue;
            for (uint32_t i = 0; i < n; i++) {
                size_t r = c.data + (set ? 56 : 24) + 72 * (size_t)i;
                if (r + 72 > c.end) break;
                string nm((const char*)&g[r + 40], 32); nm = nm.c_str();
                nm = nm.substr(nm.find_last_of("\\/") + 1); nm = nm.substr(0, nm.rfind('.'));
                if (set && !ids.count(nm)) ids[nm] = (int)i;
                int id = set ? (int)i : ids.count(nm) ? ids[nm] : -1, f = u32(r) & ~0x40u;
                int w = u16(r + 16), h = u16(r + 18); size_t d = c.data + u32(r + 12);
                if ((u32(r) & 0x40) || id < 0 || !w || !h || (f != 2 && f != 8 && f != 9 && f != 28) || d + texBytes(f, w, h) > c.end) continue;
                size_t pal = f == 8 || f == 9 ? c.data + u32(r + 28) : 0;
                if (pal && pal + (f == 9 ? 1024 : 64) > c.end) continue;
                out.push_back({ id, fmt("tex%d_%s_f%d", id, nm.c_str(), frames[id]++), w, h, d, f, pal });
            }
        }
    return out;
}
// A1B5G5R5: red is in the low bits
static void decode(uint16_t p, uint8_t* c) {
    int r = p & 31, gr = (p >> 5) & 31, b = (p >> 10) & 31;
    c[0] = uint8_t(r << 3 | r >> 2); c[1] = uint8_t(gr << 3 | gr >> 2); c[2] = uint8_t(b << 3 | b >> 2);
    c[3] = (p & 0x8000) ? 255 : 0;
}
static uint16_t encode(const uint8_t* c) {
    return uint16_t((c[3] > 127 ? 0x8000 : 0) | (c[2] >> 3) << 10 | (c[1] >> 3) << 5 | c[0] >> 3);
}
// Formats: 2 = 16 bit, 28 = RGBA32, 9 = 8-bit palette, 8 = 4-bit palette. In 32-bit colors alpha 128 = opaque.
static uint8_t wide(uint8_t a) { return uint8_t(a >= 128 ? 255 : a * 2); }
// 8-bit indices are stored with bits 3 and 4 swapped relative to the palette
static int swz(int x) { return (x & ~0x18) | ((x & 8) << 1) | ((x & 16) >> 1); }
static Bytes texRgba(const Tex& t) {
    Bytes o(4ull * t.w * t.h); bool anyAlpha = false;
    for (size_t i = 0; i < (size_t)t.w * t.h; i++) {
        if (t.fmt == 2) { decode(u16(t.data + 2 * i), &o[4 * i]); continue; }
        size_t src = t.data + 4 * i;
        if (t.fmt != 28) { int x = t.fmt == 9 ? swz(g[t.data + i]) : (g[t.data + i / 2] >> (i & 1 ? 4 : 0)) & 15; src = t.pal + 4 * (size_t)x; }
        memcpy(&o[4 * i], &g[src], 3); o[4 * i + 3] = wide(g[src + 3]); anyAlpha |= g[src + 3] != 0;
    }
    if (t.fmt != 2 && !anyAlpha) for (size_t i = 3; i < o.size(); i += 4) o[i] = 255;
    return o;
}
// 16 and 32 bit textures; palette textures are written by rebuildPalette
static bool writeTex(const Tex& t, const Bytes& in) {
    const Bytes old = texRgba(t); bool changed = false;
    for (size_t i = 0; i < (size_t)t.w * t.h; i++) {
        const uint8_t* c = &in[4 * i];
        if (!memcmp(&old[4 * i], c, 4)) continue;
        changed = true;
        if (t.fmt == 2) { uint16_t v = encode(c); memcpy(&g[t.data + 2 * i], &v, 2); }
        else if (t.fmt == 28) { memcpy(&g[t.data + 4 * i], c, 3); g[t.data + 4 * i + 3] = uint8_t((c[3] + 1) / 2); }
    }
    return changed;
}
static void be32(Bytes& b, uint32_t v) { for (int s = 24; s >= 0; s -= 8) b.push_back(uint8_t(v >> s)); }
static void pngChunk(Bytes& out, const char* type, const Bytes& d) {
    static uint32_t tab[256];
    if (!tab[1]) for (uint32_t n = 0; n < 256; n++) { uint32_t c = n; for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1))); tab[n] = c; }
    be32(out, (uint32_t)d.size()); size_t s = out.size();
    out.insert(out.end(), type, type + 4); out.insert(out.end(), d.begin(), d.end());
    uint32_t c = ~0u;
    for (size_t i = s; i < out.size(); i++) c = tab[(c ^ out[i]) & 255] ^ (c >> 8);
    be32(out, ~c);
}
static bool writePng(const string& path, const Tex& t, bool& holes) {
    const Bytes px = texRgba(t); holes = false;
    for (size_t i = 3; i < px.size(); i += 4) if (px[i] == 0) holes = true;
    Bytes raw, z = { 0x78, 0x01 }, hdr, out = { 0x89,'P','N','G',13,10,26,10 };
    for (int y = 0; y < t.h; y++) {
        raw.push_back(0);
        raw.insert(raw.end(), px.begin() + 4ull * y * t.w, px.begin() + 4ull * (y + 1) * t.w);
    }
    for (size_t p = 0; p < raw.size(); p += 65535) {
        size_t n = raw.size() - p < 65535 ? raw.size() - p : 65535;
        z.push_back(p + n == raw.size()); z.push_back(n & 255); z.push_back(uint8_t(n >> 8)); z.push_back(~n & 255); z.push_back(uint8_t(~n >> 8));
        z.insert(z.end(), raw.begin() + p, raw.begin() + p + n);
    }
    uint32_t a = 1, b = 0; for (uint8_t v : raw) { a = (a + v) % 65521; b = (b + a) % 65521; }
    be32(z, b << 16 | a);
    be32(hdr, t.w); be32(hdr, t.h); hdr.insert(hdr.end(), { 8, 6, 0, 0, 0 });
    pngChunk(out, "IHDR", hdr); pngChunk(out, "IDAT", z); pngChunk(out, "IEND", Bytes());
    return writeFile(path, out.data(), out.size());
}
static bool loadImage(const Bytes& file, int& w, int& h, Bytes& rgba) {
    bool ok = false;
#ifdef _WIN32
    IWICImagingFactory* f = 0; IWICStream* s = 0; IWICBitmapDecoder* d = 0; IWICBitmapFrameDecode* fr = 0; IWICFormatConverter* cv = 0;
    UINT W = 0, H = 0;
    if (!file.empty()
        && SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, 0, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f)))
        && SUCCEEDED(f->CreateStream(&s)) && SUCCEEDED(s->InitializeFromMemory((BYTE*)file.data(), (DWORD)file.size()))
        && SUCCEEDED(f->CreateDecoderFromStream(s, 0, WICDecodeMetadataCacheOnDemand, &d)) && SUCCEEDED(d->GetFrame(0, &fr))
        && SUCCEEDED(f->CreateFormatConverter(&cv))
        && SUCCEEDED(cv->Initialize(fr, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, 0, 0, WICBitmapPaletteTypeCustom))
        && SUCCEEDED(cv->GetSize(&W, &H))) {
        w = W; h = H; rgba.resize(4ull * W * H);
        ok = SUCCEEDED(cv->CopyPixels(0, W * 4, (UINT)rgba.size(), rgba.data()));
    }
    if (cv) cv->Release(); if (fr) fr->Release(); if (d) d->Release(); if (s) s->Release(); if (f) f->Release();
#endif
    return ok;
}

// ---------- model ----------
struct VB { size_t data; uint32_t count, stride; int nrm, col, uv[2], slot; };
struct Tri { int vb; uint32_t v[3]; int mat; };
struct Bone { string name; int parent; float world[16]; int src; float follow[3]; };   // helper: follows bone src
struct Mesh {
    size_t base; vector<VB> vbs; vector<Tri> tris; uint32_t indices;
    vector<Bone> bones; vector<int> matTex;
    std::map<std::pair<int, uint32_t>, std::map<int, int>> pal;   // vertex -> (slot -> bone)
};
// Draw table truncated: read the rest of the indices as one strip
static void recover(Mesh& m, int vb, size_t ib, uint32_t from) {
    VB b = m.vbs[vb]; if (b.nrm < 0) return;
    auto at = [&](uint32_t n, int off) { return f32(b.data + (size_t)n * b.stride + off); };
    auto edge = [&](const VB& q, const uint32_t* v) {
        float best = 0;
        for (int a = 0; a < 3; a++) {
            float d = 0;
            for (int j = 0; j < 12; j += 4) { float x = f32(q.data + (size_t)v[a] * q.stride + j) - f32(q.data + (size_t)v[(a + 1) % 3] * q.stride + j); d += x * x; }
            best = fmaxf(best, sqrtf(d));
        }
        return best;
        };
    float limit = 0; for (Tri& t : m.tris) limit = fmaxf(limit, edge(m.vbs[t.vb], t.v));
    for (uint32_t k = from; k + 2 < m.indices; k++) {
        uint32_t x[3]; for (int j = 0; j < 3; j++) x[j] = u16(ib + 2ull * (k + j));
        if (x[0] == x[1] || x[1] == x[2] || x[0] == x[2] || x[0] >= b.count || x[1] >= b.count || x[2] >= b.count || edge(b, x) > limit) continue;
        float e[3], f[3], n[3];
        for (int j = 0; j < 3; j++) {
            e[j] = at(x[1], 4 * j) - at(x[0], 4 * j); f[j] = at(x[2], 4 * j) - at(x[0], 4 * j);
            n[j] = at(x[0], b.nrm + 4 * j) + at(x[1], b.nrm + 4 * j) + at(x[2], b.nrm + 4 * j);
        }
        if ((e[1] * f[2] - e[2] * f[1]) * n[0] + (e[2] * f[0] - e[0] * f[2]) * n[1] + (e[0] * f[1] - e[1] * f[0]) * n[2] < 0) std::swap(x[0], x[1]);
        m.tris.push_back({ vb, { x[0], x[1], x[2] }, -1 });
    }
}
// 240-byte bone records
static vector<Bone> readBones(size_t s, size_t end) {
    vector<Bone> bones;
    for (size_t i = 0; i < 256 && s + 240 * (i + 1) <= end; i++) {
        size_t r = s + 240 * i;
        Bone bn; bn.name = string((const char*)&g[r + 176], 16).c_str();
        bn.parent = i ? (int)u32(r + 196) : -1;
        // +200: 1F, index, type, percent x3, source bone. Type 0 = one percent, type 1 = twist, swing, swing
        bn.src = -1; bn.follow[0] = bn.follow[1] = bn.follow[2] = 0;
        if (g[r + 200] == 0x1F && g[r + 202] < 2) {
            bool xyz = g[r + 202] == 1;
            float twist = g[r + 203] / 100.f, sx = xyz ? g[r + 204] / 100.f : twist, sy = xyz ? g[r + 205] / 100.f : twist;
            if (twist > 0 || sx > 0 || sy > 0) { bn.src = g[r + 206]; bn.follow[0] = sx; bn.follow[1] = sy; bn.follow[2] = twist; }
        }
        if (bn.name.empty() || (i && (bn.parent < 0 || bn.parent > 255))) break;
        memcpy(bn.world, &g[r], 64);
        bool ok = f32(r + 60) == 1.f && f32(r + 12) == 0 && f32(r + 28) == 0 && f32(r + 44) == 0;
        for (int k = 0; k < 16; k++) ok &= std::isfinite(bn.world[k]) && fabsf(bn.world[k]) < 1e6f;
        for (char ch : bn.name) ok &= ch >= 32 && ch < 127;
        if (!ok) break;
        bn.world[3] = bn.world[7] = bn.world[11] = 0; bn.world[15] = 1;
        bones.push_back(bn);
    }
    for (Bone& bn : bones) if (bn.parent >= (int)bones.size()) bn.parent = 0;
    return bones;
}
static vector<Mesh> findMeshes() {
    vector<Mesh> out;
    for (const Chunk& c : chunks)
        for (size_t b = c.data; b + 76 <= c.end; b += 2) {
            if (u32(b) != 0xDEADBEEF) continue;
            uint32_t h[19]; for (int i = 0; i < 19; i++) h[i] = u32(b + 4 + 4 * i);
            if (h[18] != 101 || !h[2] || h[2] > 64 || h[14] > 4096) continue;
            Mesh m; m.base = b; m.indices = h[17];
            for (uint32_t i = 0; i < h[2]; i++) {
                size_t d = b + h[3] + 16ull * i;
                VB v{ b + u32(d), u32(d + 4), u32(d + 8), -1, -1, { -1, -1 }, -1 };
                if (v.stride < 12 || v.stride > 256 || v.data > c.end || v.count > (c.end - v.data) / v.stride) break;
                m.vbs.push_back(v);
            }
            if (m.vbs.size() != h[2]) continue;
            std::map<uint32_t, size_t> declVb;
            for (uint32_t i = 0; i < h[6] && i < 64; i++) {   // D3D9 vertex declarations
                size_t r = b + h[7] + 20ull * i, e = b + u32(r + 8); uint32_t k = u32(r + 16);
                if (k >= m.vbs.size()) continue;
                declVb[i] = k; VB& v = m.vbs[k];
                for (int n = 0; n < 16 && e + 8 <= c.end && u16(e) != 255; n++, e += 8) {
                    int off = u16(e + 2), type = g[e + 4], use = g[e + 6], ui = g[e + 7];
                    if (off + 4 > (int)v.stride) continue;
                    if (use == 0 && type == 3) v.slot = off + 12;
                    if (use == 3 && type == 2) v.nrm = off;
                    if (use == 10) v.col = off;
                    if (use == 5 && ui < 2) v.uv[ui] = off;
                }
            }
            size_t ib = b + h[16], vb = 0; uint32_t tail = 0; bool cut = false;
            for (uint32_t d = 0; d < h[14]; d++) {
                size_t r = b + h[15] + 40ull * d;
                if (r + 40 > c.end) { cut = true; break; }
                uint32_t start = u32(r + 20), prim = u32(r + 32), palId = u32(r + 16);
                if (declVb.count(u32(r + 8))) vb = declVb[u32(r + 8)];
                if (u32(r + 36) != 5 || (uint64_t)start + prim + 2 > h[17]) continue;
                tail = start + prim + 2;
                std::map<int, int> slots;
                if (palId < h[10]) {
                    size_t e = b + h[11] + 8ull * palId, p = b + u32(e + 4);
                    for (uint32_t k = 0; k < u32(e) && k < 64 && p + 2 * k + 1 < g.size(); k++) slots[g[p + 2 * k + 1]] = g[p + 2 * k];
                }
                for (uint32_t k = 0; k < prim; k++) {
                    uint32_t x[3]; for (int j = 0; j < 3; j++) x[j] = u16(ib + 2ull * (start + k + j));
                    if (x[0] == x[1] || x[1] == x[2] || x[0] == x[2]) continue;
                    if (x[0] >= m.vbs[vb].count || x[1] >= m.vbs[vb].count || x[2] >= m.vbs[vb].count) continue;
                    if (k & 1) std::swap(x[0], x[1]);
                    m.tris.push_back({ (int)vb, { x[0], x[1], x[2] }, (int)u32(r + 4) });
                    for (int j = 0; j < 3; j++) m.pal.insert({ { (int)vb, x[j] }, slots });
                }
            }
            if (cut && ib + 2ull * h[17] <= c.end) recover(m, (int)vb, ib, tail);
            for (uint32_t i = 0; i < h[12] && i < 256; i++) {
                uint32_t ctx = u32(b + h[13] + 32ull * i + 12); int t = -1;
                for (const Chunk& tc : chunks) if (tc.type == 103 && ctx < u16(tc.data)) { size_t e = tc.data + u32(tc.data + 4 + 4 * ctx); if (u32(e + 4) >= 1 && u32(e + 4) < 16) t = u16(e + 8); }
                m.matTex.push_back(t);
            }
            bool skinned = false; for (VB& v : m.vbs) skinned |= v.slot >= 0;
            if (!cut && skinned) {   // bone records follow the draw table, maybe after padding
                size_t table = b + h[15] + 40ull * h[14];
                for (size_t pad = 0; pad < 16; pad += 4) {
                    vector<Bone> found = readBones(table + pad, c.end);
                    if (found.size() > m.bones.size()) m.bones = found;
                }
                if (b >= 0x90 && u32(b - 0x90 + 116) == 0x90) {   // header pointer to the bones (rebuilt DBL)
                    vector<Bone> found = readBones(b - 0x90 + u32(b - 0x90 + 132), c.end);
                    if (found.size() > m.bones.size()) m.bones = found;
                }
            }
            if (!m.tris.empty()) out.push_back(m);
        }
    return out;
}

// ---------- scene ----------
struct Inst { size_t rec; int object, variant; string name; };
static vector<size_t> findObjects() {
    vector<size_t> o;
    for (const Chunk& c : chunks) if (c.type >= 32 && c.type <= 36) for (int i = 0, n = u16(c.data); i < n; i++) o.push_back(c.data + u32(c.data + 4 + 4ull * i));
    return o;
}
static vector<Inst> findInstances(size_t objects) {
    vector<Inst> out;
    for (const Chunk& c : chunks) if (c.type == 96)
        for (size_t r = c.data + 0xE0; r + 240 <= c.end; r += 240) {
            string n((const char*)&g[r], 32); n = n.c_str(); uint32_t i = u32(r + 0x9C);   // object index starts at 0
            if (n.size() < 2 || (unsigned char)n[0] < 32 || i >= objects || f32(r + 0x20 + 60) != 1.f) continue;
            bool ok = true; for (int k = 0; k < 16; k++) ok &= std::isfinite(f32(r + 0x20 + 4 * k));
            if (ok) out.push_back({ r, (int)i, u16(r + 0xC0), n });
        }
    return out;
}

// ---------- matrices (column-major, affine) ----------
static void inverse(const float* m, float* o) {
    float a = m[0], b = m[4], c = m[8], d = m[1], e = m[5], f = m[9], x = m[2], y = m[6], z = m[10];
    float det = a * (e * z - f * y) - b * (d * z - f * x) + c * (d * y - e * x), k = fabsf(det) > 1e-12f ? 1 / det : 0;
    float r[16] = { (e * z - f * y) * k, (f * x - d * z) * k, (d * y - e * x) * k, 0, (c * y - b * z) * k, (a * z - c * x) * k, (b * x - a * y) * k, 0, (b * f - c * e) * k, (c * d - a * f) * k, (a * e - b * d) * k, 0, 0,0,0,1 };
    for (int i = 0; i < 3; i++) r[12 + i] = -(r[i] * m[12] + r[4 + i] * m[13] + r[8 + i] * m[14]);
    memcpy(o, r, 64);
}
static void mul(const float* a, const float* b, float* o) {
    for (int c = 0; c < 4; c++) for (int r = 0; r < 4; r++) { float s = 0; for (int k = 0; k < 4; k++) s += a[4 * k + r] * b[4 * c + k]; o[4 * c + r] = s; }
}

// ---------- glTF export ----------
static string join(const vector<string>& v) { string s = "["; for (size_t i = 0; i < v.size(); i++) s += (i ? "," : "") + v[i]; return s + "]"; }
static string esc(const string& s) { string o; for (unsigned char c : s) { if (c == '"' || c == '\\') o += '\\'; o += c < 32 || c > 126 ? '_' : (char)c; } return o; }

struct Writer {
    Bytes bin; vector<string> views, acc;
    int add(const void* d, size_t bytes, size_t count, int ctype, const char* type, const string& extra = "") {
        while (bin.size() % 4) bin.push_back(0);
        views.push_back(fmt("{\"buffer\":0,\"byteOffset\":%zu,\"byteLength\":%zu}", bin.size(), bytes));
        bin.insert(bin.end(), (const uint8_t*)d, (const uint8_t*)d + bytes);
        acc.push_back(fmt("{\"bufferView\":%zu,\"componentType\":%d,\"count\":%zu,\"type\":\"%s\"", views.size() - 1, ctype, count, type) + extra + "}");
        return (int)acc.size() - 1;
    }
};
// ---------- animations (.mdb) ----------
// +0x60: u16 motion count; +0x6C: self-relative table (target = pos + value + 1).
// Motion: char name[16], u16 frames, u16 bones, ..., then per bone {u32 mask, rel bone name, rel data}.
// Data: per set bit of mask {u32 keys, rel offset, f32 value or scale}; key = {u16 time (frame*10), s16 value}.
// Bits: 0-2 translation offset, 3-5 scale, 6-9 quaternion xyzw (applied after the rest rotation).
static Bytes mdb;
template<class T> T md(size_t o) { T v{}; if (o + sizeof v <= mdb.size()) memcpy(&v, &mdb[o], sizeof v); return v; }
static size_t rel(size_t o) { return o + md<int32_t>(o) + 1; }
typedef std::map<int, float> Curve;                        // time -> value
typedef std::map<string, std::map<int, Curve>> Motion;     // bone -> channel -> curve
typedef vector<std::pair<string, Motion>> Motions;
static string lower(string s) { for (char& c : s) if (c >= 'A' && c <= 'Z') c += 32; return s; }
static string text16(size_t o) { string r; for (size_t i = o; i < o + 16 && i < mdb.size() && mdb[i]; i++) r += (char)mdb[i]; return r; }
// The chunk after the motions lists the action names (WALK, RUN...) in the same order: u32 count, relative offsets
static string actionName(int i) {
    size_t c = 0x60 + (size_t)md<uint32_t>(0x24) + 64;
    if ((uint32_t)i >= md<uint32_t>(c)) return "";
    string r; for (size_t o = rel(c + 4 + 4 * (size_t)i); o < mdb.size() && mdb[o] && r.size() < 48; o++) r += (char)mdb[o];
    return r;
}
static Motions readMotions() {
    Motions out;
    int count = md<uint16_t>(0x60);
    for (int i = 0; i < count; i++) {
        size_t t = rel(0x6C + 4 * (size_t)i);
        if (t + 24 >= mdb.size()) continue;
        int bones = md<uint16_t>(t + 18);
        if (bones < 1 || bones > 512) continue;
        size_t first = 0;
        for (size_t p = t + 24; p < t + 600 && p + 12 * (size_t)bones <= mdb.size() && !first; p++) {
            bool ok = true;
            for (int k = 0; k < bones && ok; k++) {
                size_t e = p + 12 * (size_t)k, b = rel(e + 4), d = rel(e + 8);
                ok = md<uint32_t>(e) < 0x1000 && b > 0x60 && b < t + 20 && d > 0x60 && d < mdb.size();
            }
            if (ok) first = p;
        }
        if (!first) continue;
        Motion m;
        for (int k = 0; k < bones; k++) {
            size_t e = first + 12 * (size_t)k, o = rel(e + 8); uint32_t mask = md<uint32_t>(e);
            auto& ch = m[lower(text16(rel(e + 4))).substr(0, 15)];   // DBL keeps 15 characters
            for (int bit = 0; bit < 10; bit++) {
                if (!(mask >> bit & 1)) continue;
                uint32_t n = md<uint32_t>(o); float v = md<float>(o + 8);
                if (!n) ch[bit][0] = v;
                else {
                    size_t keys = rel(o + 4);
                    for (uint32_t j = 0; j < n && j < 65536 && keys + 4 * (size_t)j + 4 <= mdb.size(); j++)
                        ch[bit][md<uint16_t>(keys + 4 * j)] = md<int16_t>(keys + 4 * j + 2) * v;
                }
                o += 12;
            }
        }
        string full = actionName(i);
        out.push_back({ fmt("%03d_", i) + (full.empty() ? text16(t) : full), m });
    }
    return out;
}

// ---------- animation replacement ----------
// Offsets inside a motion are self-relative, so a whole source file appended to the target keeps them valid.
// Only the 0x6C table entry of the replaced motion is redirected; the target motion name is kept.
struct MdbDoc { Bytes data; vector<string> names; };
static MdbDoc docA, docB;                                // A is edited, B is the donor
struct Repl { Bytes src; int motion; string label; };
static std::map<int, Repl> repl;                         // motion index in A
static size_t relIn(const Bytes& d, size_t o) { int32_t v = 0; if (o + 4 <= d.size()) memcpy(&v, &d[o], 4); return o + v + 1; }
static bool loadDoc(MdbDoc& doc, const Bytes& data) {
    Bytes keep = mdb; mdb = data;
    doc.data = data; doc.names.clear();
    for (auto& m : readMotions()) doc.names.push_back(m.first);   // "004_name"
    mdb = keep;
    return !doc.names.empty();
}
// Layout of one motion: bone entries {mask, rel name, rel data} and the end of its key data
struct Layout { size_t first = 0, end = 0; int bones = 0; };
static Layout layout(const Bytes& d, size_t t) {
    Layout L; auto get = [&](size_t o) { uint32_t v = 0; if (o + 4 <= d.size()) memcpy(&v, &d[o], 4); return v; };
    if (t + 24 >= d.size()) return L;
    L.bones = d[t + 18] | d[t + 19] << 8;
    if (L.bones < 1 || L.bones > 512) return L;
    for (size_t p = t + 24; p < t + 600 && p + 12 * (size_t)L.bones <= d.size() && !L.first; p++) {
        bool ok = true;
        for (int k = 0; k < L.bones && ok; k++) {
            size_t e = p + 12 * (size_t)k, n = relIn(d, e + 4), v = relIn(d, e + 8);
            ok = get(e) < 0x1000 && n > 0x60 && n < t + 20 && v > t && v < d.size();
        }
        if (ok) L.first = p;
    }
    if (!L.first) return L;
    L.end = L.first + 12 * (size_t)L.bones;
    for (int k = 0; k < L.bones; k++) {
        size_t e = L.first + 12 * (size_t)k, o = relIn(d, e + 8);
        for (uint32_t mask = get(e); mask; mask &= mask - 1, o += 12) {
            uint32_t n = get(o);
            L.end = std::max(L.end, o + 12);
            if (n) L.end = std::max(L.end, relIn(d, o + 4) + 4 * (size_t)n);
        }
    }
    L.end = (L.end + 3) & ~size_t(3);
    if (L.end > d.size()) L.first = 0;
    return L;
}
static void link(Bytes& d, size_t at, size_t target) { int32_t v = int32_t((int64_t)target - (int64_t)at - 1); memcpy(&d[at], &v, 4); }
static string boneName(const Bytes& d, size_t o) { string r; for (size_t i = o; i < o + 16 && i < d.size() && d[i]; i++) r += (char)d[i]; return r; }
// A motion is written over the old one when it fits, otherwise at the end of the first chunk.
// The chunk size is updated and the chunks after it stay after it.
static Bytes buildMdb() {
    const Bytes& A = docA.data;
    auto word = [&](size_t o) { uint32_t v = 0; if (o + 4 <= A.size()) memcpy(&v, &A[o], 4); return v; };
    uint32_t size = word(0x24); size_t end = 0x60 + (size_t)size;
    if (end > A.size()) return Bytes();
    Bytes body(A.begin(), A.begin() + end), tail(A.begin() + end, A.end());
    std::map<string, size_t> names;                      // bone names already in the file
    int count = word(0x60) & 0xFFFF;
    for (int i = 0; i < count; i++) {
        Layout L = layout(A, relIn(A, 0x6C + 4 * (size_t)i));
        if (L.first) for (int k = 0; k < L.bones; k++) { size_t n = relIn(A, L.first + 12 * (size_t)k + 4); names.insert({ lower(boneName(A, n)), n }); }
    }
    bool grown = false;
    for (auto& kv : repl) {
        const Repl& r = kv.second;
        size_t pos = 0x6C + 4 * (size_t)kv.first, oldT = relIn(A, pos), srcT = relIn(r.src, 0x6C + 4 * (size_t)r.motion);
        Layout old = layout(A, oldT), src = layout(r.src, srcT);
        if (!old.first || !src.first) return Bytes();
        // The target header stays (MotionRate and other events); bones and keys come from the source
        size_t head = old.first - oldT, srcData = src.first + 12 * (size_t)src.bones;
        vector<std::pair<size_t, size_t>> keep;          // source entry, name in this file
        for (int k = 0; k < src.bones; k++) {
            size_t from = src.first + 12 * (size_t)k;
            auto it = names.find(lower(boneName(r.src, relIn(r.src, from + 4))));   // any letter case
            if (it != names.end() && it->second < oldT) keep.push_back({ from, it->second });   // unknown bones are dropped
        }
        if (keep.empty() || src.end <= srcData) return Bytes();
        size_t table = 12 * keep.size(), len = head + table + (src.end - srcData), at = oldT;
        if (len > old.end - oldT) { at = body.size(); body.resize(at + len); grown = true; }
        memcpy(&body[at], &A[oldT], head);
        memcpy(&body[at + 16], &r.src[srcT + 16], 2);    // frame count of the new movement
        body[at + 18] = uint8_t(keep.size()); body[at + 19] = uint8_t(keep.size() >> 8);
        memcpy(&body[at + head + table], &r.src[srcData], src.end - srcData);
        for (size_t k = 0; k < keep.size(); k++) {
            size_t from = keep[k].first, e = at + head + 12 * k;
            memcpy(&body[e], &r.src[from], 4);
            link(body, e + 4, keep[k].second);
            link(body, e + 8, at + head + table + (relIn(r.src, from + 8) - srcData));
        }
        link(body, pos, at);
    }
    if (grown) {
        while ((body.size() - 0x60) % 32) body.push_back(0xEE);
        uint32_t ns = uint32_t(body.size() - 0x60);
        memcpy(&body[0x24], &ns, 4);
        if (word(0x1C) == size) memcpy(&body[0x1C], &ns, 4);   // largest chunk
    }
    body.insert(body.end(), tail.begin(), tail.end());
    return body;
}

// ---------- automatic MDB choice ----------
static vector<std::pair<string, Bytes>> mdbFiles;   // path, data ("Auto MDB" button)
static vector<string> picked;                       // report
// DBL has no MDB reference that we know of, so files are matched by bone names
static Motions pickMotions(const Mesh& m, const string& model) {
    if (mdbFiles.empty()) return readMotions();
    std::map<string, bool> mine;
    for (const Bone& b : m.bones) mine[lower(b.name).substr(0, 15)] = true;
    string full = lower(model), hero = full.substr(0, full.find('_'));
    static std::map<string, std::pair<Bytes, Motions>> cache;
    Motions out; string bestFile; int bestRank = -1; float bestScore = 0;
    for (auto& f : mdbFiles) {
        auto& cached = cache[f.first];
        if (cached.first != f.second) { mdb = f.second; cached.first = f.second; cached.second = readMotions(); }
        string file = f.first.substr(f.first.find_last_of("\\/") + 1);
        file = file.substr(0, file.rfind('.'));
        string low = lower(file);
        int rank = low == full ? 3 : low.compare(0, hero.size(), hero) == 0 ? 2 : low.find(hero) != string::npos ? 1 : 0;
        Motions list; std::map<string, bool> used;
        for (auto& mo : cached.second) {
            size_t hit = 0;
            for (auto& kv : mo.second) hit += mine.count(kv.first);
            if (mo.second.empty() || hit * 10 < mo.second.size() * 7) continue;
            for (auto& kv : mo.second) if (mine.count(kv.first)) used[kv.first] = true;
            list.push_back({ file + "_" + mo.first, mo.second });
        }
        if (list.empty()) continue;
        float score = float(used.size()) / mine.size();
        if (rank > bestRank || (rank == bestRank && (score > bestScore || (score == bestScore && file.size() < bestFile.size())))) {
            bestRank = rank; bestScore = score; bestFile = file; out = list;
        }
    }
    mdb.clear();
    if (!out.empty()) picked.push_back(fmt("%s.mdb: %zu animations, %.0f%% bones", bestFile.c_str(), out.size(), bestScore * 100));
    return out;
}

static float sample(const Curve& c, int t) {
    auto hi = c.lower_bound(t);
    if (hi == c.end()) return c.rbegin()->second;
    if (hi->first == t || hi == c.begin()) return hi->second;
    auto lo = hi; --lo;
    return lo->second + (hi->second - lo->second) * (t - lo->first) / float(hi->first - lo->first);
}
struct Rest { float t[3], q[4], s[3]; };
static Rest decompose(const float* m) {
    Rest r; float R[3][3];
    for (int c = 0; c < 3; c++) {
        r.t[c] = m[12 + c];
        r.s[c] = sqrtf(m[4 * c] * m[4 * c] + m[4 * c + 1] * m[4 * c + 1] + m[4 * c + 2] * m[4 * c + 2]);
        for (int k = 0; k < 3; k++) R[k][c] = r.s[c] > 1e-8f ? m[4 * c + k] / r.s[c] : (k == c ? 1.f : 0.f);
    }
    float* q = r.q; float tr = R[0][0] + R[1][1] + R[2][2];
    if (tr > 0) {
        float a = sqrtf(tr + 1) * 2;
        q[3] = a / 4; q[0] = (R[2][1] - R[1][2]) / a; q[1] = (R[0][2] - R[2][0]) / a; q[2] = (R[1][0] - R[0][1]) / a;
    }
    else {
        int i = R[1][1] > R[0][0] ? 1 : 0; if (R[2][2] > R[i][i]) i = 2;
        int j = (i + 1) % 3, k = (i + 2) % 3;
        float a = sqrtf(fmaxf(1 + R[i][i] - R[j][j] - R[k][k], 1e-12f)) * 2;
        q[i] = a / 4; q[j] = (R[j][i] + R[i][j]) / a; q[k] = (R[k][i] + R[i][k]) / a; q[3] = (R[k][j] - R[j][k]) / a;
    }
    return r;
}
// one glTF animation per motion name, shared by all skeletons (else Blender gets .001 copies)
struct Anim { vector<string> samplers, channels; };
static void addAnimations(Writer& w, std::map<string, Anim>& out, const Mesh& m, const vector<Rest>& rest, size_t base, const Motions& motions) {
    for (auto& motion : motions) {
        vector<string>& samplers = out[motion.first].samplers;
        vector<string>& channels = out[motion.first].channels;
        for (size_t i = 0; i < m.bones.size(); i++) {
            string name = lower(m.bones[i].name).substr(0, 15);
            auto find = [&](const string& n) -> const std::map<int, Curve>* {
                auto it = motion.second.find(n); return it == motion.second.end() ? 0 : &it->second;
                };
            const std::map<int, Curve>* own = find(name), * rot = own, * unscale = 0;
            const Bone& bone = m.bones[i]; float follow[3] = { 1, 1, 1 };
            if (name.compare(0, 8, "unscale ") == 0 && bone.parent >= 0) unscale = find(lower(m.bones[bone.parent].name).substr(0, 15));
            if (bone.src >= 0 && bone.src < (int)m.bones.size()) {
                rot = find(lower(m.bones[bone.src].name).substr(0, 15));
                for (int k = 0; k < 3; k++) follow[k] = bone.follow[k];
            }
            std::map<int, bool> times;
            for (auto* c : { own, rot, unscale }) if (c) for (auto& ch : *c) for (auto& key : ch.second) times[key.first] = true;
            if (times.empty()) continue;
            auto get = [](const std::map<int, Curve>* c, int bit, int t, float def) {
                if (!c) return def;
                auto it = c->find(bit); return it == c->end() || it->second.empty() ? def : sample(it->second, t);
                };
            vector<float> in, T, R, S; float prev[4] = { 0,0,0,1 };
            const Rest& r = rest[i];
            for (auto& tk : times) {
                int t = tk.first; in.push_back(t / 300.f);      // 30 fps
                for (int a = 0; a < 3; a++) T.push_back(r.t[a] + get(own, a, t, 0));
                for (int a = 0; a < 3; a++) {
                    float sc = get(own, 3 + a, t, 1), us = get(unscale, 3 + a, t, 1);
                    S.push_back(r.s[a] * sc / (fabsf(us) > 1e-4f ? us : 1));
                }
                float x = get(rot, 6, t, 0), y = get(rot, 7, t, 0), z = get(rot, 8, t, 0);
                float qw = get(rot, 9, t, sqrtf(fmaxf(0, 1 - x * x - y * y - z * z)));
                if (rot != own) {                    // helper: take a part of the angle on each axis
                    float sign = qw < 0 ? -1.f : 1.f, v = sqrtf(x * x + y * y + z * z);
                    float k = v > 1e-6f ? 2 * atan2f(v, qw * sign) * sign / v : 0;
                    float ax = x * k * follow[0], ay = y * k * follow[1], az = z * k * follow[2];
                    float angle = sqrtf(ax * ax + ay * ay + az * az), h = angle > 1e-6f ? sinf(angle / 2) / angle : 0.5f;
                    x = ax * h; y = ay * h; z = az * h; qw = cosf(angle / 2);
                }
                const float* a = r.q;
                float q[4] = { a[3] * x + a[0] * qw + a[1] * z - a[2] * y, a[3] * y - a[0] * z + a[1] * qw + a[2] * x,
                               a[3] * z + a[0] * y - a[1] * x + a[2] * qw, a[3] * qw - a[0] * x - a[1] * y - a[2] * z };
                float len = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]), dot = 0;
                for (int k = 0; k < 4; k++) { q[k] = len > 1e-6f ? q[k] / len : (k == 3 ? 1.f : 0.f); dot += q[k] * prev[k]; }
                for (int k = 0; k < 4; k++) { if (dot < 0) q[k] = -q[k]; prev[k] = q[k]; R.push_back(q[k]); }
            }
            int ti = w.add(in.data(), in.size() * 4, in.size(), 5126, "SCALAR", fmt(",\"min\":[%.9g],\"max\":[%.9g]", in.front(), in.back()));
            auto channel = [&](const char* path, const vector<float>& v, const char* type) {
                int o = w.add(v.data(), v.size() * 4, in.size(), 5126, type);
                channels.push_back(fmt("{\"sampler\":%zu,\"target\":{\"node\":%zu,\"path\":\"%s\"}}", samplers.size(), base + i, path));
                samplers.push_back(fmt("{\"input\":%d,\"output\":%d}", ti, o));
                };
            channel("translation", T, "VEC3"); channel("rotation", R, "VEC4"); channel("scale", S, "VEC3");
        }
    }
}
static bool softAlpha(const Tex& t) {
    const Bytes px = texRgba(t); size_t n = 0;
    for (size_t i = 3; i < px.size(); i += 4) n += px[i] > 8 && px[i] < 248;
    return n * 20 > px.size() / 4;
}
static void dumpMaterials(const string& path) {
    vector<Tex> tex = findTextures(); string out;
    for (const Mesh& m : findMeshes()) {
        const size_t b = m.base;
        uint32_t h[19]; for (int i = 0; i < 19; i++) h[i] = u32(b + 4 + 4 * i);
        out += fmt("MESH %zu draws=%u\n", b, h[14]);
        for (uint32_t d = 0; d < h[14] && d < 512; d++) {
            size_t r = b + h[15] + 40ull * d;
            uint32_t mat = u32(r + 4), decl = u32(r + 8), first = u32(r + 24), count = u32(r + 28);
            int t = mat < m.matTex.size() ? m.matTex[mat] : -1;
            string name = "-"; int f = 0, soft = 0;
            for (const Tex& q : tex) if (q.index == t) { name = q.name; f = q.fmt; soft = softAlpha(q); break; }
            int lo = 255, hi = 0; uint32_t vb = u32(b + h[7] + 20ull * decl + 16);
            if (vb < m.vbs.size() && m.vbs[vb].col >= 0)
                for (uint32_t i = first; i < first + count && i < m.vbs[vb].count; i++) {
                    size_t o = m.vbs[vb].data + (size_t)m.vbs[vb].stride * i + m.vbs[vb].col + 3;
                    if (o < g.size()) { lo = std::min(lo, (int)g[o]); hi = std::max(hi, (int)g[o]); }
                }
            out += fmt("draw %u tex=%s fmt=%d soft=%d valpha=%d..%d flags=%08X,%08X,%08X ctx:", d, name.c_str(), f, soft, lo, hi,
                u32(r), u32(r + 12), u32(b + h[7] + 20ull * decl));
            uint32_t ctx = mat < h[12] ? u32(b + h[13] + 32ull * mat + 12) : ~0u;
            for (int i = 0; i < 8; i++) out += fmt(" %08X", u32(b + h[13] + 32ull * mat + 4 * i));
            out += " |";
            for (const Chunk& c : chunks) if (c.type == 103 && ctx < u16(c.data)) {
                size_t e = c.data + u32(c.data + 4 + 4ull * ctx);
                for (int i = 0; i < 12; i++) out += fmt(" %08X", u32(e + 4 * i));
            }
            out += "\n";
        }
    }
    writeFile(path, out.data(), out.size());
}
static float glassAlpha(const vector<Tex>& tex, int t) {
    wchar_t exe[MAX_PATH] = L""; GetModuleFileNameW(0, exe, MAX_PATH);
    std::wstring file = exe; file = file.substr(0, file.find_last_of(L'\\') + 1) + L"glass.txt";
    FILE* f = _wfopen(file.c_str(), L"r"); if (!f) return 1;
    char name[128]; float a, result = 1;
    while (fscanf(f, "%127s %f", name, &a) == 2)
        for (const Tex& q : tex) if (q.index == t && q.name.find(name) != string::npos) result = a;
    fclose(f); return result;
}
static string unpack(const string& path) {
    picked.clear();
    vector<Mesh> ms = findMeshes(); vector<Tex> tex = findTextures();
    if (ms.empty() && tex.empty()) return "Nothing found (open a DBL first)";
    size_t slash = path.find_last_of("\\/") + 1;
    string dir = path.substr(0, slash), stem = path.substr(slash); stem = stem.substr(0, stem.rfind('.'));
    Writer w; vector<string> nodes, meshes, skins, mats, images, textures, roots, anims;
    std::map<string, Anim> motionSet;
    std::map<int, int> texImage; std::map<int, bool> masked;
    vector<size_t> objs = findObjects(); std::map<size_t, vector<size_t>> objMeshes; std::map<int, size_t> matIds;
    for (Tex& t : tex) {
        bool holes; if (!writePng(dir + t.name + ".png", t, holes)) return "Cannot write " + t.name;
        if (holes) masked[t.index] = true;
        if (!texImage.count(t.index)) texImage[t.index] = (int)images.size();
        textures.push_back(fmt("{\"source\":%zu}", images.size()));
        images.push_back("{\"name\":\"" + esc(t.name) + "\",\"uri\":\"" + esc(t.name) + ".png\"}");
    }
    size_t id = 0, tris = 0, bonesTotal = 0;
    for (size_t mi = 0; mi < ms.size(); mi++) {
        Mesh& m = ms[mi];
        vector<float> pos, nrm, uv, uv2, ids, wt; vector<uint16_t> jn; vector<uint32_t> first; Bytes col;
        float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
        bool hasN = false, hasC = false, has2 = false;
        for (VB& v : m.vbs) { hasN |= v.nrm >= 0; hasC |= v.col >= 0; has2 |= v.uv[1] >= 0; }
        auto num = [](size_t o) { float x = f32(o); return std::isfinite(x) ? x : 0.f; };
        for (size_t v = 0; v < m.vbs.size(); v++) {
            VB& vb = m.vbs[v]; first.push_back((uint32_t)(pos.size() / 3));
            for (uint32_t n = 0; n < vb.count; n++) {
                size_t p = vb.data + (size_t)vb.stride * n;
                for (int j = 0; j < 3; j++) { float x = num(p + 4 * j); pos.push_back(x); lo[j] = fminf(lo[j], x); hi[j] = fmaxf(hi[j], x); }
                float a = 0, b = 1, c = 0;
                if (vb.nrm >= 0) { a = num(p + vb.nrm); b = num(p + vb.nrm + 4); c = num(p + vb.nrm + 8); }
                float l = sqrtf(a * a + b * b + c * c);
                if (l > 1e-6f) { a /= l; b /= l; c /= l; }
                else { a = 0; b = 1; c = 0; }
                nrm.insert(nrm.end(), { a, b, c });
                for (int k = 0; k < 2; k++) { uv.push_back(vb.uv[0] >= 0 ? num(p + vb.uv[0] + 4 * k) : 0); uv2.push_back(vb.uv[1] >= 0 ? num(p + vb.uv[1] + 4 * k) : 0); }
                if (vb.col >= 0) col.insert(col.end(), { g[p + vb.col + 2], g[p + vb.col + 1], g[p + vb.col], g[p + vb.col + 3] });
                else col.insert(col.end(), { 255, 255, 255, 255 });
                ids.push_back((float)id++); ids.push_back(0);      // TEXCOORD_1 = vertex id
                auto it = m.pal.find({ (int)v, n }); int bone = 0;
                if (it != m.pal.end() && vb.slot >= 0) { auto s = it->second.find((int)f32(p + vb.slot)); if (s != it->second.end()) bone = s->second; }
                if (bone >= (int)m.bones.size()) bone = 0;
                jn.insert(jn.end(), { (uint16_t)bone, 0, 0, 0 }); wt.insert(wt.end(), { 1.f, 0.f, 0.f, 0.f });
            }
        }
        size_t nv = pos.size() / 3;
        int ap = w.add(pos.data(), pos.size() * 4, nv, 5126, "VEC3", fmt(",\"min\":[%.9g,%.9g,%.9g],\"max\":[%.9g,%.9g,%.9g]", lo[0], lo[1], lo[2], hi[0], hi[1], hi[2]));
        string attr = fmt("\"POSITION\":%d,\"TEXCOORD_0\":%d", ap, w.add(uv.data(), uv.size() * 4, nv, 5126, "VEC2"));
        attr += fmt(",\"TEXCOORD_1\":%d", w.add(ids.data(), ids.size() * 4, nv, 5126, "VEC2"));
        if (hasN) attr += fmt(",\"NORMAL\":%d", w.add(nrm.data(), nrm.size() * 4, nv, 5126, "VEC3"));
        if (has2) attr += fmt(",\"TEXCOORD_2\":%d", w.add(uv2.data(), uv2.size() * 4, nv, 5126, "VEC2"));
        if (hasC) attr += fmt(",\"COLOR_0\":%d", w.add(col.data(), col.size(), nv, 5121, "VEC4", ",\"normalized\":true"));
        if (!m.bones.empty()) {
            int aj = w.add(jn.data(), jn.size() * 2, nv, 5123, "VEC4"), aw = w.add(wt.data(), wt.size() * 4, nv, 5126, "VEC4");
            attr += fmt(",\"JOINTS_0\":%d,\"WEIGHTS_0\":%d", aj, aw);
        }
        std::map<int, vector<uint32_t>> byMat;
        for (Tri& t : m.tris) for (int j = 0; j < 3; j++) byMat[t.mat >= 0 && t.mat < (int)m.matTex.size() ? m.matTex[t.mat] : -1].push_back(first[t.vb] + t.v[j]);
        tris += m.tris.size();
        size_t owner = 0; for (size_t k = 0; k < objs.size(); k++) if (objs[k] <= m.base && objs[k] > owner) owner = objs[k];
        vector<string> prims; vector<std::pair<string, string>> parts;
        for (auto& kv : byMat) {
            int t = kv.first;
            if (!matIds.count(t)) {
                string mat = fmt("{\"name\":\"mat_tex%d\",\"doubleSided\":true,", t);
                bool soft = false;
                for (const Tex& q : tex) if (q.index == t && softAlpha(q)) soft = true;
                float ga = glassAlpha(tex, t);
                if (soft || ga < 1) mat += "\"alphaMode\":\"BLEND\",";
                else if (masked.count(t)) mat += "\"alphaMode\":\"MASK\",\"alphaCutoff\":0.1,";
                mat += "\"pbrMetallicRoughness\":{\"metallicFactor\":0";
                if (ga < 1) mat += fmt(",\"baseColorFactor\":[1,1,1,%.2f]", ga);
                if (texImage.count(t)) mat += fmt(",\"baseColorTexture\":{\"index\":%d}", texImage[t]);
                matIds[t] = mats.size(); mats.push_back(mat + "}}");
            }
            auto prim = [&](const vector<uint32_t>& v) {
                int ix = w.add(v.data(), v.size() * 4, v.size(), 5125, "SCALAR");
                return "{\"attributes\":{" + attr + fmt("},\"indices\":%d,\"material\":%zu}", ix, matIds[t]);
                };
            if (m.bones.empty()) { prims.push_back(prim(kv.second)); continue; }
            // two gloves: split when there are separate left and right halves
            const vector<uint32_t>& ix = kv.second;
            std::map<std::array<float, 3>, size_t> weld; vector<size_t> par, key(ix.size());
            auto root = [&](size_t i) { while (par[i] != i) i = par[i] = par[par[i]]; return i; };
            for (size_t i = 0; i < ix.size(); i++) {
                std::array<float, 3> p = { pos[3ull * ix[i]], pos[3ull * ix[i] + 1], pos[3ull * ix[i] + 2] };
                auto it = weld.insert({ p, par.size() }); if (it.second) par.push_back(par.size());
                key[i] = it.first->second;
            }
            for (size_t i = 0; i + 2 < ix.size(); i += 3) { par[root(key[i + 1])] = root(key[i]); par[root(key[i + 2])] = root(key[i]); }
            std::map<size_t, vector<uint32_t>> pieces;
            for (size_t i = 0; i + 2 < ix.size(); i += 3) { vector<uint32_t>& v = pieces[root(key[i])]; v.insert(v.end(), ix.begin() + i, ix.begin() + i + 3); }
            int number = 0;
            for (auto& pc : pieces) {
                std::map<int, int> votes; int best = 0, most = 0;
                for (uint32_t v : pc.second) { int b = jn[4ull * v], c = ++votes[b]; if (c > most) { most = c; best = b; } }
                parts.push_back({ fmt("%02d_", number++) + esc(m.bones[best].name) + fmt("_tex%d", t), prim(pc.second) });
            }
        }
        if (m.bones.empty()) {
            objMeshes[owner].push_back(meshes.size());
            meshes.push_back(fmt("{\"name\":\"mesh%zu\",\"primitives\":", mi) + join(prims) + "}");
            continue;
        }
        size_t base = nodes.size(); vector<float> ibm; vector<string> joints; vector<Rest> rest;
        for (size_t i = 0; i < m.bones.size(); i++) {
            Bone& b = m.bones[i]; float local[16], inv[16];
            memcpy(local, b.world, 64);
            if (b.parent >= 0) { inverse(m.bones[b.parent].world, inv); mul(inv, b.world, local); }
            local[3] = local[7] = local[11] = 0; local[15] = 1;
            inverse(b.world, inv); ibm.insert(ibm.end(), inv, inv + 16);
            Rest r = decompose(local); rest.push_back(r);
            string s = fmt("{\"name\":\"%03zu_", i) + esc(b.name) + fmt("\",\"translation\":[%.9g,%.9g,%.9g],\"rotation\":[%.9g,%.9g,%.9g,%.9g],\"scale\":[%.9g,%.9g,%.9g]",
                r.t[0], r.t[1], r.t[2], r.q[0], r.q[1], r.q[2], r.q[3], r.s[0], r.s[1], r.s[2]);
            vector<string> kids; for (size_t k = 1; k < m.bones.size(); k++) if (m.bones[k].parent == (int)i && k != i) kids.push_back(fmt("%zu", base + k));
            if (!kids.empty()) s += ",\"children\":" + join(kids);
            nodes.push_back(s + "}"); joints.push_back(fmt("%zu", base + i));
        }
        roots.push_back(fmt("%zu", base));
        int a = w.add(ibm.data(), ibm.size() * 4, m.bones.size(), 5126, "MAT4");
        for (auto& part : parts) {
            roots.push_back(fmt("%zu", nodes.size()));
            nodes.push_back("{\"name\":\"" + part.first + fmt("\",\"mesh\":%zu,\"skin\":%zu}", meshes.size(), skins.size()));
            meshes.push_back("{\"name\":\"" + part.first + "\",\"primitives\":[" + part.second + "]}");
        }
        skins.push_back(fmt("{\"inverseBindMatrices\":%d,\"joints\":", a) + join(joints) + "}");
        bonesTotal += m.bones.size();
        if (!mdb.empty() || !mdbFiles.empty()) addAnimations(w, motionSet, m, rest, base, pickMotions(m, stem));
    }
    for (auto& a : motionSet)
        if (!a.second.channels.empty()) anims.push_back("{\"name\":\"" + esc(a.first) + "\",\"samplers\":" + join(a.second.samplers) + ",\"channels\":" + join(a.second.channels) + "}");
    // place objects where the instance table says
    std::map<size_t, bool> used; size_t placed = 0;
    for (const Inst& in : findInstances(objs.size())) {
        size_t o = objs[in.object];
        const vector<size_t>& list = objMeshes[o];
        if (!list.empty()) {
            // an object holds several variants of its mesh, each instance uses one
            size_t mi = list[(size_t)in.variant < list.size() ? in.variant : 0];
            string n = fmt("{\"name\":\"i%zu_", in.rec) + esc(in.name) + fmt("\",\"mesh\":%zu,\"matrix\":[", mi);
            for (int k = 0; k < 16; k++) n += fmt("%s%.9g", k ? "," : "", k == 15 ? 1.f : k % 4 == 3 ? 0.f : f32(in.rec + 0x20 + 4 * k));
            roots.push_back(fmt("%zu", nodes.size())); nodes.push_back(n + "]}"); placed++; used[o] = true;
        }
    }
    vector<string> loose;
    for (auto& kv : objMeshes) if (!used.count(kv.first)) for (size_t mi : kv.second) { loose.push_back(fmt("%zu", nodes.size())); nodes.push_back(fmt("{\"name\":\"mesh%zu\",\"mesh\":%zu}", mi, mi)); }
    if (!loose.empty()) { roots.push_back(fmt("%zu", nodes.size())); nodes.push_back("{\"name\":\"unplaced\",\"children\":" + join(loose) + "}"); }
    string j = "{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":" + join(roots) + "}],\"nodes\":" + join(nodes);
    auto put = [&](const char* k, const vector<string>& v) { if (!v.empty()) j += string(",\"") + k + "\":" + join(v); };
    put("animations", anims); put("meshes", meshes); put("skins", skins); put("materials", mats); put("images", images); put("textures", textures);
    put("accessors", w.acc); put("bufferViews", w.views);
    if (!w.bin.empty()) j += fmt(",\"buffers\":[{\"byteLength\":%zu,\"uri\":\"", w.bin.size()) + esc(stem) + ".bin\"}]";
    j += "}";
    if (!writeFile(dir + stem + ".bin", w.bin.data(), w.bin.size()) || !writeFile(path, j.data(), j.size())) return "Write error";
    string report = fmt("Unpacked: %zu meshes (%zu placed, %zu unplaced), %zu triangles, %zu bones, %zu textures, %zu animations.", ms.size(), placed, loose.size(), tris, bonesTotal, tex.size(), anims.size());
    dumpMaterials(dir + stem + "_materials.txt");
    for (const string& s : picked) report += "\r\n" + s;
    return report;
}

// ---------- JSON ----------
struct J {
    double n = 0; string s; vector<J> a; std::map<string, J> o;
    const J& operator[](const char* k) const { static const J none; auto i = o.find(k); return i == o.end() ? none : i->second; }
    const J& at(size_t i) const { static const J none; return i < a.size() ? a[i] : none; }
    bool has(const char* k) const { return o.count(k) != 0; }
};
static J parseJ(const char*& p, int depth = 0) {
    J v;
    auto ws = [&] { while (*p && (unsigned char)*p <= ' ') p++; };
    auto str = [&] { string r; p++; while (*p && *p != '"') { if (*p == '\\' && p[1]) p++; r += *p++; } if (*p) p++; return r; };
    ws();
    if (depth > 200) return v;
    if (*p == '"') v.s = str();
    else if (*p == '{' || *p == '[') {
        bool obj = *p++ == '{';
        for (;;) {
            ws(); if (*p == ',') { p++; continue; }
            if (!*p) break; if (*p == '}' || *p == ']') { p++; break; }
            const char* start = p;
            if (obj) { string k = str(); ws(); if (*p == ':') p++; v.o[k] = parseJ(p, depth + 1); }
            else v.a.push_back(parseJ(p, depth + 1));
            if (p == start) break;
        }
    }
    else { char* e; v.n = strtod(p, &e); if (e != p) p = e; else while (*p >= 'a' && *p <= 'z') p++; }
    return v;
}

// ---------- glTF import ----------
struct Gltf {
    J j; vector<Bytes> bufs; string dir;
    vector<float> read(const J& index, int& comps) const {
        const J& a = j["accessors"].at((size_t)index.n); const J& v = j["bufferViews"].at((size_t)a["bufferView"].n);
        string t = a["type"].s; comps = t == "SCALAR" ? 1 : t == "VEC2" ? 2 : t == "VEC3" ? 3 : t == "VEC4" ? 4 : t == "MAT4" ? 16 : 0;
        int ct = (int)a["componentType"].n, size = ct == 5121 ? 1 : ct == 5123 ? 2 : 4;
        size_t stride = v.has("byteStride") ? (size_t)v["byteStride"].n : (size_t)size * comps;
        size_t off = (size_t)v["byteOffset"].n + (size_t)a["byteOffset"].n, n = (size_t)a["count"].n, b = (size_t)v["buffer"].n;
        vector<float> out;
        if (!comps || b >= bufs.size() || !n || off + stride * (n - 1) + (size_t)size * comps > bufs[b].size()) return out;
        for (size_t i = 0; i < n; i++) for (int c = 0; c < comps; c++) {
            const uint8_t* p = &bufs[b][off + i * stride + (size_t)c * size]; float x = 0;
            if (ct == 5126) memcpy(&x, p, 4);
            else { uint32_t u = 0; memcpy(&u, p, size); x = (float)u; if (a.has("normalized")) x /= ct == 5121 ? 255.f : 65535.f; }
            out.push_back(x);
        }
        return out;
    }
    bool load(const string& path) {
        Bytes f; if (!readFile(path, f) || f.size() < 20) return false;
        dir = path.substr(0, path.find_last_of("\\/") + 1);
        string text; Bytes glb;
        if (!memcmp(f.data(), "glTF", 4)) {
            uint32_t jl; memcpy(&jl, &f[12], 4); if (20ull + jl > f.size()) return false;
            text.assign((const char*)&f[20], jl);
            if (28ull + jl <= f.size()) glb.assign(f.begin() + 28 + jl, f.end());
        }
        else text.assign(f.begin(), f.end());
        const char* p = text.c_str(); j = parseJ(p);
        for (const J& b : j["buffers"].a) {
            Bytes d; if (b.has("uri")) readFile(dir + unurl(b["uri"].s), d); else d = glb;
            bufs.push_back(d);
        }
        return !j["meshes"].a.empty();
    }
    static string unurl(const string& s) {
        string o; for (size_t i = 0; i < s.size(); i++) if (s[i] == '%' && i + 2 < s.size()) { o += (char)strtol(s.substr(i + 1, 2).c_str(), 0, 16); i += 2; }
        else o += s[i];
        return o;
    }
};
static bool put(size_t off, float val, float eps);
static Bytes resizeRgba(const Bytes& s, int sw, int sh, int dw, int dh) {
    Bytes o(4ull * dw * dh);
    for (int y = 0; y < dh; y++) for (int x = 0; x < dw; x++) {
        int x0 = int((long long)x * sw / dw), x1 = std::max(x0 + 1, int((long long)(x + 1) * sw / dw));
        int y0 = int((long long)y * sh / dh), y1 = std::max(y0 + 1, int((long long)(y + 1) * sh / dh));
        for (int k = 0; k < 4; k++) {
            unsigned long long sum = 0;
            for (int j = y0; j < y1; j++) for (int i = x0; i < x1; i++) sum += s[4ull * ((size_t)j * sw + i) + k];
            o[4ull * ((size_t)y * dw + x) + k] = uint8_t(sum / ((unsigned long long)(x1 - x0) * (y1 - y0)));
        }
    }
    return o;
}
//  артинка из glTF (по имени или материалу) и PNG р€дом с glTF: берЄм ту, что отличаетс€ от DBL
static bool findImage(const Gltf& x, const Tex& t, Bytes& out) {
    auto fromGltf = [&](const J& im) {
        Bytes d;
        if (im.has("uri")) readFile(x.dir + Gltf::unurl(im["uri"].s), d);
        else if (im.has("bufferView")) {
            const J& v = x.j["bufferViews"].at((size_t)im["bufferView"].n);
            size_t b = (size_t)v["buffer"].n, o = (size_t)v["byteOffset"].n, l = (size_t)v["byteLength"].n;
            if (b < x.bufs.size() && o + l <= x.bufs[b].size()) d.assign(x.bufs[b].begin() + o, x.bufs[b].begin() + o + l);
        }
        return d;
        };
    vector<Bytes> cand;
    // материал mat_texN -> его картинка (если в Blender назначили картинку с другим именем)
    if (t.name.size() > 3 && t.name.compare(t.name.size() - 3, 3, "_f0") == 0)
        for (const J& m : x.j["materials"].a) {
            const string& n = m["name"].s;
            if (n.compare(0, 7, "mat_tex") || atoi(n.c_str() + 7) != t.index) continue;
            const J& bt = m["pbrMetallicRoughness"]["baseColorTexture"];
            if (!bt.has("index")) continue;
            const J& tx = x.j["textures"].at((size_t)bt["index"].n);
            if (tx.has("source")) cand.push_back(fromGltf(x.j["images"].at((size_t)tx["source"].n)));
        }
    for (const J& im : x.j["images"].a) {
        const string& n = im["name"].s;
        if (n == t.name || n.compare(0, t.name.size() + 1, t.name + ".") == 0) cand.push_back(fromGltf(im));
    }
    Bytes disk; readFile(x.dir + t.name + ".png", disk); cand.push_back(disk);
    const Bytes old = texRgba(t);
    for (const Bytes& c : cand) {
        int w = 0, h = 0; Bytes rgba;
        if (!loadImage(c, w, h, rgba)) continue;
        if (w != t.w || h != t.h) rgba = resizeRgba(rgba, w, h, t.w, t.h);
        if (rgba != old) { out = rgba; return true; }
    }
    return false;
}
// Ќова€ палитра (median cut) дл€ всех текстур, которые еЄ используют
static void rebuildPalette(const vector<Tex>& group, const vector<Bytes>& px) {
    int size = 256; for (const Tex& t : group) if (t.fmt == 8) size = 16;
    size_t pal = group[0].pal; bool hasAlpha = false;
    for (int j = 0; j < size; j++) hasAlpha |= g[pal + 4 * j + 3] != 0;
    std::map<uint32_t, int> hist;
    for (const Bytes& p : px) for (size_t i = 0; i + 3 < p.size(); i += 4) { uint32_t c; memcpy(&c, &p[i], 4); hist[c]++; }
    typedef std::pair<uint32_t, int> Col;
    vector<vector<Col>> box(1, vector<Col>(hist.begin(), hist.end()));
    while ((int)box.size() < size) {
        int best = -1, shift = 0, range = 0;
        for (size_t b = 0; b < box.size(); b++) for (int s = 0; s < 32; s += 8) {
            int lo = 255, hi = 0;
            for (const Col& c : box[b]) { int v = (c.first >> s) & 255; lo = std::min(lo, v); hi = std::max(hi, v); }
            if (hi - lo > range) { range = hi - lo; best = (int)b; shift = s; }
        }
        if (best < 0) break;
        vector<Col> v = box[best];
        std::sort(v.begin(), v.end(), [&](const Col& a, const Col& b) { return ((a.first >> shift) & 255) < ((b.first >> shift) & 255); });
        long long total = 0, acc = 0; for (const Col& c : v) total += c.second;
        size_t cut = 0; while (cut + 1 < v.size() && acc < total / 2) acc += v[cut++].second;
        if (!cut) cut = 1;
        box[best].assign(v.begin(), v.begin() + cut);
        box.push_back(vector<Col>(v.begin() + cut, v.end()));
    }
    vector<uint8_t> colors(4 * size, 0);
    for (size_t b = 0; b < box.size(); b++) {
        long long sum[4] = { 0, 0, 0, 0 }, n = 0;
        for (const Col& c : box[b]) { for (int k = 0; k < 4; k++) sum[k] += (long long)((c.first >> (8 * k)) & 255) * c.second; n += c.second; }
        for (int k = 0; k < 4 && n; k++) colors[4 * b + k] = uint8_t((sum[k] + n / 2) / n);
    }
    for (int j = 0; j < size; j++) {
        memcpy(&g[pal + 4 * j], &colors[4 * j], 3);
        g[pal + 4 * j + 3] = hasAlpha ? uint8_t((colors[4 * j + 3] + 1) / 2) : 0;
    }
    for (size_t ti = 0; ti < group.size(); ti++) {
        const Tex& t = group[ti];
        for (size_t i = 0; i < (size_t)t.w * t.h; i++) {
            int best = 0; long bd = 1L << 30;
            for (int j = 0; j < (int)box.size(); j++) {
                long e = 0; for (int k = 0; k < 4; k++) { int d = px[ti][4 * i + k] - colors[4 * j + k]; e += (long)d * d; }
                if (e < bd) { bd = e; best = j; }
            }
            if (t.fmt == 9) g[t.data + i] = (uint8_t)swz(best);
            else { int sh = i & 1 ? 4 : 0; g[t.data + i / 2] = uint8_t((g[t.data + i / 2] & ~(15 << sh)) | best << sh); }
        }
    }
}
static int importTextures(const Gltf& x) {
    int changed = 0;
    std::map<size_t, vector<Tex>> shared;
    for (const Tex& t : findTextures()) {
        if (t.pal) { shared[t.pal].push_back(t); continue; }
        Bytes rgba; if (findImage(x, t, rgba)) changed += writeTex(t, rgba);
    }
    for (auto& kv : shared) {
        vector<Bytes> px; int n = 0;
        for (const Tex& t : kv.second) {
            Bytes rgba;
            if (findImage(x, t, rgba)) n++; else rgba = texRgba(t);
            px.push_back(rgba);
        }
        if (n) { rebuildPalette(kv.second, px); changed += n; }
    }
    return changed;
}
//  опии одной вершины внутри части об€заны совпадать, а id быть целым. »наче топологию мен€ли
static size_t badVertexIds(const Gltf& x, size_t total) {
    size_t bad = 0;
    for (const J& mesh : x.j["meshes"].a) for (const J& pr : mesh["primitives"].a) {
        const J& at = pr["attributes"];
        if (!at.has("TEXCOORD_1") || !pr.has("indices")) continue;
        int pc, ic, xc;
        vector<float> pos = x.read(at["POSITION"], pc), idv = x.read(at["TEXCOORD_1"], ic), ix = x.read(pr["indices"], xc);
        if (pc != 3 || ic != 2 || pos.size() / 3 != idv.size() / 2) continue;
        std::map<size_t, size_t> first;
        for (float f : ix) {
            size_t i = (size_t)f; if (i >= pos.size() / 3) continue;
            float id = idv[2 * i];
            if (!(id >= 0 && id < total) || fabsf(id - floorf(id + .5f)) > .01f) { bad++; continue; }
            size_t j = first.insert({ (size_t)(id + .5f), i }).first->second;
            for (int k = 0; k < 3; k++) if (fabsf(pos[3 * i + k] - pos[3 * j + k]) > 1e-4f) { bad++; break; }
        }
    }
    return bad;
}
static bool put(size_t off, float val, float eps) {
    if (off + 4 > g.size() || !(fabsf(f32(off) - val) > eps)) return false;
    memcpy(&g[off], &val, 4); return true;
}
static void updateBounds(vector<Mesh>& ms) {
    // bounding box and sphere in front of DEADBEEF
    for (Mesh& m : ms) {
        size_t o = m.base >= 0x90 ? m.base - 0x90 : 0;
        if (!o || u32(o + 116) != 0x90) continue;
        float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f }, c[3], r = 0;
        for (VB& b : m.vbs) for (uint32_t n = 0; n < b.count; n++) for (int k = 0; k < 3; k++) { float q = f32(b.data + (size_t)b.stride * n + 4 * k); lo[k] = fminf(lo[k], q); hi[k] = fmaxf(hi[k], q); }
        for (int k = 0; k < 3; k++) { c[k] = (lo[k] + hi[k]) / 2; put(o + 4 + 4 * k, c[k], 0); put(o + 20 + 4 * k, lo[k], 0); put(o + 32 + 4 * k, hi[k], 0); }
        for (VB& b : m.vbs) for (uint32_t n = 0; n < b.count; n++) { float d = 0; for (int k = 0; k < 3; k++) { float q = f32(b.data + (size_t)b.stride * n + 4 * k) - c[k]; d += q * q; } r = fmaxf(r, sqrtf(d)); }
        put(o + 16, r, 0);
    }
}
// ---------- rebuild: new mesh (other topology) is written into the DBL ----------
static string imageName(const Gltf& x, const J& pr, const J** image) {
    const J& bt = x.j["materials"].at((size_t)pr["material"].n)["pbrMetallicRoughness"]["baseColorTexture"];
    if (image) *image = 0;
    if (!pr.has("material") || !bt.has("index")) return "";
    const J& im = x.j["images"].at((size_t)x.j["textures"].at((size_t)bt["index"].n)["source"].n);
    if (image) *image = &im;
    string n = im["name"].s.empty() ? im["uri"].s : im["name"].s;
    n = Gltf::unurl(n); n = n.substr(n.find_last_of("\\/") + 1);
    for (;;) {
        size_t d = n.rfind('.'); if (d == string::npos) return n;
        string e = lower(n.substr(d + 1));
        if (e != "png" && e != "jpg" && e != "jpeg" && (e.empty() || e.find_first_not_of("0123456789") != string::npos)) return n;
        n.resize(d);
    }
}
static bool decodeImage(const Gltf& x, const J& im, int& w, int& h, Bytes& rgba) {
    Bytes d;
    if (im.has("uri")) readFile(x.dir + Gltf::unurl(im["uri"].s), d);
    else {
        const J& v = x.j["bufferViews"].at((size_t)im["bufferView"].n);
        size_t b = (size_t)v["buffer"].n, o = (size_t)v["byteOffset"].n, l = (size_t)v["byteLength"].n;
        if (b < x.bufs.size() && o + l <= x.bufs[b].size()) d.assign(x.bufs[b].begin() + o, x.bufs[b].begin() + o + l);
    }
    return loadImage(d, w, h, rgba);
}
typedef std::array<uint32_t, 3> Face3;
// triangle list -> one strip with degenerates; triangle k is flipped when k is odd
static vector<uint32_t> makeStrip(const vector<Face3>& ts) {
    std::map<std::pair<uint32_t, uint32_t>, vector<std::pair<size_t, uint32_t>>> edges;
    for (size_t k = 0; k < ts.size(); k++) for (int r = 0; r < 3; r++) edges[{ ts[k][r], ts[k][(r + 1) % 3] }].push_back({ k, ts[k][(r + 2) % 3] });
    vector<bool> done(ts.size()); vector<uint32_t> out;
    for (size_t k = 0; k < ts.size(); k++) {
        if (done[k]) continue;
        done[k] = true;
        vector<uint32_t> best; vector<size_t> bestUsed;
        for (int r = 0; r < 3; r++) {
            vector<uint32_t> s = { ts[k][r], ts[k][(r + 1) % 3], ts[k][(r + 2) % 3] }; vector<size_t> got;
            for (;;) {
                size_t i = s.size() - 2;
                auto it = edges.find(i % 2 ? std::make_pair(s[i + 1], s[i]) : std::make_pair(s[i], s[i + 1]));
                bool found = false;
                if (it != edges.end()) for (auto& c : it->second) if (!done[c.first]) { done[c.first] = true; got.push_back(c.first); s.push_back(c.second); found = true; break; }
                if (!found) break;
            }
            for (size_t q : got) done[q] = false;
            if (s.size() > best.size()) { best = s; bestUsed = got; }
        }
        for (size_t q : bestUsed) done[q] = true;
        if (!out.empty()) {
            out.push_back(out.back());
            if ((out.size() + 1) % 2) out.push_back(out.back());
            out.push_back(best[0]);
        }
        out.insert(out.end(), best.begin(), best.end());
    }
    return out;
}
struct NewVert { float p[3], n[3], uv[2]; uint8_t col[4]; int bone; };
struct Draw { int mat; vector<Face3> tris; std::set<int> bones; };
static std::set<int> reservedTex;
static string rebuildMesh(const Gltf& x, const Mesh& m) {
    const size_t b = m.base;
    uint32_t h[19]; for (int i = 0; i < 19; i++) h[i] = u32(b + 4 + 4 * i);
    if (b < 0x90 || u32(b - 0x90 + 116) != 0x90) return "unknown mesh header";
    const size_t bonesAt = b - 0x90 + u32(b - 0x90 + 132), nb = m.bones.size();
    Chunk chunk{ 0, 0, 0 }; for (const Chunk& c : chunks) if (b >= c.data && b < c.end) chunk = c;
    if (!chunk.data || (g[chunk.data - 62] != 0x0E && g[chunk.data - 62] != 0x0B)) return "model chunk not found";
    const VB layout0 = m.vbs[0];
    for (const VB& v : m.vbs) if (v.stride != layout0.stride || v.nrm != layout0.nrm || v.uv[0] != layout0.uv[0] || v.slot != layout0.slot) return "different vertex formats";

    // skeleton: rest positions come from the glTF
    auto boneOf = [&](const J& skin, size_t joint) {
        const string& n = x.j["nodes"].at((size_t)skin["joints"].at(joint).n)["name"].s;
        size_t us = n.find('_'); int i = atoi(n.c_str());
        if (us == string::npos || n.empty() || n[0] < '0' || n[0] > '9' || i < 0 || i >= (int)nb) return -1;
        string want = esc(m.bones[i].name);
        return n.compare(us + 1, want.size(), want) ? -1 : i;
        };
    size_t movedBones = 0;
    for (const J& skin : x.j["skins"].a) {
        int comps; vector<float> ibm = x.read(skin["inverseBindMatrices"], comps);
        if (comps != 16) continue;
        for (size_t k = 0; k < skin["joints"].a.size() && 16 * (k + 1) <= ibm.size(); k++) {
            int i = boneOf(skin, k); if (i < 0) continue;
            size_t r = bonesAt + 240 * (size_t)i; float world[16]; inverse(&ibm[16 * k], world);
            bool differs = false; for (int q = 0; q < 16; q++) if (q % 4 != 3) differs |= fabsf(world[q] - f32(r + 4 * q)) > 2e-3f;
            if (!differs) continue;
            float delta[3]; for (int q = 0; q < 3; q++) delta[q] = world[12 + q] - f32(r + 48 + 4 * q);
            for (int q = 0; q < 16; q++) if (q % 4 != 3) { put(r + 4 * q, world[q], 0); put(r + 64 + 4 * q, ibm[16 * k + q], 0); }
            for (size_t off : { (size_t)148, (size_t)160 }) for (int q = 0; q < 3; q++) put(r + off + 4 * q, f32(r + off + 4 * q) + delta[q], 0);
            movedBones++;
        }
    }

    // primitives of all meshes passed in
    struct Prim { const J* pr; const J* skin; int mat; int image; bool white; };
    vector<Prim> prims; vector<std::pair<string, const J*>> fresh;    // images that the DBL does not have
    vector<Tex> tex = findTextures(); std::set<int> claimed = reservedTex; std::map<string, const J*> known;
    for (const J& nd : x.j["nodes"].a) {
        if (!nd.has("mesh") || (nb && !nd.has("skin"))) continue;
        for (const J& pr : x.j["meshes"].at((size_t)nd["mesh"].n)["primitives"].a) {
            if ((nb && !pr["attributes"].has("JOINTS_0")) || !pr.has("indices")) continue;
            Prim p{ &pr, &x.j["skins"].at((size_t)nd["skin"].n), -1, -1, false };
            const J* im = 0; string name = imageName(x, pr, &im);
            if (im) {
                int index = -1; for (const Tex& t : tex) if (t.name == name) { index = t.index; known[name] = im; }
                if (index >= 0) { claimed.insert(index); for (size_t i = 0; i < m.matTex.size(); i++) if (m.matTex[i] == index && p.mat < 0) p.mat = (int)i; }
                if (p.mat < 0) {
                    for (size_t i = 0; i < fresh.size(); i++) if (fresh[i].first == name) p.image = (int)i;
                    if (p.image < 0) { p.image = (int)fresh.size(); fresh.push_back({ name, im }); }
                }
            }
            else {
                if (x.j["accessors"].at((size_t)pr["indices"].n)["count"].n <= 6)
                    for (size_t i = 0; i < m.matTex.size(); i++) if (m.matTex[i] < 0) p.mat = (int)i;
                p.white = p.mat < 0;
            }
            prims.push_back(p);
        }
    }
    if (prims.empty()) return "no meshes to import in the glTF";

    // new images go into one atlas: any number of them, bigger images get more room
    bool needAtlas = false; for (const Prim& p : prims) needAtlas |= p.mat < 0;
    int atlasMat = -1, atlasTex = -1, W = 0, H = 0;
    struct Cell { int x, y, w, h; };
    if (needAtlas) {
        // first a texture that nothing uses, otherwise the largest one of this mesh
        for (int pass = 0; pass < 2 && atlasMat < 0; pass++)
            for (const Tex& t : tex) if ((pass || !claimed.count(t.index)) && t.w * t.h > W * H)
                for (size_t i = 0; i < m.matTex.size(); i++) if (m.matTex[i] == t.index) { atlasMat = (int)i; atlasTex = t.index; W = t.w; H = t.h; break; }
        if (atlasMat < 0) return "the mesh has no texture slot";
        reservedTex.insert(atlasTex);
        // parts that used this slot directly move into the atlas too
        for (Prim& p : prims) if (p.mat == atlasMat) {
            const J* im = 0; string name = imageName(x, *p.pr, &im);
            p.mat = -1;
            if (!im) { p.white = true; continue; }
            p.image = -1;
            for (size_t i = 0; i < fresh.size(); i++) if (fresh[i].first == name) p.image = (int)i;
            if (p.image < 0) { p.image = (int)fresh.size(); fresh.push_back({ name, im }); }
        }
    }
    vector<Cell> cells(fresh.size()); Cell white{ 0, 0, 0, 0 };
    Bytes atlas(4ull * W * H, 255);
    if (needAtlas) {
        vector<Bytes> px(fresh.size()); vector<std::pair<int, int>> size(fresh.size());
        struct Item { int id; double weight; };
        vector<Item> items; double all = 0;
        for (size_t i = 0; i < fresh.size(); i++) {
            if (!decodeImage(x, *fresh[i].second, size[i].first, size[i].second, px[i])) return "cannot read image " + fresh[i].first;
            double s = (double)size[i].first * size[i].second; all += s;
            items.push_back({ (int)i, s });
        }
        items.push_back({ -1, std::max(all / 64, 1.0) });          // white square for parts without a texture
        std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.weight > b.weight; });
        auto paste = [&](const Bytes& src, int sw, int sh, const Cell& c) {
            Bytes s = resizeRgba(src, sw, sh, c.w, c.h);
            for (int y = -2; y < c.h + 2; y++) for (int u = -2; u < c.w + 2; u++) {     // 2 pixel border
                int ax = c.x + u, ay = c.y + y; if (ax < 0 || ay < 0 || ax >= W || ay >= H) continue;
                memcpy(&atlas[4ull * ((size_t)ay * W + ax)], &s[4ull * ((size_t)std::min(std::max(y, 0), c.h - 1) * c.w + std::min(std::max(u, 0), c.w - 1))], 4);
            }
            };
        // split the slot in two again and again until every image has its own rectangle
        struct Job { size_t a, b; Cell r; };
        vector<Job> jobs = { { 0, items.size(), { 0, 0, W, H } } };
        while (!jobs.empty()) {
            Job j = jobs.back(); jobs.pop_back();
            if (j.b - j.a == 1) {
                Cell c{ j.r.x + 2, j.r.y + 2, std::max(1, j.r.w - 4), std::max(1, j.r.h - 4) };
                int id = items[j.a].id;
                if (id < 0) { white = c; paste(Bytes(4 * 4, 255), 2, 2, c); }
                else { cells[id] = c; paste(px[id], size[id].first, size[id].second, c); }
                continue;
            }
            double total = 0, left = 0; for (size_t i = j.a; i < j.b; i++) total += items[i].weight;
            size_t mid = j.a;
            while (mid + 1 < j.b && left < total / 2) left += items[mid++].weight;
            double part = std::min(std::max(left / total, 0.2), 0.8);
            Cell first = j.r, second = j.r;
            if (j.r.w >= j.r.h) { first.w = int(j.r.w * part + .5); second.x += first.w; second.w -= first.w; }
            else { first.h = int(j.r.h * part + .5); second.y += first.h; second.h -= first.h; }
            jobs.push_back({ j.a, mid, first }); jobs.push_back({ mid, j.b, second });
        }
    }

    // vertices and triangles
    vector<NewVert> verts; std::map<int, vector<Face3>> byMat;
    for (const Prim& p : prims) {
        const J& at = (*p.pr)["attributes"];
        int pc, nc, uc, jc, wc, xc, cc = 0;
        vector<float> pos = x.read(at["POSITION"], pc), nrm = x.read(at["NORMAL"], nc), uv = x.read(at["TEXCOORD_0"], uc),
            jn = x.read(at["JOINTS_0"], jc), wt = x.read(at["WEIGHTS_0"], wc), ix = x.read((*p.pr)["indices"], xc), col;
        if (at.has("COLOR_0")) col = x.read(at["COLOR_0"], cc);
        size_t n = pos.size() / 3, first = verts.size();
        if (pc != 3 || nc != 3 || nrm.size() < 3 * n || (nb && (jc != 4 || wc != 4 || jn.size() < 4 * n || wt.size() < 4 * n))) return "glTF must have normals and skin weights";
        int mat = p.mat < 0 ? atlasMat : p.mat;
        for (size_t i = 0; i < n; i++) {
            NewVert v;
            for (int k = 0; k < 3; k++) { v.p[k] = pos[3 * i + k]; v.n[k] = nrm[3 * i + k]; }
            v.uv[0] = uv.size() >= 2 * n ? uv[2 * i] : 0; v.uv[1] = uv.size() >= 2 * n ? uv[2 * i + 1] : 0;
            for (int k = 0; k < 4; k++) v.col[k] = 255;
            if (cc >= 3 && col.size() >= (size_t)cc * n) {
                auto channelByte = [&](int k) { float f = col[cc * i + k]; return (uint8_t)(std::min(std::max(f, 0.f), 1.f) * 255 + .5f); };
                v.col[0] = channelByte(2); v.col[1] = channelByte(1); v.col[2] = channelByte(0); if (cc == 4) v.col[3] = channelByte(3);
            }
            if (p.mat < 0) {
                Cell c = p.white ? white : cells[p.image];
                float s = p.white ? .5f : std::min(std::max(v.uv[0], 0.f), 1.f), t = p.white ? .5f : std::min(std::max(v.uv[1], 0.f), 1.f);
                v.uv[0] = (c.x + .5f + s * (c.w - 1)) / W; v.uv[1] = (c.y + .5f + t * (c.h - 1)) / H;
            }
            v.bone = 0; float best = 0;              // the DBL keeps one bone per vertex
            for (int k = 0; k < 4 && nb; k++) {
                int bone = wt[4 * i + k] > best ? boneOf(*p.skin, (size_t)jn[4 * i + k]) : -1;
                if (bone >= 0) { best = wt[4 * i + k]; v.bone = bone; }
            }
            verts.push_back(v);
        }
        for (size_t t = 0; t + 2 < ix.size(); t += 3) {
            Face3 f = { (uint32_t)(first + (size_t)ix[t]), (uint32_t)(first + (size_t)ix[t + 1]), (uint32_t)(first + (size_t)ix[t + 2]) };
            if (f[0] < verts.size() && f[1] < verts.size() && f[2] < verts.size() && f[0] != f[1] && f[1] != f[2] && f[0] != f[2]) byMat[mat].push_back(f);
        }
    }

    // draw calls: at most 16 bones and 1800 vertices
    vector<Draw> draws;
    for (auto& kv : byMat) {
        vector<Face3> rest = kv.second;
        while (!rest.empty()) {
            Draw d; d.mat = kv.first; std::set<uint32_t> used; vector<bool> take(rest.size());
            auto extra = [&](size_t i) { std::set<int> e; for (uint32_t v : rest[i]) if (!d.bones.count(verts[v].bone)) e.insert(verts[v].bone); return (int)e.size(); };
            auto add = [&](size_t i) { take[i] = true; for (uint32_t v : rest[i]) { used.insert(v); d.bones.insert(verts[v].bone); } };
            add(0);
            while (used.size() < 1797) {
                for (size_t i = 0; i < rest.size() && used.size() < 1797; i++) if (!take[i] && !extra(i)) add(i);
                int best = 4; size_t at = 0;
                if (used.size() < 1797) for (size_t i = 0; i < rest.size(); i++) if (!take[i]) { int e = extra(i); if (e && e < best && d.bones.size() + e <= 16) { best = e; at = i; } }
                if (best == 4) break;
                add(at);
            }
            vector<Face3> left;
            for (size_t i = 0; i < rest.size(); i++) (take[i] ? d.tris : left).push_back(rest[i]);
            draws.push_back(d); rest.swap(left);
        }
    }
    if (draws.empty()) return "mesh has no triangles";
    // keep at least the old number of draw records, so the table stays where it was
    while (draws.size() < h[14]) {
        size_t big = 0; for (size_t i = 1; i < draws.size(); i++) if (draws[i].tris.size() > draws[big].tris.size()) big = i;
        if (draws[big].tris.size() < 2) break;
        Draw second = draws[big]; size_t half = draws[big].tris.size() / 2;
        second.tris.erase(second.tris.begin(), second.tris.begin() + half); draws[big].tris.resize(half);
        draws.insert(draws.begin() + big + 1, second);
    }

    // old records give the constant fields and the declaration of every material
    struct Old { uint32_t f0, f3, flags, elements; };
    std::map<int, Old> old; Old fallback{ 0, 0, 0, 0 };
    for (uint32_t d = 0; d < h[14]; d++) {
        size_t r = b + h[15] + 40ull * d; uint32_t decl = u32(r + 8); if (decl >= h[6]) continue;
        Old o{ u32(r), u32(r + 12), u32(b + h[7] + 20 * decl), u32(b + h[7] + 20 * decl + 8) };
        old.insert({ (int)u32(r + 4), o }); if (!fallback.flags) fallback = o;
    }

    Bytes tail; const size_t cend = chunk.end;
    auto append = [&](const void* d, size_t n) {
        while (tail.size() % 16) tail.push_back(0);
        uint32_t off = uint32_t(cend + tail.size() - b);
        tail.insert(tail.end(), (const uint8_t*)d, (const uint8_t*)d + n); return off;
        };
    vector<Bytes> vbs(1); vector<uint16_t> ib; vector<uint32_t> rows, decls; vector<Bytes> pals;
    struct Decl { uint32_t flags, elements, vb, count; }; vector<Decl> dl;
    for (const Draw& d : draws) {
        std::map<uint32_t, uint32_t> local; vector<uint32_t> order;
        for (const Face3& f : d.tris) for (uint32_t v : f) if (local.insert({ v, (uint32_t)order.size() }).second) order.push_back(v);
        const uint32_t stride = layout0.stride;
        if (vbs.back().size() / stride + order.size() > 2040) vbs.push_back(Bytes());
        uint32_t vi = uint32_t(vbs.size() - 1), first = uint32_t(vbs.back().size() / stride);
        vector<int> pal(d.bones.begin(), d.bones.end());
        for (uint32_t id : order) {
            const NewVert& v = verts[id]; Bytes r(stride, 0);
            float slot = float(std::find(pal.begin(), pal.end(), v.bone) - pal.begin());
            memcpy(&r[0], v.p, 12); if (layout0.slot >= 0) memcpy(&r[layout0.slot], &slot, 4);
            if (layout0.nrm >= 0) memcpy(&r[layout0.nrm], v.n, 12);
            if (layout0.col >= 0) memcpy(&r[layout0.col], v.col, 4);
            if (layout0.uv[0] >= 0) memcpy(&r[layout0.uv[0]], v.uv, 8);
            if (layout0.uv[1] >= 0) memcpy(&r[layout0.uv[1]], v.uv, 8);
            vbs.back().insert(vbs.back().end(), r.begin(), r.end());
        }
        vector<Face3> ts; for (const Face3& f : d.tris) ts.push_back({ first + local[f[0]], first + local[f[1]], first + local[f[2]] });
        vector<uint32_t> s = makeStrip(ts);
        Old o = old.count(d.mat) ? old[d.mat] : fallback;
        size_t k = 0; while (k < dl.size() && !(dl[k].flags == o.flags && dl[k].elements == o.elements && dl[k].vb == vi)) k++;
        if (k == dl.size()) dl.push_back({ o.flags, o.elements, vi, 0 });
        dl[k].count++;
        rows.insert(rows.end(), { o.f0, (uint32_t)d.mat, (uint32_t)k, o.f3, (uint32_t)pals.size(), (uint32_t)ib.size(), first, (uint32_t)order.size(), (uint32_t)s.size() - 2, 5u });
        for (uint32_t i : s) ib.push_back((uint16_t)i);
        Bytes p; for (size_t i = 0; i < pal.size(); i++) { p.push_back((uint8_t)pal[i]); p.push_back((uint8_t)i); }
        pals.push_back(p);
    }
    if (vbs.size() > 64 || dl.size() > 64) return "mesh too large";
    h[16] = append(ib.data(), ib.size() * 2); h[17] = (uint32_t)ib.size();
    vector<uint32_t> table;
    for (const Bytes& v : vbs) table.insert(table.end(), { append(v.data(), v.size()), uint32_t(v.size() / layout0.stride), layout0.stride, (uint32_t)v.size() });
    h[2] = (uint32_t)vbs.size(); h[3] = append(table.data(), table.size() * 4);
    for (const Decl& d : dl) decls.insert(decls.end(), { d.flags, 0u, d.elements, d.count, d.vb });
    h[6] = (uint32_t)dl.size(); h[7] = append(decls.data(), decls.size() * 4);
    vector<uint32_t> palTable;
    for (const Bytes& p : pals) { uint32_t off = append(p.data(), p.size()); palTable.insert(palTable.end(), { uint32_t(p.size() / 2), off }); }
    h[10] = nb ? (uint32_t)pals.size() : 0; h[11] = append(palTable.data(), palTable.size() * 4);
    if (draws.size() == h[14]) memcpy(&g[b + h[15]], rows.data(), rows.size() * 4);
    else { h[15] = append(rows.data(), rows.size() * 4); h[14] = (uint32_t)draws.size(); }
    while (tail.size() % 64) tail.push_back(0);
    memcpy(&g[b + 4], h, sizeof h);

    // textures: images with a DBL name replace that texture, the atlas goes into all frames of the free slot
    int texChanged = 0; std::map<size_t, std::pair<vector<Tex>, vector<Bytes>>> shared; std::set<size_t> dirty;
    for (const Tex& t : tex) {
        Bytes rgba; bool set = false; int w = 0, ht = 0; Bytes src;
        if (needAtlas && t.index == atlasTex) { rgba = resizeRgba(atlas, W, H, t.w, t.h); set = true; }
        else if (known.count(t.name) && decodeImage(x, *known[t.name], w, ht, src)) { rgba = resizeRgba(src, w, ht, t.w, t.h); set = rgba != texRgba(t); }
        if (t.pal) {
            shared[t.pal].first.push_back(t); shared[t.pal].second.push_back(set ? rgba : texRgba(t));
            if (set) { dirty.insert(t.pal); texChanged++; }
        }
        else if (set) texChanged += writeTex(t, rgba);
    }
    for (size_t pal : dirty) rebuildPalette(shared[pal].first, shared[pal].second);

    // grow the model chunk
    uint32_t size = uint32_t(cend - chunk.data + tail.size());
    memcpy(&g[chunk.data - 60], &size, 4);
    size_t base = 0; for (size_t i = 0; i < 8 && g[i] >= '0' && g[i] <= '9'; i++) base = base * 10 + g[i] - '0';
    if (u32(base + 28) < size) memcpy(&g[base + 28], &size, 4);
    g.insert(g.begin() + cend, tail.begin(), tail.end());
    parseDbl();
    vector<Mesh> now = findMeshes(); updateBounds(now);
    size_t nt = 0, nv = 0; for (const Draw& d : draws) nt += d.tris.size(); for (const Bytes& v : vbs) nv += v.size() / layout0.stride;
    return fmt("Imported NEW MESH. Vertices: %zu, triangles: %zu, textures: %d, bones moved: %zu.\r\nNow click \"Save As\".", nv, nt, texChanged, movedBones);
}
// is the glTF mesh different from the DBL mesh?
static bool newTopology(const Gltf& x, const Mesh& m, size_t totalIds) {
    size_t tris = 0; vector<Tex> tex = findTextures();
    for (const J& mesh : x.j["meshes"].a) for (const J& pr : mesh["primitives"].a) {
        if (!pr["attributes"].has("JOINTS_0")) continue;
        if (!pr["attributes"].has("TEXCOORD_1")) return true;
        tris += (size_t)x.j["accessors"].at((size_t)pr["indices"].n)["count"].n / 3;
        const J* im = 0; string name = imageName(x, pr, &im);
        if (im) { bool found = false; for (const Tex& t : tex) found |= t.name == name; if (!found) return true; }
    }
    return tris && (tris != m.tris.size() || badVertexIds(x, totalIds));
}
static string importGltf(const string& path);   // is in import.h
static string importInPlace(const Gltf& x) {
    vector<Mesh> ms = findMeshes(); if (ms.empty()) return "Open a DBL first";
    struct Ref { size_t mesh; int vb; uint32_t n; };
    vector<Ref> refs;
    for (size_t i = 0; i < ms.size(); i++) for (size_t v = 0; v < ms[i].vbs.size(); v++)
        for (uint32_t n = 0; n < ms[i].vbs[v].count; n++) refs.push_back({ i, (int)v, n });
    int texChanged = importTextures(x);
    const Bytes before = g;
    std::map<size_t, bool> moved, painted, reboned; size_t badBone = 0;
    for (const J& mesh : x.j["meshes"].a) for (const J& pr : mesh["primitives"].a) {
        const J& at = pr["attributes"];
        if (!at.has("TEXCOORD_1")) continue;
        int nc, ic, uc, rc, jc = 0, wc = 0;
        vector<float> pos = x.read(at["POSITION"], nc), idv = x.read(at["TEXCOORD_1"], ic), nrm, uv, jn, wt;
        if (nc != 3 || ic != 2 || pos.size() / 3 != idv.size() / 2) continue;
        if (at.has("NORMAL")) nrm = x.read(at["NORMAL"], rc);
        if (at.has("TEXCOORD_0")) uv = x.read(at["TEXCOORD_0"], uc);
        if (at.has("JOINTS_0")) { jn = x.read(at["JOINTS_0"], jc); wt = x.read(at["WEIGHTS_0"], wc); }
        // which skin does this primitive use
        const J* skin = 0;
        for (const J& nd : x.j["nodes"].a) if (nd.has("mesh") && nd.has("skin") && &x.j["meshes"].at((size_t)nd["mesh"].n) == &mesh) skin = &x.j["skins"].at((size_t)nd["skin"].n);
        // only vertices that the triangles use
        vector<bool> inUse(pos.size() / 3, !pr.has("indices"));
        if (pr.has("indices")) { int xc; for (float f : x.read(pr["indices"], xc)) if ((size_t)f < inUse.size()) inUse[(size_t)f] = true; }
        for (size_t i = 0; i < pos.size() / 3; i++) {
            if (!inUse[i]) continue;
            float fid = idv[2 * i]; if (fid < 0 || fid >= refs.size() || fabsf(fid - floorf(fid + .5f)) > .01f) continue;
            size_t id = (size_t)(fid + .5f); Ref r = refs[id]; Mesh& m = ms[r.mesh];
            VB vb = m.vbs[r.vb]; size_t p = vb.data + (size_t)vb.stride * r.n;
            // split copies of one vertex: the first changed one wins
            if (!moved.count(id)) {
                bool c = false; for (int k = 0; k < 3; k++) c |= put(p + 4 * k, pos[3 * i + k], 2e-6f);
                if (c) moved[id] = true;
            }
            if (!painted.count(id)) {
                bool c = false;
                if (vb.uv[0] >= 0 && uv.size() >= 2 * i + 2) for (int k = 0; k < 2; k++) c |= put(p + vb.uv[0] + 4 * k, uv[2 * i + k], 1e-5f);
                if (vb.nrm >= 0 && nrm.size() >= 3 * i + 3) {
                    float o[3], l = 0; for (int k = 0; k < 3; k++) { memcpy(&o[k], &before[p + vb.nrm + 4 * k], 4); l += o[k] * o[k]; }
                    l = sqrtf(l); float diff = 0; for (int k = 0; k < 3; k++) diff = fmaxf(diff, fabsf((l > 1e-6f ? o[k] / l : 0) - nrm[3 * i + k]));
                    if (diff > 0.01f) for (int k = 0; k < 3; k++) c |= put(p + vb.nrm + 4 * k, nrm[3 * i + k], 0);
                }
                if (c) painted[id] = true;
            }
            if (skin && vb.slot >= 0 && jc == 4 && wc == 4 && jn.size() >= 4 * i + 4 && wt.size() >= 4 * i + 4 && !reboned.count(id)) {
                int best = 0; for (int k = 1; k < 4; k++) if (wt[4 * i + k] > wt[4 * i + best]) best = k;
                const J& node = x.j["nodes"].at((size_t)(*skin)["joints"].at((size_t)jn[4 * i + best]).n);
                const string& bn = node["name"].s;
                int bone = atoi(bn.c_str()); size_t us = bn.find('_');
                // the joint must be the same bone as in the DBL ("012_Name")
                if (us == string::npos || bone < 0 || bone >= (int)m.bones.size()
                    || bn.compare(us + 1, esc(m.bones[bone].name).size(), esc(m.bones[bone].name))) {
                    badBone++; continue;
                }
                auto it = m.pal.find({ r.vb, r.n });
                if (it == m.pal.end()) continue;
                auto cur = it->second.find((int)f32(p + vb.slot));
                if (cur == it->second.end() || cur->second == bone) continue;
                bool ok = false;
                for (auto& s : it->second) if (s.second == bone) { put(p + vb.slot, (float)s.first, 0); reboned[id] = ok = true; break; }
                if (!ok) badBone++;
            }
        }
    }
    if (!moved.empty()) updateBounds(ms);
    // moved objects
    int objMoved = 0; string warn;
    std::map<size_t, bool> recs; for (const Inst& in : findInstances(findObjects().size())) recs[in.rec] = true;
    for (const J& nd : x.j["nodes"].a) {
        const string& n = nd["name"].s; if (n.size() < 3 || n[0] != 'i') continue;
        size_t r = (size_t)strtoull(n.c_str() + 1, 0, 10); if (!recs.count(r)) continue;
        double M[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
        if (nd.has("matrix")) { for (int k = 0; k < 16; k++) M[k] = nd["matrix"].at(k).n; }
        else {
            double q[4] = { 0,0,0,1 }, sc[3] = { 1,1,1 };
            for (int k = 0; k < 4; k++) if (nd.has("rotation")) q[k] = nd["rotation"].at(k).n;
            for (int k = 0; k < 3; k++) { if (nd.has("scale")) sc[k] = nd["scale"].at(k).n; M[12 + k] = nd["translation"].at(k).n; }
            double X = q[0], Y = q[1], Z = q[2], W = q[3];
            double R[9] = { 1 - 2 * (Y * Y + Z * Z), 2 * (X * Y + Z * W), 2 * (X * Z - Y * W), 2 * (X * Y - Z * W), 1 - 2 * (X * X + Z * Z), 2 * (Y * Z + X * W), 2 * (X * Z + Y * W), 2 * (Y * Z - X * W), 1 - 2 * (X * X + Y * Y) };
            for (int c = 0; c < 3; c++) for (int k = 0; k < 3; k++) M[4 * c + k] = R[3 * c + k] * sc[c];
        }
        bool c = false;
        for (int k = 0; k < 15; k++) if (k % 4 != 3) {
            float old; memcpy(&old, &before[r + 0x20 + 4 * k], 4);      // unchanged parts must not undo a moved one
            if (fabsf(old - (float)M[k]) > 1e-3f) c |= put(r + 0x20 + 4 * k, (float)M[k], 0);
        }
        objMoved += c;
    }
    if (badBone) warn += fmt("\r\n%zu vertices: bone name or palette does not match, kept old bone", badBone);
    return fmt("Moved: %zu, UV/normals: %zu, rebound: %zu, textures: %d, objects moved: %d.", moved.size(), painted.size(), reboned.size(), texChanged, objMoved) + warn;
}

#ifdef _WIN32
// ---------- window ----------
static HWND text;
static void show(const string& s) {
    wchar_t w[4096] = L""; MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w, 4095); SetWindowTextW(text, w);
}
static bool ask(HWND w, bool save, const wchar_t* filter, const wchar_t* ext, string& out) {
    wchar_t path[MAX_PATH] = L""; OPENFILENAMEW o = { sizeof o };
    o.hwndOwner = w; o.lpstrFilter = filter; o.lpstrFile = path; o.nMaxFile = MAX_PATH; o.lpstrDefExt = ext;
    o.Flags = (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST) | OFN_NOCHANGEDIR;
    if (!(save ? GetSaveFileNameW(&o) : GetOpenFileNameW(&o))) return false;
    char u[1024] = ""; WideCharToMultiByte(CP_UTF8, 0, path, -1, u, sizeof u, 0, 0); out = u; return true;
}
// select all .mdb files of a folder at once (Ctrl+A)
static bool askMdbFiles(HWND w) {
    static wchar_t buf[1 << 18]; buf[0] = buf[1] = 0;
    OPENFILENAMEW o = { sizeof o };
    o.hwndOwner = w; o.lpstrFilter = L"Motion database\0*.mdb\0All files\0*.*\0";
    o.lpstrFile = buf; o.nMaxFile = 1 << 18;
    o.Flags = OFN_ALLOWMULTISELECT | OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&o)) return false;
    vector<std::wstring> paths;
    std::wstring first = buf;                       // folder, then file names
    for (wchar_t* p = buf + first.size() + 1; *p; p += wcslen(p) + 1) paths.push_back(first + L"\\" + p);
    if (paths.empty()) paths.push_back(first);      // only one file selected
    mdbFiles.clear(); mdb.clear();
    for (auto& path : paths) {
        char u[1024] = ""; WideCharToMultiByte(CP_UTF8, 0, path.c_str(), -1, u, sizeof u, 0, 0);
        Bytes d; if (readFile(u, d)) mdbFiles.push_back({ u, d });
    }
    return true;
}
// ---------- tabs ----------
static vector<HWND> modelCtl, animCtl;
static HWND listA, listB, status, imp1, imp2, replaceBtn, exportBtn;
static std::wstring wide16(const string& s) { wchar_t w[512] = L""; MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w, 511); return w; }
static void fill(HWND list, const MdbDoc& d, bool target) {
    LRESULT sel = SendMessageW(list, LB_GETCURSEL, 0, 0), top = SendMessageW(list, LB_GETTOPINDEX, 0, 0);
    SendMessageW(list, LB_RESETCONTENT, 0, 0);
    for (const string& n : d.names) {
        auto it = repl.find(atoi(n.c_str()));
        string item = target && it != repl.end() ? n + "  <-  " + it->second.label : n;
        SendMessageW(list, LB_ADDSTRING, 0, (LPARAM)wide16(item).c_str());
    }
    SendMessageW(list, LB_SETCURSEL, sel, 0); SendMessageW(list, LB_SETTOPINDEX, top, 0);
}
static void switchTab(bool anim) {
    for (HWND c : modelCtl) ShowWindow(c, anim ? SW_HIDE : SW_SHOW);
    for (HWND c : animCtl) ShowWindow(c, anim ? SW_SHOW : SW_HIDE);
}
static HWND make(HWND parent, const wchar_t* cls, const wchar_t* title, DWORD style, int id, int x, int y, int w, int h) {
    HWND c = CreateWindowW(cls, title, WS_CHILD | WS_VISIBLE | style, x, y, w, h, parent, (HMENU)(INT_PTR)id, 0, 0);
    SendMessageW(c, WM_SETFONT, (WPARAM)GetStockObject(DEFAULT_GUI_FONT), 0);
    return c;
}
static LRESULT CALLBACK proc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_CREATE) {
        make(w, L"BUTTON", L"Model", 0, 100, 10, 8, 100, 26);
        make(w, L"BUTTON", L"Animations", 0, 101, 114, 8, 100, 26);
        const wchar_t* names[] = { L"Open DBL", L"Unpack", L"Import glTF", L"Save As", L"Load MDB", L"Auto MDB" };
        for (int i = 0; i < 6; i++)                  // "Auto MDB" sits under "Load MDB"
            modelCtl.push_back(make(w, L"BUTTON", names[i], 0, i + 1, 10 + (i == 5 ? 4 : i) * 130, i == 5 ? 78 : 44, 120, 28));
        text = make(w, L"EDIT", L"Open a .dbl file", WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_READONLY, 0, 0, 0, 0, 0);
        modelCtl.push_back(text);
        DWORD ls = WS_BORDER | WS_VSCROLL | WS_HSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT;
        imp1 = make(w, L"BUTTON", L"Import MDB (to change)", 0, 10, 0, 0, 0, 0);
        imp2 = make(w, L"BUTTON", L"Import MDB (source)", 0, 11, 0, 0, 0, 0);
        listA = make(w, L"LISTBOX", L"", ls, 12, 0, 0, 0, 0);
        listB = make(w, L"LISTBOX", L"", ls, 13, 0, 0, 0, 0);
        replaceBtn = make(w, L"BUTTON", L"Replace", 0, 14, 0, 0, 0, 0);
        exportBtn = make(w, L"BUTTON", L"Export MDB", 0, 15, 0, 0, 0, 0);
        status = make(w, L"STATIC", L"Select one animation in each list, then click Replace", 0, 0, 0, 0, 0, 0);
        animCtl = { imp1, imp2, listA, listB, replaceBtn, exportBtn, status };
        switchTab(false);
    }
    if (m == WM_SIZE) {
        int W = LOWORD(lp), H = HIWORD(lp), half = (W - 30) / 2;
        MoveWindow(text, 10, 116, W - 20, H - 126, TRUE);
        MoveWindow(imp1, 10, 44, half, 28, TRUE); MoveWindow(imp2, 20 + half, 44, half, 28, TRUE);
        MoveWindow(listA, 10, 78, half, H - 156, TRUE); MoveWindow(listB, 20 + half, 78, half, H - 156, TRUE);
        SendMessageW(listA, LB_SETHORIZONTALEXTENT, 600, 0);
        MoveWindow(replaceBtn, 10, H - 68, 120, 28, TRUE); MoveWindow(exportBtn, 140, H - 68, 120, 28, TRUE);
        MoveWindow(status, 10, H - 30, W - 20, 22, TRUE);
    }
    if (m == WM_COMMAND) {
        int id = LOWORD(wp); string p;
        const wchar_t* mdbFilter = L"Motion database\0*.mdb\0All files\0*.*\0";
        if (id == 100 || id == 101) switchTab(id == 101);
        if (id == 5 && ask(w, false, mdbFilter, L"mdb", p)) {
            mdbFiles.clear();
            show(readFile(p, mdb) ? fmt("MDB loaded: %zu animations. Now open the model DBL and click Unpack.", readMotions().size()) : string("Cannot open MDB"));
        }
        if (id == 6 && askMdbFiles(w))
            show(fmt("%zu MDB files loaded. Open the model DBL and click Unpack: matching files are chosen by bone names.", mdbFiles.size()));
        if (id == 1 && ask(w, false, L"DBL\0*.dbl\0All files\0*.*\0", L"dbl", p))
            show(readFile(p, g) && parseDbl() ? fmt("Opened: %zu meshes, %zu texture images.", findMeshes().size(), findTextures().size()) : string("Cannot open DBL"));
        if (id == 2 && !chunks.empty() && ask(w, true, L"glTF\0*.gltf\0", L"gltf", p)) show(unpack(p));
        if (id == 3 && !chunks.empty() && ask(w, false, L"glTF / GLB\0*.gltf;*.glb\0", L"gltf", p)) show(importGltf(p));
        if (id == 4 && !chunks.empty() && ask(w, true, L"DBL\0*.dbl\0All files\0*.*\0", L"dbl", p)) show(writeFile(p, g.data(), g.size()) ? "Saved" : "Write error");
        if ((id == 10 || id == 11) && ask(w, false, mdbFilter, L"mdb", p)) {
            Bytes d; MdbDoc& doc = id == 10 ? docA : docB;
            bool ok = readFile(p, d) && loadDoc(doc, d);
            if (id == 10) repl.clear();
            fill(id == 10 ? listA : listB, doc, id == 10);
            SetWindowTextW(status, ok ? wide16(fmt("Loaded %zu animations", doc.names.size())).c_str() : L"No animations in this file");
        }
        if (id == 14) {
            int a = (int)SendMessageW(listA, LB_GETCURSEL, 0, 0), b = (int)SendMessageW(listB, LB_GETCURSEL, 0, 0);
            if (a >= 0 && b >= 0 && a < (int)docA.names.size() && b < (int)docB.names.size()) {
                repl[atoi(docA.names[a].c_str())] = { docB.data, atoi(docB.names[b].c_str()), docB.names[b] };
                fill(listA, docA, true);
                SetWindowTextW(status, L"Replaced. Click Export MDB to save.");
            }
            else SetWindowTextW(status, L"Select an animation in BOTH lists");
        }
        if (id == 15 && !docA.data.empty() && ask(w, true, mdbFilter, L"mdb", p)) {
            Bytes out = buildMdb();
            SetWindowTextW(status, !out.empty() && writeFile(p, out.data(), out.size()) ? L"Exported" : L"Write error");
        }
    }
    if (m == WM_DESTROY) PostQuitMessage(0);
    return DefWindowProcW(w, m, wp, lp);
}
#define DBL_VIEWER
#include "viewer.h"
int WINAPI WinMain(HINSTANCE h, HINSTANCE, LPSTR, int show_) {
    CoInitialize(0);
    WNDCLASSW wc = {}; wc.lpfnWndProc = proc; wc.hInstance = h; wc.lpszClassName = L"dbltool";
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1); wc.hCursor = LoadCursor(0, IDC_ARROW);
    RegisterClassW(&wc);
    HWND mw = CreateWindowW(L"dbltool", L"DBL Unpacker", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 700, 480, 0, 0, h, 0);
    addProjectButton(mw);
    ShowWindow(mw, show_);
    MSG msg;
    while (GetMessageW(&msg, 0, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }
    return 0;
}
#else
int main(int c, char** v) {   // test harness
    if (c < 3 || !readFile(v[1], g) || !parseDbl()) return 1;
    if (c > 3) readFile(v[3], mdb);
    Bytes orig = g;
    puts(unpack(v[2]).c_str()); puts(importGltf(v[2]).c_str());
    size_t d = 0; for (size_t i = 0; i < g.size(); i++) d += g[i] != orig[i];
    printf("changed bytes after round trip: %zu\n", d);
}
#endif