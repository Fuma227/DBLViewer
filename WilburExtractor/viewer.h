// OpenGL viewer + project tree in the main window. Include in main.cpp right before WinMain (inside #ifdef _WIN32).
// Compiles to nothing unless main.cpp defines DBL_VIEWER before including it.
#ifdef DBL_VIEWER
#pragma message("viewer.h: viewer code is included")
#include <commctrl.h>
#include <shlobj.h>
#include <GL/gl.h>
#include <functional>
#include <mmsystem.h>
#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "opengl32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shell32.lib")

typedef std::array<float, 16> M4;
struct VNode { float t[3] = { 0,0,0 }, q[4] = { 0,0,0,1 }, s[3] = { 1,1,1 }; M4 m{}; bool hasM = false; int parent = -1, mesh = -1, skin = -1; bool hidden = false; string name; };
struct VPart { vector<float> pos, uv, jn, ix, col; int tex = -1; bool blend = false; float alpha = 1; };
struct VChan { int node, path; vector<float> in, out; };
struct VClip { string name; float len = 0; vector<VChan> ch; };
static vector<VNode> vNodes; static vector<vector<VPart>> vMeshes; static vector<VClip> vClips;
static vector<std::pair<vector<int>, vector<float>>> vSkins;   // joints, inverse bind
static vector<GLuint> vTex;
static HWND vWin, vGl, vCombo, vPlay, vSlider, vLabel, vChkTex, vChkBones, pWin, pTree;
static HDC vDc; static HGLRC vRc;
static float vFrame = 0, vYaw = 0.5f, vPitch = 0.2f, vDist = 5, vCenter[3] = { 0,0,0 }, vSize = 1;
static bool vPaused = false; static int vClip = -1; static std::wstring vDbl;

static bool vFly = false; static float vZoomDist = 5;
static HWND vCamLabel, vCamMode, vSpeed, vSpeedText;
static float vSpeedVal = 1.0f; static HWND vSpeedEdit; static bool vSpeedSync = false;
static float vCamSpeed() { return vSpeedVal; }// в Fly: vDist = 0, а vCenter это позиция камеры
static void vMoveEye(float fwd, float right, float up) {
    float sy = sinf(vYaw), cy = cosf(vYaw), sp = sinf(vPitch), cp = cosf(vPitch);
    vCenter[0] += sy * cp * fwd + cy * right;
    vCenter[1] += -sp * fwd + up;
    vCenter[2] += -cy * cp * fwd + sy * right;
}
static void vSetFly(bool fly) {
    if (fly == vFly) return;
    if (fly) { vZoomDist = vDist; vMoveEye(-vDist, 0, 0); vDist = 0; }
    else { vDist = vZoomDist; vMoveEye(vDist, 0, 0); }
    vFly = fly;
}
static GLuint vImg = 0; static int vImgW = 0, vImgH = 0, vImgIdx = 0;
static void vFlyTick(float dt) {
    if (!vFly || vImgW || GetFocus() != vGl) return;
    auto key = [](int c) { return (GetAsyncKeyState(c) & 0x8000) ? 1.f : 0.f; };
    float s = vSize * 0.5f * vCamSpeed() * dt * (key(VK_SHIFT) ? 3.f : 1.f);
    vMoveEye((key('W') - key('S')) * s, (key('D') - key('A')) * s, (key('E') - key('Q')) * s);
}
struct PItem { std::wstring path; bool dir, filled; };
static vector<PItem> pItems;
static string u8(const std::wstring& w) { char b[1024] = ""; WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, b, 1023, 0, 0); return b; }

static void vGlobals(vector<M4>& out) {
    vector<VNode> n = vNodes;
    if (vClip >= 0) for (const VChan& c : vClips[vClip].ch) {
        if (c.in.empty()) continue;
        float t = vFrame / 30.f; size_t hi = std::lower_bound(c.in.begin(), c.in.end(), t) - c.in.begin();
        size_t b = std::min(hi, c.in.size() - 1), a = b ? b - 1 : 0;
        float k = c.in[b] > c.in[a] ? std::min(std::max((t - c.in[a]) / (c.in[b] - c.in[a]), 0.f), 1.f) : 0;
        int comps = c.path == 1 ? 4 : 3; if (c.out.size() < c.in.size() * comps) continue;
        float* d = c.path == 0 ? n[c.node].t : c.path == 1 ? n[c.node].q : n[c.node].s;
        for (int i = 0; i < comps; i++) d[i] = c.out[a * comps + i] * (1 - k) + c.out[b * comps + i] * k;
    }
    out.assign(n.size(), M4{}); vector<char> done(n.size());
    std::function<void(int)> go = [&](int i) {
        if (done[i]) return; done[i] = 1;
        VNode& v = n[i]; M4 l = v.m;
        if (!v.hasM) {
            float x = v.q[0], y = v.q[1], z = v.q[2], w = v.q[3], len = sqrtf(x * x + y * y + z * z + w * w);
            if (len > 0) { x /= len; y /= len; z /= len; w /= len; }
            l = { (1 - 2 * (y * y + z * z)) * v.s[0], 2 * (x * y + z * w) * v.s[0], 2 * (x * z - y * w) * v.s[0], 0,
                  2 * (x * y - z * w) * v.s[1], (1 - 2 * (x * x + z * z)) * v.s[1], 2 * (y * z + x * w) * v.s[1], 0,
                  2 * (x * z + y * w) * v.s[2], 2 * (y * z - x * w) * v.s[2], (1 - 2 * (x * x + y * y)) * v.s[2], 0,
                  v.t[0], v.t[1], v.t[2], 1 };
        }
        if (v.parent >= 0) { go(v.parent); mul(out[v.parent].data(), l.data(), out[i].data()); }
        else out[i] = l;
        };
    for (int i = 0; i < (int)n.size(); i++) go(i);
}
// skinned world-space positions of one part
static vector<float> vPose(const VPart& p, int node, const vector<M4>& gm) {
    vector<M4> jm; int sk = vNodes[node].skin;
    if (sk >= 0) for (size_t k = 0; k < vSkins[sk].first.size(); k++) { M4 r; mul(gm[vSkins[sk].first[k]].data(), &vSkins[sk].second[16 * k], r.data()); jm.push_back(r); }
    vector<float> out(p.pos.size());
    for (size_t i = 0; i < p.pos.size() / 3; i++) {
        const float* m = gm[node].data();
        if (!jm.empty() && p.jn.size() >= 4 * i + 4) m = jm[std::min((size_t)p.jn[4 * i], jm.size() - 1)].data();
        const float* v = &p.pos[3 * i];
        for (int r = 0; r < 3; r++) out[3 * i + r] = m[r] * v[0] + m[4 + r] * v[1] + m[8 + r] * v[2] + m[12 + r];
    }
    return out;
}
static vector<Tex> vDblTex; static std::wstring vSel; static HWND vSound; static bool vHasSound = false;
static void vSetImage(int w, int h, const Bytes& px) {
    wglMakeCurrent(vDc, vRc);
    if (!vImg) glGenTextures(1, &vImg);
    glBindTexture(GL_TEXTURE_2D, vImg);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    vImgW = w; vImgH = h; InvalidateRect(vGl, 0, FALSE);
}
static void vShowDblTex(int i) {
    if (vDblTex.empty()) return;
    vImgIdx = (i + (int)vDblTex.size()) % (int)vDblTex.size();
    const Tex& t = vDblTex[vImgIdx]; vSetImage(t.w, t.h, texRgba(t));
    show(fmt("Texture %d / %zu: %s (%dx%d). Use < frame / frame > to switch.", vImgIdx + 1, vDblTex.size(), t.name.c_str(), t.w, t.h));
}
static bool vGeoDirty = true; static GLuint vList = 0; static vector<M4> vGm;
static void vBuild(bool useTex) {
    vGlobals(vGm);
    if (!vList) vList = glGenLists(2);
    for (int pass = 0; pass < 2; pass++) {
        glNewList(vList + pass, GL_COMPILE);
    for (size_t n = 0; n < vNodes.size(); n++) {
        if (vNodes[n].mesh < 0 || vNodes[n].hidden) continue;
        for (const VPart& p : vMeshes[vNodes[n].mesh]) {
            if (p.blend != (pass == 1)) continue;
            vector<float> v = vPose(p, (int)n, vGm);
            bool t = useTex && p.tex >= 0 && !p.uv.empty();
            if (t) { glEnable(GL_TEXTURE_2D); glBindTexture(GL_TEXTURE_2D, vTex[p.tex]); }
            else glDisable(GL_TEXTURE_2D);
            float a = t ? 0.6f : 0.2f, d = t ? 0.4f : 0.6f;
            float amb[4] = { a, a, a, 1 }, dif[4] = { d, d, d, 1 };
            glLightModelfv(GL_LIGHT_MODEL_AMBIENT, amb); glLightfv(GL_LIGHT0, GL_DIFFUSE, dif);
            glBegin(GL_TRIANGLES);
            for (size_t i = 0; i + 2 < p.ix.size(); i += 3) {
                size_t q[3] = { (size_t)p.ix[i], (size_t)p.ix[i + 1], (size_t)p.ix[i + 2] };
                if (std::max(q[0], std::max(q[1], q[2])) >= v.size() / 3) continue;
                float e[3], f[3];
                for (int k = 0; k < 3; k++) { e[k] = v[3 * q[1] + k] - v[3 * q[0] + k]; f[k] = v[3 * q[2] + k] - v[3 * q[0] + k]; }
                float nx = e[1] * f[2] - e[2] * f[1], ny = e[2] * f[0] - e[0] * f[2], nz = e[0] * f[1] - e[1] * f[0];
                float len = sqrtf(nx * nx + ny * ny + nz * nz);
                if (len > 0) glNormal3f(nx / len, ny / len, nz / len);
                for (size_t j : q) {
                    glColor4f(1, 1, 1, p.alpha);
                    if (t) glTexCoord2fv(&p.uv[2 * j]); glVertex3fv(&v[3 * j]);
                }
            }
            glEnd();
        }
    }
    glEndList();
    }
}
static std::set<int> vSelSet;
static void vSelectNode(int node);
// какой объект под мышкой (-1 = пустое место)
static int vPick(int mx, int my) {
    if (vGm.size() != vNodes.size()) return -1;
    RECT rc; GetClientRect(vGl, &rc); float W = (float)std::max(1L, rc.right), H = (float)std::max(1L, rc.bottom);
    float sy = sinf(vYaw), cy = cosf(vYaw), sp = sinf(vPitch), cp = cosf(vPitch);
    float F[3] = { sy * cp, -sp, -cy * cp }, R[3] = { cy, 0, sy }, U[3] = { sy * sp, cp, -cy * sp };
    float x = (2 * mx / W - 1) * 0.41f * W / H, y = (1 - 2 * my / H) * 0.41f, o[3], d[3];
    for (int k = 0; k < 3; k++) { o[k] = vCenter[k] - F[k] * vDist; d[k] = F[k] + R[k] * x + U[k] * y; }
    auto cross = [](const float* a, const float* b, float* r) { r[0] = a[1] * b[2] - a[2] * b[1]; r[1] = a[2] * b[0] - a[0] * b[2]; r[2] = a[0] * b[1] - a[1] * b[0]; };
    auto dot = [](const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    float best = 1e30f; int hit = -1;
    for (size_t n = 0; n < vNodes.size(); n++) {
        if (vNodes[n].mesh < 0 || vNodes[n].hidden) continue;
        for (const VPart& p : vMeshes[vNodes[n].mesh]) {
            vector<float> v = vPose(p, (int)n, vGm);
            for (size_t i = 0; i + 2 < p.ix.size(); i += 3) {
                size_t a = (size_t)p.ix[i], b = (size_t)p.ix[i + 1], c = (size_t)p.ix[i + 2];
                if (std::max(a, std::max(b, c)) >= v.size() / 3) continue;
                float e1[3], e2[3], T[3], P[3], Q[3];
                for (int k = 0; k < 3; k++) { e1[k] = v[3 * b + k] - v[3 * a + k]; e2[k] = v[3 * c + k] - v[3 * a + k]; T[k] = o[k] - v[3 * a + k]; }
                cross(d, e2, P); float det = dot(e1, P);
                if (fabsf(det) < 1e-20f) continue;
                cross(T, e1, Q);
                float s = dot(T, P) / det, q = dot(d, Q) / det, t = dot(e2, Q) / det;
                if (s >= 0 && q >= 0 && s + q <= 1 && t > 0 && t < best) { best = t; hit = (int)n; }
            }
        }
    }
    return hit;
}
static void vDraw() {
    if (!vRc) return;
    wglMakeCurrent(vDc, vRc);
    RECT rc; GetClientRect(vGl, &rc); int W = rc.right, H = std::max(1L, rc.bottom);
    glViewport(0, 0, W, H); glClearColor(0.22f, 0.23f, 0.25f, 1); glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    if (vImgW) {                                  // 2D texture view
        glDisable(GL_DEPTH_TEST); glDisable(GL_ALPHA_TEST); glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glMatrixMode(GL_PROJECTION); glLoadIdentity(); glMatrixMode(GL_MODELVIEW); glLoadIdentity();
        float k = 0.95f * std::min((float)W / vImgW, (float)H / vImgH), x = vImgW * k / std::max(1, W), y = vImgH * k / H;
        glEnable(GL_TEXTURE_2D); glBindTexture(GL_TEXTURE_2D, vImg); glColor3f(1, 1, 1);
        glBegin(GL_QUADS);
        glTexCoord2f(0, 0); glVertex2f(-x, y); glTexCoord2f(1, 0); glVertex2f(x, y);
        glTexCoord2f(1, 1); glVertex2f(x, -y); glTexCoord2f(0, 1); glVertex2f(-x, -y);
        glEnd(); glDisable(GL_BLEND); SwapBuffers(vDc); return;
    }
    bool useTex = SendMessageW(vChkTex, BM_GETCHECK, 0, 0) == BST_CHECKED;
    static float lastFrame = -1; static int lastClip = -2; static bool lastTex = false;
    if (vGeoDirty || lastFrame != vFrame || lastClip != vClip || lastTex != useTex) {
        vBuild(useTex); vGeoDirty = false; lastFrame = vFrame; lastClip = vClip; lastTex = useTex;
    }
    glEnable(GL_DEPTH_TEST); glEnable(GL_ALPHA_TEST); glAlphaFunc(GL_GREATER, 0.1f);
    auto proj = [&](double zn, double zf) {
        double t = zn * 0.41, s = t * W / H;
        glMatrixMode(GL_PROJECTION); glLoadIdentity(); glFrustum(-s, s, -t, t, zn, zf);
        glMatrixMode(GL_MODELVIEW);
        };
    glMatrixMode(GL_MODELVIEW); glLoadIdentity();
    glTranslatef(0, 0, -vDist); glRotatef(vPitch * 57.3f, 1, 0, 0); glRotatef(vYaw * 57.3f, 0, 1, 0);
    glTranslatef(-vCenter[0], -vCenter[1], -vCenter[2]);
    glEnable(GL_LIGHTING); glEnable(GL_LIGHT0); glEnable(GL_COLOR_MATERIAL);
    glLightModeli(GL_LIGHT_MODEL_TWO_SIDE, 1); glColor3f(1, 1, 1);
    auto scene = [&]() {
        glCallList(vList);
        glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDepthMask(GL_FALSE); glAlphaFunc(GL_GREATER, 0.01f);
        glCallList(vList + 1);
        glDepthMask(GL_TRUE); glDisable(GL_BLEND); glAlphaFunc(GL_GREATER, 0.1f);
        };
    proj(vSize * 0.01, vSize * 100);          // дальняя часть
    scene();
    glClear(GL_DEPTH_BUFFER_BIT);
    proj(vSize * 0.00001, vSize * 0.0101);    // то, что вплотную к камере
    scene();
    proj(vSize * 0.00001, vSize * 100);       // для отрисовки костей
    glDisable(GL_LIGHTING); glDisable(GL_COLOR_MATERIAL);
    if (!vSelSet.empty()) {                   // сетка выделенных объектов
        glDisable(GL_TEXTURE_2D); glDisable(GL_DEPTH_TEST); glDisable(GL_ALPHA_TEST);
        glPolygonMode(GL_FRONT_AND_BACK, GL_LINE); glColor3f(1, 1, 1);
        for (int n : vSelSet) {
            if (n >= (int)vNodes.size() || vNodes[n].mesh < 0 || vNodes[n].hidden) continue;
            for (const VPart& p : vMeshes[vNodes[n].mesh]) {
                vector<float> v = vPose(p, n, vGm);
                glBegin(GL_TRIANGLES);
                for (size_t i = 0; i + 2 < p.ix.size(); i += 3) {
                    size_t a = (size_t)p.ix[i], b = (size_t)p.ix[i + 1], c = (size_t)p.ix[i + 2];
                    if (std::max(a, std::max(b, c)) >= v.size() / 3) continue;
                    glVertex3fv(&v[3 * a]); glVertex3fv(&v[3 * b]); glVertex3fv(&v[3 * c]);
                }
                glEnd();
            }
        }
        glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    }
    if (SendMessageW(vChkBones, BM_GETCHECK, 0, 0) == BST_CHECKED) {
        glDisable(GL_TEXTURE_2D); glDisable(GL_DEPTH_TEST);
        std::set<int> joints; for (auto& s : vSkins) joints.insert(s.first.begin(), s.first.end());
        glColor3f(1, 0.85f, 0.1f); glBegin(GL_LINES);
        for (int j : joints) { int par = vNodes[j].parent; if (par >= 0 && joints.count(par)) { glVertex3fv(&vGm[par][12]); glVertex3fv(&vGm[j][12]); } }
        glEnd();
        glPointSize(5); glColor3f(1, 0.3f, 0.2f); glBegin(GL_POINTS); for (int j : joints) glVertex3fv(&vGm[j][12]); glEnd();
    }
    SwapBuffers(vDc);
}
static void vUpdateUi() {
    int last = vClip >= 0 ? (int)(vClips[vClip].len * 30 + 0.5f) : 0;
    SendMessageW(vSlider, TBM_SETRANGE, TRUE, MAKELPARAM(0, last));
    SendMessageW(vSlider, TBM_SETPOS, TRUE, (int)vFrame);
    SetWindowTextW(vLabel, wide16(fmt("Frame %d / %d", (int)vFrame, last)).c_str());
    SetWindowTextW(vPlay, vPaused ? L"Play" : L"Pause");
}
static void vStep(int d) {
    if (vImgW && !vDblTex.empty()) { vShowDblTex(vImgIdx + d); return; }
    if (vClip < 0) return;
    int last = (int)(vClips[vClip].len * 30 + 0.5f);
    vPaused = true; vFrame = float(((int)vFrame + d + last + 1) % (last + 1)); vUpdateUi();
}
static LRESULT CALLBACK vGlProc(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    static int mx, my;
    int x = (short)LOWORD(lp), y = (short)HIWORD(lp);
    if (m == WM_LBUTTONDOWN || m == WM_RBUTTONDOWN) { SetFocus(w); SetCapture(w); mx = x; my = y; }
    if (m == WM_LBUTTONUP || m == WM_RBUTTONUP) ReleaseCapture();
    static int px, py;
    if (m == WM_LBUTTONDOWN) { px = x; py = y; }
    if (m == WM_LBUTTONUP && !vImgW && abs(x - px) <= 8 && abs(y - py) <= 8)
        vSelectNode(vPick(x, y));   // -1 (пустота) снимает выделение
    if (m == WM_MOUSEMOVE && GetCapture() == w) {
        bool rotate = (wp & (vFly ? MK_RBUTTON : MK_LBUTTON)) != 0;
        bool pan = (wp & (vFly ? MK_LBUTTON : MK_RBUTTON)) != 0;
        if (rotate) {
            float r = vFly ? 0.004f : 0.01f;
            vYaw += (x - mx) * r; vPitch += (y - my) * r;
            if (vFly) vPitch = std::max(-1.55f, std::min(1.55f, vPitch));
        }
        else if (pan) {
            float k = (vFly ? vSize : vDist) / 700 * vCamSpeed(), dx = (x - mx) * k, dy = (y - my) * k;
            vCenter[0] -= cosf(vYaw) * dx; vCenter[2] -= sinf(vYaw) * dx; vCenter[1] += dy;
        }
        mx = x; my = y;
    }
    if (m == WM_MOUSEWHEEL) {
        bool in = GET_WHEEL_DELTA_WPARAM(wp) > 0;
        if (vFly) vMoveEye((in ? 0.1f : -0.1f) * vSize * vCamSpeed(), 0, 0);
        else vDist *= powf(in ? 0.85f : 1.18f, vCamSpeed());
        return 0;
    }
    if (m == WM_KEYDOWN) {
        if (wp == VK_SPACE) { vPaused = !vPaused; vUpdateUi(); }
        if (wp == VK_LEFT) vStep(-1);
        if (wp == VK_RIGHT) vStep(1);
    }
    if (m == WM_PAINT) { PAINTSTRUCT ps; BeginPaint(w, &ps); vDraw(); EndPaint(w, &ps); return 0; }
    return DefWindowProcW(w, m, wp, lp);
}
static bool vAnimTab = false; static string vLast;
static HWND vParts; static bool vFilling = false;
struct TItem { HTREEITEM h; int node, parent; bool unit; vector<int> kids; };
static vector<TItem> vItems;
static vector<string> vImgNames;
static int vSelItem = -1;

static void vCollect(int i) {
    if (vItems[i].node >= 0) vSelSet.insert(vItems[i].node);
    for (int k : vItems[i].kids) vCollect(k);
}
static bool vInBranch(int i, int root) {
    for (; i >= 0; i = vItems[i].parent) if (i == root) return true;
    return false;
}
static void vSelectItem(int i) {
    vSelItem = i; vSelSet.clear(); if (i >= 0) vCollect(i);
    vFilling = true;
    SendMessageW(vParts, TVM_SELECTITEM, TVGN_CARET, (LPARAM)(i >= 0 ? vItems[i].h : 0));
    vFilling = false;
    InvalidateRect(vParts, 0, TRUE); InvalidateRect(vGl, 0, FALSE);
}
// клик в 3D: сначала всё тело / вся перчатка, повторный клик: одна часть
static void vSelectNode(int node) {
    int leaf = -1;
    for (size_t i = 0; i < vItems.size(); i++) if (node >= 0 && vItems[i].node == node) leaf = (int)i;
    if (leaf < 0) { vSelectItem(-1); return; }
    int unit = leaf;
    for (int i = leaf; i >= 0; i = vItems[i].parent) if (vItems[i].unit) unit = i;
    vSelectItem(vSelItem >= 0 && vInBranch(vSelItem, unit) ? leaf : unit);
}
static int vAddItem(int parent, const string& name, int node, bool unit) {
    int id = (int)vItems.size();
    std::wstring w = wide16(name);
    TVINSERTSTRUCTW t = {};
    t.hParent = parent < 0 ? TVI_ROOT : vItems[parent].h; t.hInsertAfter = TVI_LAST;
    t.item.mask = TVIF_TEXT | TVIF_PARAM; t.item.pszText = (LPWSTR)w.c_str(); t.item.lParam = id;
    HTREEITEM h = (HTREEITEM)SendMessageW(vParts, TVM_INSERTITEMW, 0, (LPARAM)&t);
    vItems.push_back({ h, node, parent, unit, {} });
    if (parent >= 0) vItems[parent].kids.push_back(id);
    return id;
}
static void vSetCheck(int i, bool on) {
    TVITEMW it = {}; it.mask = TVIF_STATE; it.hItem = vItems[i].h;
    it.stateMask = TVIS_STATEIMAGEMASK; it.state = INDEXTOSTATEIMAGEMASK(on ? 2 : 1);
    SendMessageW(vParts, TVM_SETITEMW, 0, (LPARAM)&it);
}
static bool vRefreshChecks(int i) {
    bool on = vItems[i].node >= 0 && !vNodes[vItems[i].node].hidden;
    for (int k : vItems[i].kids) on |= vRefreshChecks(k);
    vSetCheck(i, on); return on;
}
static void vRefreshAll() {
    for (size_t i = 0; i < vItems.size(); i++) if (vItems[i].parent < 0) vRefreshChecks((int)i);
    vGeoDirty = true; InvalidateRect(vGl, 0, FALSE);
}
static void vHideBranch(int i, bool hidden) {
    if (vItems[i].node >= 0) vNodes[vItems[i].node].hidden = hidden;
    for (int k : vItems[i].kids) vHideBranch(k, hidden);
}
static void vCheckClicked(int i) {
    if (i < 0 || i >= (int)vItems.size()) return;
    TVITEMW it = {}; it.mask = TVIF_STATE; it.hItem = vItems[i].h; it.stateMask = TVIS_STATEIMAGEMASK;
    SendMessageW(vParts, TVM_GETITEMW, 0, (LPARAM)&it);
    vHideBranch(i, (it.state >> 12) != 2);
    vRefreshAll();
}
static void vFillParts() {
    vFilling = true;
    SendMessageW(vParts, TVM_DELETEITEM, 0, (LPARAM)TVI_ROOT);
    vItems.clear(); vSelSet.clear(); vSelItem = -1;
    string model = u8(vDbl);
    model = model.substr(model.find_last_of("\\/") + 1); model = model.substr(0, model.rfind('.'));

    std::map<int, std::map<int, vector<int>>> skins;   // skin -> текстура -> объекты
    vector<int> other;
    for (size_t i = 0; i < vNodes.size(); i++) {
        if (vNodes[i].mesh < 0) continue;
        if (vNodes[i].skin >= 0 && !vMeshes[vNodes[i].mesh].empty()) skins[vNodes[i].skin][vMeshes[vNodes[i].mesh][0].tex].push_back((int)i);
        else other.push_back((int)i);
    }
    for (auto& sk : skins) {
        int root = vAddItem(-1, skins.size() > 1 ? fmt("%s %d", model.c_str(), sk.first) : model, -1, false);
        size_t most = 0; for (auto& g : sk.second) most = std::max(most, g.second.size());
        for (auto& g : sk.second) {
            string name = g.first >= 0 && g.first < (int)vImgNames.size() ? vImgNames[g.first] : "no texture";
            if (name.compare(0, 3, "tex") == 0 && name.find('_') != string::npos) name = name.substr(name.find('_') + 1);
            if (name.size() > 3 && name.compare(name.size() - 3, 3, "_f0") == 0) name.resize(name.size() - 3);
            bool glove = lower(name).find("glove") != string::npos;
            if (!glove && g.second.size() == most) name = "Тело (" + name + ")";

            vector<int> left, right, mid;
            for (int n : g.second) {
                const string& s = vNodes[n].name;
                if (glove && s.find("lef") != string::npos) left.push_back(n);
                else if (glove && s.find("rig") != string::npos) right.push_back(n);
                else mid.push_back(n);
            }
            bool sides = !left.empty() && !right.empty();
            int group = vAddItem(root, name, -1, !sides);
            auto leaves = [&](int parent, const vector<int>& list) { for (int n : list) vAddItem(parent, vNodes[n].name, n, false); };
            if (sides) {
                leaves(vAddItem(group, "Левая", -1, true), left);
                leaves(vAddItem(group, "Правая", -1, true), right);
                leaves(group, mid);
            }
            else { leaves(group, left); leaves(group, right); leaves(group, mid); }
        }
        SendMessageW(vParts, TVM_EXPAND, TVE_EXPAND, (LPARAM)vItems[root].h);
    }
    // обычные объекты сцены: по родителям из glTF
    std::map<int, int> made;
    std::function<int(int)> add = [&](int n) {
        if (made.count(n)) return made[n];
        int p = vNodes[n].parent >= 0 ? add(vNodes[n].parent) : -1;
        return made[n] = vAddItem(p, vNodes[n].name, vNodes[n].mesh >= 0 ? n : -1, false);
        };
    for (int n : other) add(n);
    vRefreshAll();
    vFilling = false;
}
static void vCheckAll(bool on) {
    for (const TItem& t : vItems) if (t.node >= 0) vNodes[t.node].hidden = !on;
    vRefreshAll();
}
static void vInit(HWND w) {
    vWin = pWin = w;
    INITCOMMONCONTROLSEX ic = { sizeof ic, ICC_TREEVIEW_CLASSES | ICC_BAR_CLASSES | ICC_LISTVIEW_CLASSES }; InitCommonControlsEx(&ic);
    WNDCLASSW wc = {}; wc.lpfnWndProc = vGlProc; wc.lpszClassName = L"dblgl"; wc.style = CS_OWNDC; wc.hCursor = LoadCursor(0, IDC_ARROW); RegisterClassW(&wc);
    pTree = make(w, WC_TREEVIEWW, L"", WS_BORDER | TVS_HASLINES | TVS_HASBUTTONS | TVS_LINESATROOT | TVS_SHOWSELALWAYS, 209, 0, 0, 0, 0);
    vParts = make(w, WC_TREEVIEWW, L"", WS_BORDER | TVS_HASLINES | TVS_HASBUTTONS | TVS_LINESATROOT | TVS_SHOWSELALWAYS, 217, 0, 0, 0, 0);
    SetWindowLongPtrW(vParts, GWL_STYLE, GetWindowLongPtrW(vParts, GWL_STYLE) | TVS_CHECKBOXES);
    make(w, L"BUTTON", L"Show all", 0, 218, 0, 0, 0, 0); make(w, L"BUTTON", L"Hide all", 0, 219, 0, 0, 0, 0);
    vCombo = make(w, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL, 201, 0, 0, 100, 400);
    vPlay = make(w, L"BUTTON", L"Pause", 0, 202, 0, 0, 0, 0);
    make(w, L"BUTTON", L"< frame", 0, 203, 0, 0, 0, 0); make(w, L"BUTTON", L"frame >", 0, 204, 0, 0, 0, 0);
    vChkTex = make(w, L"BUTTON", L"Textures", BS_AUTOCHECKBOX, 205, 0, 0, 0, 0);
    vChkBones = make(w, L"BUTTON", L"Bones", BS_AUTOCHECKBOX, 206, 0, 0, 0, 0);
    SendMessageW(vChkTex, BM_SETCHECK, BST_CHECKED, 0);
    vSlider = make(w, TRACKBAR_CLASSW, L"", TBS_NOTICKS, 207, 0, 0, 0, 0);
    vLabel = make(w, L"STATIC", L"", 0, 210, 0, 0, 0, 0);
    vGl = make(w, L"dblgl", L"", 0, 208, 0, 0, 100, 100);
    vDc = GetDC(vGl);
    PIXELFORMATDESCRIPTOR pf = { sizeof pf, 1, PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER, PFD_TYPE_RGBA, 32 };
    pf.cDepthBits = 24; SetPixelFormat(vDc, ChoosePixelFormat(vDc, &pf), &pf);
    vRc = wglCreateContext(vDc);
    SendMessageW(vCombo, CB_ADDSTRING, 0, (LPARAM)L"(rest pose)"); SendMessageW(vCombo, CB_SETCURSEL, 0, 0);
    vUpdateUi(); SetTimer(w, 77, 16, 0);
    vCamLabel = make(w, L"STATIC", L"Camera type", 0, 222, 0, 0, 0, 0);
    vCamMode = make(w, L"COMBOBOX", L"", CBS_DROPDOWNLIST, 220, 0, 0, 90, 100);
    SendMessageW(vCamMode, CB_ADDSTRING, 0, (LPARAM)L"Zoom");
    SendMessageW(vCamMode, CB_ADDSTRING, 0, (LPARAM)L"Fly");
    SendMessageW(vCamMode, CB_SETCURSEL, 0, 0);
    vSpeedText = make(w, L"STATIC", L"Speed:", 0, 223, 0, 0, 0, 0);
    vSpeedSync = true;
    vSpeedEdit = make(w, L"EDIT", L"1", WS_BORDER | ES_AUTOHSCROLL, 224, 0, 0, 0, 0);
    vSpeedSync = false;
    vSpeed = make(w, TRACKBAR_CLASSW, L"", TBS_NOTICKS, 221, 0, 0, 0, 0);
    SendMessageW(vSpeed, TBM_SETRANGE, TRUE, MAKELPARAM(0, 400));   // 0.00 ... 4.00
    SendMessageW(vSpeed, TBM_SETPAGESIZE, 0, 10);
    SendMessageW(vSpeed, TBM_SETPOS, TRUE, 100);                    // 1.00
}
static void vMove(HWND c, int x, int y, int w, int h) { MoveWindow(c, x, y, std::max(0, w), std::max(0, h), TRUE); }
// left: project tree, middle: 3D view, right: MDB lists (Animations tab)
static void vLayout(HWND w) {
    RECT rc; GetClientRect(w, &rc); int W = rc.right, H = rc.bottom, top = 112;
    int parts = (int)vItems.size(); bool list = parts > 0;
    int tw = pItems.empty() && !list ? 0 : 270, rw = vAnimTab ? std::min(440, W / 3) : 0, logH = vAnimTab ? 0 : 90;
    int x = 10 + tw, cw = W - x - 10 - rw, combo = std::max(120, std::min(360, cw - 260));
    ShowWindow(pTree, pItems.empty() ? SW_HIDE : SW_SHOW);
    int split = !list ? H - 10 : pItems.empty() ? top : top + (H - top) * 6 / 10;
    vMove(pTree, 10, top, tw - 10, split - top - (list ? 6 : 0));
    for (int id : { 217, 218, 219 }) ShowWindow(GetDlgItem(w, id), list ? SW_SHOW : SW_HIDE);
    vMove(GetDlgItem(w, 218), 10, split, 127, 24); vMove(GetDlgItem(w, 219), 143, split, 127, 24);
    vMove(vParts, 10, split + 28, tw - 10, H - split - 38);
    vMove(vCombo, x, top, combo, 400); vMove(vPlay, x + combo + 8, top, 70, 24);
    vMove(vChkTex, x + combo + 90, top + 2, 80, 20); vMove(vChkBones, x + combo + 178, top + 2, 70, 20);
    vMove(GetDlgItem(w, 203), x, top + 30, 60, 24); vMove(GetDlgItem(w, 204), x + 64, top + 30, 60, 24);
    vMove(vSlider, x + 130, top + 30, cw - 250, 26); vMove(vLabel, x + cw - 115, top + 35, 115, 20);
    vMove(vCamLabel, x, top + 65, 80, 20); vMove(vCamMode, x + 84, top + 61, 90, 100);
    vMove(vSpeedText, x + 186, top + 65, 45, 20); vMove(vSpeedEdit, x + 232, top + 62, 55, 22);
    vMove(vSpeed, x + 295, top + 61, std::min(220, cw - 295), 26);
    vMove(vGl, x, top + 92, cw, H - top - 102 - logH);    ShowWindow(GetDlgItem(w, 215), vAnimTab ? SW_SHOW : SW_HIDE); ShowWindow(GetDlgItem(w, 216), vAnimTab ? SW_SHOW : SW_HIDE);
    if (!vAnimTab) { vMove(text, x, H - logH - 5, cw, logH); return; }
    int rx = W - rw, half = (rw - 20) / 2;
    vMove(imp1, rx, top, half, 28); vMove(imp2, rx + half + 10, top, half, 28);
    vMove(listA, rx, top + 34, half, H - top - 142); vMove(listB, rx + half + 10, top + 34, half, H - top - 142);
    vMove(replaceBtn, rx, H - 68, 120, 28); vMove(exportBtn, rx + 130, H - 68, 120, 28);
    vMove(status, rx, H - 30, rw - 10, 22);
    vMove(GetDlgItem(w, 215), rx, H - 102, 160, 28); vMove(GetDlgItem(w, 216), rx + 170, H - 102, 120, 28);
}
static void vCompact(VPart& p) {
    std::map<size_t, size_t> ids; vector<float> pos, uv, jn, col;
    auto copy = [](const vector<float>& from, vector<float>& to, size_t v, size_t n) {
        if (from.size() >= n * (v + 1)) to.insert(to.end(), from.begin() + n * v, from.begin() + n * (v + 1));
        };
    for (float& f : p.ix) {
        size_t v = (size_t)f; auto it = ids.insert({ v, ids.size() });
        if (it.second) { copy(p.pos, pos, v, 3); copy(p.uv, uv, v, 2); copy(p.jn, jn, v, 4); copy(p.col, col, v, 4); }
        f = (float)it.first->second;
    }
    p.pos = pos; p.uv = uv; p.jn = jn; p.col = col;
}
static bool vLoad(const string& path) {
    Gltf x; if (!x.load(path)) return false;
    wglMakeCurrent(vDc, vRc);
    if (!vTex.empty()) glDeleteTextures((GLsizei)vTex.size(), vTex.data());
    std::set<size_t> hid; if (path == vLast) for (size_t i = 0; i < vNodes.size(); i++) if (vNodes[i].hidden) hid.insert(i);
    vGeoDirty = true;
    vTex.clear(); vNodes.clear(); vMeshes.clear(); vClips.clear(); vSkins.clear(); vImgW = 0; vDblTex.clear(); vClip = -1; vFrame = 0; vPaused = false;
    vImgNames.clear();
    for (const J& im : x.j["images"].a) {
        vImgNames.push_back(im["name"].s);
        GLuint id = 0; glGenTextures(1, &id); glBindTexture(GL_TEXTURE_2D, id);
        int w = 0, h = 0; Bytes px;
        if (decodeImage(x, im, w, h, px)) glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        vTex.push_back(id);
    }
    for (const J& mesh : x.j["meshes"].a) {
        vMeshes.push_back({});
        for (const J& pr : mesh["primitives"].a) {
            const J& at = pr["attributes"]; VPart p; int c;
            p.pos = x.read(at["POSITION"], c); p.ix = x.read(pr["indices"], c);
            if (at.has("TEXCOORD_0")) p.uv = x.read(at["TEXCOORD_0"], c);
            if (at.has("JOINTS_0")) p.jn = x.read(at["JOINTS_0"], c);
            const J& bt = x.j["materials"].at((size_t)pr["material"].n)["pbrMetallicRoughness"]["baseColorTexture"];
            if (bt.has("index")) p.tex = (int)x.j["textures"].at((size_t)bt["index"].n)["source"].n;
            if (at.has("COLOR_0")) { p.col = x.read(at["COLOR_0"], c); if (c != 4) p.col.clear(); }
            p.blend = x.j["materials"].at((size_t)pr["material"].n)["alphaMode"].s == "BLEND";
            const J& fc = x.j["materials"].at((size_t)pr["material"].n)["pbrMetallicRoughness"]["baseColorFactor"];
            if (fc.a.size() == 4) p.alpha = (float)fc.a[3].n;
            vCompact(p);
            vMeshes.back().push_back(p);
        }
    }
    const vector<J>& nodes = x.j["nodes"].a; vNodes.resize(nodes.size());
    for (size_t i = 0; i < nodes.size(); i++) {
        const J& n = nodes[i]; VNode& v = vNodes[i];
        v.name = n["name"].s; v.hidden = hid.count(i) != 0;
        for (int k = 0; k < 3; k++) { if (n.has("translation")) v.t[k] = (float)n["translation"].at(k).n; if (n.has("scale")) v.s[k] = (float)n["scale"].at(k).n; }
        if (n.has("rotation")) for (int k = 0; k < 4; k++) v.q[k] = (float)n["rotation"].at(k).n;
        if (n.has("matrix")) { v.hasM = true; for (int k = 0; k < 16; k++) v.m[k] = (float)n["matrix"].at(k).n; }
        if (n.has("mesh")) v.mesh = (int)n["mesh"].n;
        if (n.has("skin")) v.skin = (int)n["skin"].n;
        for (const J& kid : n["children"].a) vNodes[(size_t)kid.n].parent = (int)i;
    }
    for (const J& s : x.j["skins"].a) {
        vector<int> joints; for (const J& j : s["joints"].a) joints.push_back((int)j.n);
        int c; vSkins.push_back({ joints, x.read(s["inverseBindMatrices"], c) });
    }
    SendMessageW(vCombo, CB_RESETCONTENT, 0, 0); SendMessageW(vCombo, CB_ADDSTRING, 0, (LPARAM)L"(rest pose)");
    for (const J& a : x.j["animations"].a) {
        VClip clip; clip.name = a["name"].s;
        for (const J& ch : a["channels"].a) {
            const J& s = a["samplers"].at((size_t)ch["sampler"].n); const string& p = ch["target"]["path"].s; int c;
            VChan v{ (int)ch["target"]["node"].n, p == "translation" ? 0 : p == "rotation" ? 1 : 2, x.read(s["input"], c), x.read(s["output"], c) };
            if (!v.in.empty()) clip.len = std::max(clip.len, v.in.back());
            clip.ch.push_back(v);
        }
        SendMessageW(vCombo, CB_ADDSTRING, 0, (LPARAM)wide16(clip.name).c_str());
        vClips.push_back(clip);
    }
    if (!vClips.empty()) vClip = 0;
    SendMessageW(vCombo, CB_SETCURSEL, vClip + 1, 0);
    // frame the camera on the model
    float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
    vector<M4> gm; int keep = vClip; vClip = -1; vGlobals(gm); vClip = keep;
    for (size_t n = 0; n < vNodes.size(); n++) if (vNodes[n].mesh >= 0) for (const VPart& p : vMeshes[vNodes[n].mesh]) {
        vector<float> v = vPose(p, (int)n, gm);
        for (size_t i = 0; i < v.size(); i++) { lo[i % 3] = fminf(lo[i % 3], v[i]); hi[i % 3] = fmaxf(hi[i % 3], v[i]); }
    }
    vSize = 0; for (int k = 0; k < 3; k++) { if (path != vLast) vCenter[k] = (lo[k] + hi[k]) / 2; vSize = fmaxf(vSize, hi[k] - lo[k]); }
    if (!(vSize > 0 && vSize < 1e20f)) vSize = 1;
    if (path != vLast) vDist = vSize * 1.8f;
    if (vFly && path != vLast) { vZoomDist = vDist; vMoveEye(-vDist, 0, 0); vDist = 0; }
    vLast = path; vFillParts(); vLayout(vWin); vUpdateUi(); InvalidateRect(vGl, 0, FALSE);
    return true;
}

// ---------- project tree ----------
static std::wstring ext(const std::wstring& p) { size_t d = p.rfind(L'.'); std::wstring e = d == std::wstring::npos ? L"" : p.substr(d); for (auto& c : e) c = towlower(c); return e; }
static void pList(const std::wstring& dir, vector<std::pair<bool, std::wstring>>& out) {
    WIN32_FIND_DATAW f; HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &f);
    if (h == INVALID_HANDLE_VALUE) return;
    do if (wcscmp(f.cFileName, L".") && wcscmp(f.cFileName, L"..")) out.push_back({ !(f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY), f.cFileName });
    while (FindNextFileW(h, &f));
    FindClose(h); std::sort(out.begin(), out.end());   // folders first
}
static HTREEITEM pAdd(HTREEITEM parent, const std::wstring& name, const std::wstring& path, bool dir) {
    pItems.push_back({ path, dir, false });
    TVINSERTSTRUCTW t = {}; t.hParent = parent; t.hInsertAfter = TVI_LAST;
    t.item.mask = TVIF_TEXT | TVIF_PARAM | TVIF_CHILDREN; t.item.pszText = (LPWSTR)name.c_str(); t.item.lParam = pItems.size() - 1; t.item.cChildren = dir;
    return (HTREEITEM)SendMessageW(pTree, TVM_INSERTITEMW, 0, (LPARAM)&t);
}
static bool vAutoMdb = false; static std::wstring vAutoDir;
static void pFindMdb(const std::wstring& dir, int depth) {
    vector<std::pair<bool, std::wstring>> l; pList(dir, l);
    for (auto& e : l) {
        std::wstring p = dir + L"\\" + e.second;
        if (!e.first) { if (depth < 6) pFindMdb(p, depth + 1); }
        else if (ext(p) == L".mdb") { Bytes d; if (readFile(u8(p), d)) mdbFiles.push_back({ u8(p), d }); }
    }
}
static bool vPreview(string& report) {
    wchar_t tmp[MAX_PATH]; GetTempPathW(MAX_PATH, tmp);
    std::wstring dir = std::wstring(tmp) + L"dbltool_view"; CreateDirectoryW(dir.c_str(), 0);
    std::wstring stem = vDbl.substr(vDbl.find_last_of(L'\\') + 1); stem = stem.substr(0, stem.rfind(L'.'));
    HCURSOR old = SetCursor(LoadCursor(0, IDC_WAIT));
    string out = u8(dir + L"\\" + stem + L".gltf"); report = unpack(out);
    bool ok = !report.compare(0, 8, "Unpacked") && vLoad(out);
    SetCursor(old);
    return ok;
}
static void vSyncList(); static void vButtons();
static void vNearMdb(const std::wstring& dbl) {
    static std::wstring last;
    if (!last.empty() && last != dbl) { mdbFiles.clear(); mdb.clear(); }
    last = dbl;
    if (!mdbFiles.empty() || !mdb.empty()) return;
    if (!pItems.empty()) { pFindMdb(pItems[0].path, 0); return; }
    std::wstring dir = dbl.substr(0, dbl.find_last_of(L'\\'));
    pFindMdb(dir, 4);
    size_t up = dir.find_last_of(L'\\');
    if (mdbFiles.empty() && up != std::wstring::npos && up > 2) pFindMdb(dir.substr(0, up), 5);
}
static void vOpenDbl(const std::wstring& p) {
    if (!readFile(u8(p), g) || !parseDbl()) { show("Cannot open DBL"); return; }
    vDbl = p; vSel = p; string report;
    vNearMdb(p);
    bool ok = vPreview(report);
    show(report); vButtons(); if (vAnimTab) vSyncList();
    if (ok && vClips.empty()) show(report + "\r\nNo matching MDB found: use Auto MDB or Open Project to get animations.");
    if (!ok) { vDblTex = findTextures(); if (!vDblTex.empty()) { vShowDblTex(0); return; } }
    if (!ok) MessageBoxW(pWin, wide16(report).c_str(), L"No model to show", MB_OK);
}
static void pOpen(const std::wstring& p) {
    std::wstring e = ext(p);
    if (e == L".dbl" || e == L".chk") vOpenDbl(p);
    else if (e == L".gltf" || e == L".glb") vLoad(u8(p));
    else if (e == L".mdb") {                       // use only this file for animations
        mdbFiles.clear();
        if (readFile(u8(p), mdb) && !vDbl.empty()) vOpenDbl(vDbl);
    }
    else if (e == L".mdl") MessageBoxW(pWin, L"MDL format is not supported yet", L"MDL", MB_OK);
}
static void pChooseFolder() {
    BROWSEINFOW b = {}; b.hwndOwner = pWin; b.lpszTitle = L"Game folder"; b.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE id = SHBrowseForFolderW(&b); if (!id) return;
    wchar_t path[MAX_PATH] = L""; SHGetPathFromIDListW(id, path); CoTaskMemFree(id);
    SendMessageW(pTree, TVM_DELETEITEM, 0, (LPARAM)TVI_ROOT); pItems.clear();
    mdbFiles.clear(); mdb.clear(); pFindMdb(path, 0);
    HTREEITEM root = pAdd(TVI_ROOT, path, path, true);
    SendMessageW(pTree, TVM_EXPAND, TVE_EXPAND, (LPARAM)root);
}
static std::wstring vMci(const std::wstring& cmd) { wchar_t r[128] = L""; mciSendStringW(cmd.c_str(), r, 128, 0); return r; }
static void vSelect(const std::wstring& p) {
    vSel = p; std::wstring e = ext(p);
    vMci(L"close snd"); vHasSound = false; vImgW = 0; vDblTex.clear();
    if (e == L".png" || e == L".jpg" || e == L".jpeg" || e == L".bmp" || e == L".dds") {
        Bytes d, px; int w = 0, h = 0;
        if (readFile(u8(p), d) && loadImage(d, w, h, px)) vSetImage(w, h, px); else show("Cannot read this image");
    }
    if (e == L".wav" || e == L".mp3" || e == L".wma") {
        vHasSound = !mciSendStringW((L"open \"" + p + L"\" alias snd").c_str(), 0, 0, 0);
        if (!vHasSound) show("Cannot open this sound");
    }
    ShowWindow(vSound, vHasSound ? SW_SHOW : SW_HIDE); SetWindowTextW(vSound, L"Play sound");
    InvalidateRect(vGl, 0, FALSE);
}
static void vToggleSound() {
    std::wstring m = vMci(L"status snd mode");
    vMci(m == L"playing" ? L"pause snd" : m == L"paused" ? L"resume snd" : L"play snd from 0");
}
static std::wstring vTemp(const wchar_t* name) {
    wchar_t tmp[MAX_PATH]; GetTempPathW(MAX_PATH, tmp);
    std::wstring dir = std::wstring(tmp) + L"dbltool_fbx"; CreateDirectoryW(dir.c_str(), 0);
    return dir + L"\\" + name;
}
// Blender converts FBX -> GLB (import) and glTF -> GLB / FBX (export)
static bool vBlender(const std::wstring& in, const std::wstring& out) {
    static std::wstring blender;
    if (blender.empty()) { string b; if (!ask(vWin, false, L"blender.exe\0blender.exe\0", L"exe", b)) return false; blender = wide16(b); }
    std::wstring py = vTemp(L"convert.py"); DeleteFileW(out.c_str());
    const char script[] = "import bpy, sys\na, b = sys.argv[sys.argv.index('--') + 1:]\nbpy.ops.wm.read_factory_settings(use_empty=True)\n"
        "if a.lower().endswith('.fbx'): bpy.ops.import_scene.fbx(filepath=a)\nelse: bpy.ops.import_scene.gltf(filepath=a)\n"
        "if b.lower().endswith('.fbx'): bpy.ops.export_scene.fbx(filepath=b, path_mode='COPY', embed_textures=True, add_leaf_bones=False)\n"
        "else: bpy.ops.export_scene.gltf(filepath=b)\n";
    writeFile(u8(py), script, sizeof script - 1);
    std::wstring cmd = L"\"" + blender + L"\" --background --python-exit-code 1 --python \"" + py + L"\" -- \"" + in + L"\" \"" + out + L"\"";
    STARTUPINFOW si = { sizeof si }; PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(0, &cmd[0], 0, 0, FALSE, CREATE_NO_WINDOW, 0, 0, &si, &pi)) { blender.clear(); return false; }
    WaitForSingleObject(pi.hProcess, 180000); CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    return GetFileAttributesW(out.c_str()) != INVALID_FILE_ATTRIBUTES;
}
static bool vIsImage(const std::wstring& e) { return e == L".png" || e == L".jpg" || e == L".jpeg" || e == L".bmp"; }
static bool vSaveImage(const std::wstring& path, int w, int h, const Bytes& rgba) {
    std::wstring e = ext(path); bool png = e == L".png"; int n = png ? 4 : 3;
    Bytes px((size_t)w * h * n);
    for (size_t i = 0; i < (size_t)w * h; i++) {
        px[n * i] = rgba[4 * i + 2]; px[n * i + 1] = rgba[4 * i + 1]; px[n * i + 2] = rgba[4 * i];
        if (png) px[n * i + 3] = rgba[4 * i + 3];
    }
    IWICImagingFactory* f = 0; IWICStream* st = 0; IWICBitmapEncoder* en = 0; IWICBitmapFrameEncode* fr = 0;
    WICPixelFormatGUID pf = png ? GUID_WICPixelFormat32bppBGRA : GUID_WICPixelFormat24bppBGR;
    REFGUID kind = png ? GUID_ContainerFormatPng : e == L".bmp" ? GUID_ContainerFormatBmp : GUID_ContainerFormatJpeg;
    bool ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, 0, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f)))
        && SUCCEEDED(f->CreateStream(&st)) && SUCCEEDED(st->InitializeFromFilename(path.c_str(), GENERIC_WRITE))
        && SUCCEEDED(f->CreateEncoder(kind, 0, &en)) && SUCCEEDED(en->Initialize(st, WICBitmapEncoderNoCache))
        && SUCCEEDED(en->CreateNewFrame(&fr, 0)) && SUCCEEDED(fr->Initialize(0)) && SUCCEEDED(fr->SetSize(w, h))
        && SUCCEEDED(fr->SetPixelFormat(&pf)) && SUCCEEDED(fr->WritePixels(h, w * n, (UINT)px.size(), px.data()))
        && SUCCEEDED(fr->Commit()) && SUCCEEDED(en->Commit());
    if (fr) fr->Release(); if (en) en->Release(); if (st) st->Release(); if (f) f->Release();
    return ok;
}
static bool vReadImage(const std::wstring& p, int& w, int& h, Bytes& px) { Bytes d; return readFile(u8(p), d) && loadImage(d, w, h, px); }
static bool vBackup(const std::wstring& target) {
    std::wstring bak = target + L".bak";
    CopyFileW(target.c_str(), bak.c_str(), TRUE);         // TRUE: never overwrite the first backup
    bool ok = GetFileAttributesW(bak.c_str()) != INVALID_FILE_ATTRIBUTES;
    if (!ok) show("Cannot create a backup, nothing changed");
    return ok;
}
static int vMenu(std::initializer_list<const wchar_t*> items) {
    HMENU menu = CreatePopupMenu(); int i = 1;
    for (const wchar_t* t : items) AppendMenuW(menu, MF_STRING, i++, t);
    POINT pt; GetCursorPos(&pt);
    int r = TrackPopupMenu(menu, TPM_RETURNCMD, pt.x, pt.y, 0, vWin, 0); DestroyMenu(menu);
    return r;
}
static bool vDblTexShown() { return vImgW && !vDblTex.empty() && vSel == vDbl; }
// PNG / JPEG -> image file, or -> the texture of the DBL that is on screen
static void vImportImage() {
    string name; if (!ask(vWin, false, L"PNG / JPEG\0*.png;*.jpg;*.jpeg\0", L"png", name)) return;
    int w = 0, h = 0; Bytes px;
    if (!vReadImage(wide16(name), w, h, px)) { show("Cannot read this image"); return; }
    if (MessageBoxW(vWin, L"Replace the texture? A .bak copy of the original is kept.", L"Replace", MB_YESNO) != IDYES || !vBackup(vSel)) return;
    if (!vDblTexShown()) { show(vSaveImage(vSel, w, h, px) ? "Texture replaced" : "Write error"); std::wstring p = vSel; vSelect(p); return; }
    const Tex t = vDblTex[vImgIdx];
    if (w != t.w || h != t.h) px = resizeRgba(px, w, h, t.w, t.h);
    if (t.pal) {
        vector<Tex> group; vector<Bytes> all;
        for (const Tex& o : vDblTex) if (o.pal == t.pal) { group.push_back(o); all.push_back(o.data == t.data ? px : texRgba(o)); }
        rebuildPalette(group, all);
    }
    else writeTex(t, px);
    bool ok = writeFile(u8(vDbl), g.data(), g.size());
    vShowDblTex(vImgIdx); if (!ok) show("Write error");
}
// glTF / GLB / FBX -> DBL
static void vImportModel(const std::wstring& target, std::wstring src) {
    if (ext(src) == L".fbx") { show("Converting FBX..."); std::wstring glb = vTemp(L"converted.glb"); if (!vBlender(src, glb)) { show("FBX conversion failed"); return; } src = glb; }
    if (!vBackup(target)) return;
    if (!readFile(u8(target), g) || !parseDbl()) { show("Cannot open DBL"); return; }
    vDbl = target; vNearMdb(target);
    string result = importGltf(u8(src));
    bool ok = !result.compare(0, 8, "Imported") && writeFile(u8(target), g.data(), g.size());
    vOpenDbl(target);
    show(ok ? "Replaced and saved.\r\n" + result : "NOT replaced.\r\n" + result);
}
static void vImportFile() {
    std::wstring e = ext(vSel);
    if (vIsImage(e) || vDblTexShown()) { vImportImage(); return; }
    string name;
    if (ask(vWin, false, L"glTF / GLB / FBX\0*.gltf;*.glb;*.fbx\0", L"glb", name)) vImportModel(std::wstring(vSel), wide16(name));
}
static void vReplaceFile() {
    std::wstring target = vSel, e = ext(target);
    bool dbl = e == L".dbl" || e == L".chk";
    if (vIsImage(e)) { vImportImage(); return; }
    if (dbl) {
        int k = vDblTexShown() ? vMenu({ L"Replace with DBL", L"Import glTF / GLB / FBX", L"Replace shown texture (PNG / JPEG)" }) : vMenu({ L"Replace with DBL", L"Import glTF / GLB / FBX" });
        if (k == 2) vImportFile();
        if (k == 3) vImportImage();
        if (k != 1) return;
    }
    std::wstring filter = std::wstring(L"Same type") + L'\0' + L"*" + e; filter += L'\0';
    string name; if (!ask(vWin, false, filter.c_str(), L"", name)) return;
    if (MessageBoxW(vWin, (L"Replace this file?\n" + target + L"\n\nA .bak copy of the original is kept.").c_str(), L"Replace", MB_YESNO) != IDYES) return;
    vMci(L"close snd"); vHasSound = false;
    if (!vBackup(target)) return;
    if (!CopyFileW(wide16(name).c_str(), target.c_str(), FALSE)) { show("Replace failed"); return; }
    if (e == L".mdb" && !pItems.empty()) { mdbFiles.clear(); mdb.clear(); pFindMdb(pItems[0].path, 0); }
    if (dbl) vOpenDbl(target); else { vSelect(target); show("File replaced"); }
}
// OBJ: rest pose of the loaded model, with UV and textures (no bones in this format)
static bool vExportObj(const std::wstring& path) {
    std::wstring dir = path.substr(0, path.find_last_of(L'\\') + 1), mtl = path.substr(dir.size());
    mtl = mtl.substr(0, mtl.rfind(L'.')) + L".mtl";
    vector<Tex> tex = findTextures(); std::set<int> used;
    string obj = "mtllib " + u8(mtl) + "\n", mat;
    vector<M4> gm; int keep = vClip; vClip = -1; vGlobals(gm); vClip = keep;
    size_t base = 1;
    for (size_t n = 0; n < vNodes.size(); n++) if (vNodes[n].mesh >= 0 && !vNodes[n].hidden) for (const VPart& p : vMeshes[vNodes[n].mesh]) {
        vector<float> v = vPose(p, (int)n, gm); size_t count = v.size() / 3;
        obj += fmt("o part%zu\nusemtl m%d\n", base, p.tex);
        used.insert(p.tex);
        for (size_t i = 0; i < count; i++) {
            obj += fmt("v %.9g %.9g %.9g\n", v[3 * i], v[3 * i + 1], v[3 * i + 2]);
            bool uv = p.uv.size() >= 2 * count;
            obj += fmt("vt %.9g %.9g\n", uv ? p.uv[2 * i] : 0.f, uv ? 1 - p.uv[2 * i + 1] : 0.f);
        }
        for (size_t i = 0; i + 2 < p.ix.size(); i += 3) {
            size_t a = base + (size_t)p.ix[i], b = base + (size_t)p.ix[i + 1], c = base + (size_t)p.ix[i + 2];
            obj += fmt("f %zu/%zu %zu/%zu %zu/%zu\n", a, a, b, b, c, c);
        }
        base += count;
    }
    for (int t : used) {
        mat += fmt("newmtl m%d\nKd 1 1 1\n", t);
        if (t >= 0 && t < (int)tex.size()) { bool holes; writePng(u8(dir) + tex[t].name + ".png", tex[t], holes); mat += "map_Kd " + tex[t].name + ".png\n"; }
    }
    return writeFile(u8(path), obj.data(), obj.size()) && writeFile(u8(dir + mtl), mat.data(), mat.size());
}
static bool vIsHidden(size_t i) { return i < vNodes.size() && vNodes[i].mesh >= 0 && vNodes[i].hidden; }
static bool vPreviewOfDbl() { return vLast.find("dbltool_view") != string::npos; }

static void vDropNumbers(string& s, const string& key) {
    size_t a = s.find(key); if (a == string::npos) return;
    a += key.size(); size_t b = s.find(']', a); if (b == string::npos) return;
    string out; const char* p = s.c_str() + a;
    while (p < s.c_str() + b) {
        char* e; size_t n = (size_t)strtoull(p, &e, 10); if (e == p) break;
        if (!vIsHidden(n)) out += (out.empty() ? "" : ",") + fmt("%zu", n);
        p = *e == ',' ? e + 1 : e;
    }
    s.replace(a, b - a, out);
}
// removes hidden objects from a glTF made by unpack()
static bool vFilterGltf(const string& from, const string& to) {
    Bytes d; if (!readFile(from, d)) return false;
    string j(d.begin(), d.end());
    size_t i = j.find("}],\"nodes\":["); if (i == string::npos) return false;
    i += 12;
    for (size_t index = 0; i < j.size() && j[i] == '{'; index++) {
        size_t e = i; int depth = 0; bool str = false;
        for (; e < j.size(); e++) {
            char c = j[e];
            if (str) { if (c == '\\') e++; else if (c == '"') str = false; }
            else if (c == '"') str = true;
            else if (c == '{') depth++;
            else if (c == '}' && !--depth) break;
        }
        string node = j.substr(i, e + 1 - i); size_t old = node.size();
        if (vIsHidden(index)) for (const char* key : { ",\"mesh\":", ",\"skin\":" }) {
            size_t a = node.find(key); if (a == string::npos) continue;
            size_t b = node.find_first_not_of("0123456789", a + strlen(key));
            node.erase(a, b - a);
        }
        vDropNumbers(node, "\"children\":[");
        size_t empty = node.find(",\"children\":[]"); if (empty != string::npos) node.erase(empty, 14);
        j.replace(i, old, node); i += node.size();
        if (i < j.size() && j[i] == ',') i++;
    }
    vDropNumbers(j, "\"scenes\":[{\"nodes\":[");
    return writeFile(to, j.data(), j.size());
}
// writes the DBL without hidden objects; the DBL in memory stays complete
static bool vSaveVisible(const string& path) {
    bool any = false; for (size_t i = 0; i < vNodes.size(); i++) any |= vIsHidden(i);
    if (!any || !vPreviewOfDbl()) return writeFile(path, g.data(), g.size());
    Gltf x; if (!x.load(vLast)) return false;
    const vector<Mesh> ms = findMeshes();
    const Bytes full = g;
    std::set<size_t> hid;                              // vertex ids of hidden parts
    for (size_t i = 0; i < vNodes.size(); i++) {
        if (!vIsHidden(i)) continue;
        const J& nd = x.j["nodes"].at(i); const string& n = nd["name"].s;
        if (n.size() > 1 && n[0] == 'i' && n[1] >= '0' && n[1] <= '9') {   // placed object: zero size
            size_t r = (size_t)strtoull(n.c_str() + 1, 0, 10);
            for (int k = 0; k < 11; k++) if (k % 4 != 3) put(r + 0x20 + 4 * k, 0, 0);
            continue;
        }
        for (const J& pr : x.j["meshes"].at((size_t)nd["mesh"].n)["primitives"].a) {
            int ic, xc;
            vector<float> id = x.read(pr["attributes"]["TEXCOORD_1"], ic), ix = x.read(pr["indices"], xc);
            for (float f : ix) if (ic == 2 && 2 * (size_t)f < id.size()) hid.insert((size_t)(id[2 * (size_t)f] + .5f));
        }
    }
    size_t base = 0;
    for (const Mesh& m : ms) {
        const size_t b = m.base;
        uint32_t h[19]; for (int i = 0; i < 19; i++) h[i] = u32(b + 4 + 4 * i);
        vector<size_t> first; for (const VB& v : m.vbs) { first.push_back(base); base += v.count; }
        size_t vb = 0, ib = b + h[16];
        for (uint32_t d = 0; d < h[14]; d++) {
            size_t r = b + h[15] + 40ull * d; if (r + 40 > g.size()) break;
            uint32_t decl = u32(r + 8), start = u32(r + 20), prim = u32(r + 32);
            if (decl < h[6]) { uint32_t k = u32(b + h[7] + 20ull * decl + 16); if (k < m.vbs.size()) vb = k; }
            if (u32(r + 36) != 5 || (uint64_t)start + prim + 2 > h[17]) continue;
            vector<uint16_t> s(prim + 2); for (size_t k = 0; k < s.size(); k++) s[k] = u16(ib + 2 * (start + k));
            // equal indices make the triangle invisible, the draw table stays the same
            int fill = -1;
            for (size_t k = 0; k < s.size(); k++) {
                if (!hid.count(first[vb] + s[k])) continue;
                if (fill < 0) fill = s[k];
                uint16_t v = (uint16_t)fill; memcpy(&g[ib + 2 * (start + k)], &v, 2);
            }
        }
    }
    bool ok = writeFile(path, g.data(), g.size());
    g = full;
    return ok;
}
static void vExportFile() {
    string name; std::wstring e = ext(vSel);
    if (vIsImage(e) || vDblTexShown()) {
        int w = 0, h = 0; Bytes px;
        if (vDblTexShown()) { const Tex& t = vDblTex[vImgIdx]; w = t.w; h = t.h; px = texRgba(t); }
        else if (!vReadImage(vSel, w, h, px)) { show("Cannot read this image"); return; }
        int k = vMenu({ L"Export PNG", L"Export JPEG" });
        if (k && ask(vWin, true, k == 1 ? L"PNG\0*.png\0" : L"JPEG\0*.jpg;*.jpeg\0", k == 1 ? L"png" : L"jpg", name))
            show(vSaveImage(wide16(name), w, h, px) ? "Texture exported" : "Export failed");
        return;
    }
    // reopen only if another DBL is selected, so the checkboxes stay
    if (vSel != vDbl || !vPreviewOfDbl()) { vOpenDbl(std::wstring(vSel)); }
    if (vDblTexShown()) { vExportFile(); return; }
    if (!vPreviewOfDbl()) return;
    bool visible = false; for (const VNode& n : vNodes) visible |= n.mesh >= 0 && !n.hidden;
    if (!visible) { show("Nothing to export: all objects are hidden"); return; }
    int k = vMenu({ L"Export FBX (needs Blender)", L"Export GLB (needs Blender)", L"Export OBJ", L"Export glTF" });
    const wchar_t* filters[] = { L"FBX\0*.fbx\0", L"GLB\0*.glb\0", L"OBJ\0*.obj\0", L"glTF\0*.gltf\0" }, * exts[] = { L"fbx", L"glb", L"obj", L"gltf" };
    if (!k || !ask(vWin, true, filters[k - 1], exts[k - 1], name)) return;
    bool ok;
    if (k == 3) ok = vExportObj(wide16(name));
    else if (k == 4) ok = !unpack(name).compare(0, 8, "Unpacked") && vFilterGltf(name, name);
    else {
        string tmp = vLast.substr(0, vLast.find_last_of("\\/") + 1) + "visible.gltf";
        ok = vFilterGltf(vLast, tmp) && vBlender(wide16(tmp), wide16(name));
    }
    show(ok ? "Exported: " + name : string("Export failed"));
}
static void vButtons() {
    std::wstring e = ext(vSel); bool can = e == L".dbl" || e == L".chk" || vIsImage(e);
    EnableWindow(GetDlgItem(vWin, 211), !vSel.empty());
    EnableWindow(GetDlgItem(vWin, 213), can); EnableWindow(GetDlgItem(vWin, 214), can);
}
static void vTreeNotify(LPARAM lp) {
    NMHDR* h = (NMHDR*)lp;
    if (h->hwndFrom != pTree) return;
    if (h->code == TVN_ITEMEXPANDINGW) {
        NMTREEVIEWW* t = (NMTREEVIEWW*)lp; size_t i = (size_t)t->itemNew.lParam;
        if (i < pItems.size() && !pItems[i].filled) {
            pItems[i].filled = true; std::wstring dir = pItems[i].path;
            vector<std::pair<bool, std::wstring>> l; pList(dir, l);
            for (auto& e : l) pAdd(t->itemNew.hItem, e.second, dir + L"\\" + e.second, !e.first);
        }
    }
    if (h->code == TVN_SELCHANGEDW) {
        size_t i = (size_t)((NMTREEVIEWW*)lp)->itemNew.lParam;
        if (i < pItems.size() && !pItems[i].dir) vSelect(pItems[i].path); else vSel.clear();
        vButtons();
    }
    if (h->code == (UINT)NM_DBLCLK) {
        TVITEMW it = {}; it.mask = TVIF_PARAM;
        it.hItem = (HTREEITEM)SendMessageW(pTree, TVM_GETNEXTITEM, TVGN_CARET, 0);
        if (it.hItem && SendMessageW(pTree, TVM_GETITEMW, 0, (LPARAM)&it) && !pItems[it.lParam].dir) pOpen(std::wstring(pItems[it.lParam].path));
    }
}
// ---------- animations tab: MDB of the selected model ----------
static int vDocFile = -1;      // index in mdbFiles that is shown in the left list
static string vStem(const string& p) { string f = p.substr(p.find_last_of("\\/") + 1); return f.substr(0, f.rfind('.')); }
// clip name is "file_004_name" -> MDB file and motion number
static bool vClipSource(const string& clip, int& file, int& motion) {
    for (size_t i = 0; i < mdbFiles.size(); i++) {
        string pre = vStem(mdbFiles[i].first) + "_";
        if (clip.compare(0, pre.size(), pre) || clip.size() < pre.size() + 4 || clip[pre.size() + 3] != '_') continue;
        file = (int)i; motion = atoi(clip.c_str() + pre.size()); return true;
    }
    return false;
}
static void vSyncList() {
    int f, m;
    if (vClips.empty()) { docA = MdbDoc(); vDocFile = -1; repl.clear(); fill(listA, docA, true); return; }
    if (vClip < 0 || !vClipSource(vClips[vClip].name, f, m)) return;
    if (f != vDocFile || docA.data != mdbFiles[f].second) { loadDoc(docA, mdbFiles[f].second); vDocFile = f; repl.clear(); }
    fill(listA, docA, true);
    for (size_t i = 0; i < docA.names.size(); i++) if (atoi(docA.names[i].c_str()) == m) SendMessageW(listA, LB_SETCURSEL, i, 0);
    SetWindowTextW(status, wide16("File: " + vStem(mdbFiles[f].first) + ".mdb").c_str());
}
static void vPlayFromList() {
    int a = (int)SendMessageW(listA, LB_GETCURSEL, 0, 0);
    if (vDocFile < 0 || vDocFile >= (int)mdbFiles.size() || a < 0 || a >= (int)docA.names.size()) return;
    string name = vStem(mdbFiles[vDocFile].first) + "_" + docA.names[a];
    for (size_t i = 0; i < vClips.size(); i++) if (vClips[i].name == esc(name)) {
        vClip = (int)i; vFrame = 0; vPaused = false; SendMessageW(vCombo, CB_SETCURSEL, i + 1, 0); vUpdateUi();
    }
}
static void vEnterAnimTab() {
    std::wstring e = ext(vSel);
    if ((e == L".dbl" || e == L".chk") && (vSel != vDbl || vLast.empty())) vOpenDbl(std::wstring(vSel));
    if (vClip < 0 && !vClips.empty()) { vClip = 0; SendMessageW(vCombo, CB_SETCURSEL, 1, 0); vUpdateUi(); }
    vSyncList();
    if (mdbFiles.empty()) SetWindowTextW(status, L"Open Project first: MDB files are taken from the game folder");
}
static void vPut16(Bytes& d, int v) { d.push_back(uint8_t(v)); d.push_back(uint8_t(v >> 8)); }
static void vPut32(Bytes& d, uint32_t v) { vPut16(d, v & 0xFFFF); vPut16(d, v >> 16); }
// glTF animation -> a small MDB with one motion, then buildMdb() puts it in place of the old one
static Bytes vDonor(const Gltf& x, const J& anim, int& used) {
    used = 0;
    vector<Mesh> ms = findMeshes(); const Mesh* m = 0;
    for (const Mesh& q : ms) if (!q.bones.empty() && (!m || q.tris.size() > m->tris.size())) m = &q;
    if (!m) return Bytes();
    std::map<string, string> names;                  // 15 letters -> name as the target MDB has it
    for (int i = 0, n = (int)docA.data.size() > 0x6C ? docA.data[0x60] | docA.data[0x61] << 8 : 0; i < n; i++) {
        Layout L = layout(docA.data, relIn(docA.data, 0x6C + 4 * (size_t)i));
        if (L.first) for (int k = 0; k < L.bones; k++) { string b = boneName(docA.data, relIn(docA.data, L.first + 12 * (size_t)k + 4)); names[lower(b).substr(0, 15)] = b; }
    }
    struct Ch { vector<float> in, out; };
    std::map<string, Ch> chans[3]; float len = 0;     // translation, rotation, scale by bone name
    for (const J& c : anim["channels"].a) {
        string node = x.j["nodes"].at((size_t)c["target"]["node"].n)["name"].s;
        size_t us = node.find('_'); if (us != string::npos && us && node.find_first_not_of("0123456789") == us) node = node.substr(us + 1);
        const string& p = c["target"]["path"].s; int kind = p == "translation" ? 0 : p == "rotation" ? 1 : p == "scale" ? 2 : -1, n;
        if (kind < 0) continue;
        const J& sm = anim["samplers"].at((size_t)c["sampler"].n);
        Ch ch{ x.read(sm["input"], n), x.read(sm["output"], n) };
        size_t comps = kind == 1 ? 4 : 3;
        if (ch.in.empty() || ch.out.size() < ch.in.size() * comps) continue;
        if (ch.out.size() == ch.in.size() * comps * 3) {      // cubic spline: keep the values only
            vector<float> v; for (size_t i = 0; i < ch.in.size(); i++) v.insert(v.end(), ch.out.begin() + (3 * i + 1) * comps, ch.out.begin() + (3 * i + 2) * comps);
            ch.out = v;
        }
        len = std::max(len, ch.in.back()); chans[kind][lower(node).substr(0, 15)] = ch;
    }
    int frames = std::min((int)(len * 30 + 0.5f) + 1, 6500);
    auto at = [](const Ch& c, float t, int comps, float* o) {
        size_t hi = std::lower_bound(c.in.begin(), c.in.end(), t) - c.in.begin(), b = std::min(hi, c.in.size() - 1), a = b ? b - 1 : 0;
        float k = c.in[b] > c.in[a] ? std::min(std::max((t - c.in[a]) / (c.in[b] - c.in[a]), 0.f), 1.f) : 0, dot = 0;
        for (int i = 0; i < comps; i++) dot += c.out[a * comps + i] * c.out[b * comps + i];
        float sign = comps == 4 && dot < 0 ? -1.f : 1.f;
        for (int i = 0; i < comps; i++) o[i] = c.out[a * comps + i] * (1 - k) * sign + c.out[b * comps + i] * k;
        };
    struct Track { string name; vector<float> v[10]; };
    vector<Track> tracks;
    for (size_t i = 0; i < m->bones.size() && tracks.size() < 512; i++) {
        const Bone& b = m->bones[i]; string key = lower(b.name).substr(0, 15);
        if (b.src >= 0 || !names.count(key) || !(chans[0].count(key) || chans[1].count(key) || chans[2].count(key))) continue;
        float local[16], inv[16]; memcpy(local, b.world, 64);
        if (b.parent >= 0) { inverse(m->bones[b.parent].world, inv); mul(inv, b.world, local); }
        Rest r = decompose(local); Track tr; tr.name = names[key];
        for (int f = 0; f < frames; f++) {
            float t = f / 30.f, v[4];
            if (chans[0].count(key)) { at(chans[0][key], t, 3, v); for (int k = 0; k < 3; k++) tr.v[k].push_back(v[k] - r.t[k]); }
            if (chans[2].count(key)) { at(chans[2][key], t, 3, v); for (int k = 0; k < 3; k++) tr.v[3 + k].push_back(r.s[k] > 1e-6f ? v[k] / r.s[k] : 1); }
            if (chans[1].count(key)) {
                at(chans[1][key], t, 4, v);
                float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2] + v[3] * v[3]); if (l > 1e-6f) for (float& q : v) q /= l;
                const float a[4] = { -r.q[0], -r.q[1], -r.q[2], r.q[3] };    // delta = conj(rest) * value
                float d[4] = { a[3] * v[0] + a[0] * v[3] + a[1] * v[2] - a[2] * v[1], a[3] * v[1] - a[0] * v[2] + a[1] * v[3] + a[2] * v[0],
                               a[3] * v[2] + a[0] * v[1] - a[1] * v[0] + a[2] * v[3], a[3] * v[3] - a[0] * v[0] - a[1] * v[1] - a[2] * v[2] };
                for (int k = 0; k < 4; k++) tr.v[6 + k].push_back(d[k]);
            }
        }
        tracks.push_back(tr);
    }
    if (tracks.empty()) return Bytes();
    used = (int)tracks.size();
    Bytes d(0x70, 0);
    for (Track& t : tracks) { size_t o = d.size(); d.resize(o + 16); memcpy(&d[o], t.name.data(), std::min<size_t>(t.name.size(), 16)); }
    size_t start = d.size(); link(d, 0x6C, start);
    d.resize(start + 24 + 12 * tracks.size());
    d[start + 16] = uint8_t(frames); d[start + 17] = uint8_t(frames >> 8);
    d[start + 18] = uint8_t(tracks.size()); d[start + 19] = uint8_t(tracks.size() >> 8);
    for (size_t i = 0; i < tracks.size(); i++) {
        size_t e = start + 24 + 12 * i, rec = d.size(); uint32_t mask = 0;
        for (int bit = 0; bit < 10; bit++) if (!tracks[i].v[bit].empty()) mask |= 1u << bit;
        memcpy(&d[e], &mask, 4); link(d, e + 4, 0x70 + 16 * i);
        for (int bit = 0; bit < 10; bit++) if (mask >> bit & 1) { vPut32(d, 0); vPut32(d, 0); vPut32(d, 0); }
        link(d, e + 8, rec);
        for (int bit = 0; bit < 10; bit++) {
            if (!(mask >> bit & 1)) continue;
            const vector<float>& v = tracks[i].v[bit];
            float big = 0; bool same = true;
            for (float q : v) { big = fmaxf(big, fabsf(q)); same &= fabsf(q - v[0]) < 1e-5f; }
            uint32_t n = same ? 0 : (uint32_t)v.size(); float value = same ? v[0] : big / 32767.f;
            memcpy(&d[rec], &n, 4); memcpy(&d[rec + 8], &value, 4);
            if (n) {
                link(d, rec + 4, d.size());
                for (uint32_t f = 0; f < n; f++) { vPut16(d, f * 10); vPut16(d, (int)floorf(v[f] / value + .5f)); }
            }
            rec += 12;
        }
        while (d.size() % 4) d.push_back(0);
    }
    return d;
}
static void vImportAnim() {
    int a = (int)SendMessageW(listA, LB_GETCURSEL, 0, 0);
    if (a < 0 || a >= (int)docA.names.size()) { SetWindowTextW(status, L"Select an animation in the left list"); return; }
    string name; if (!ask(vWin, false, L"glTF / GLB / FBX\0*.gltf;*.glb;*.fbx\0", L"glb", name)) return;
    if (ext(wide16(name)) == L".fbx") {
        std::wstring glb = vTemp(L"converted.glb"); SetWindowTextW(status, L"Converting FBX...");
        if (!vBlender(wide16(name), glb)) { SetWindowTextW(status, L"FBX conversion failed"); return; }
        name = u8(glb);
    }
    Gltf x; if (!x.load(name) || x.j["animations"].a.empty()) { SetWindowTextW(status, L"No animations (with a mesh) in this file"); return; }
    const vector<J>& list = x.j["animations"].a; int k = 1;
    if (list.size() > 1) {
        HMENU menu = CreatePopupMenu();
        for (size_t i = 0; i < list.size(); i++) AppendMenuW(menu, MF_STRING | (i && i % 30 == 0 ? MF_MENUBARBREAK : 0), i + 1, wide16(list[i]["name"].s).c_str());
        POINT pt; GetCursorPos(&pt); k = TrackPopupMenu(menu, TPM_RETURNCMD, pt.x, pt.y, 0, vWin, 0); DestroyMenu(menu);
        if (!k) return;
    }
    int used; Bytes donor = vDonor(x, list[k - 1], used);
    if (donor.empty()) { SetWindowTextW(status, L"Bone names do not match this model"); return; }
    repl[atoi(docA.names[a].c_str())] = { donor, 0, "file: " + list[k - 1]["name"].s };
    fill(listA, docA, true); SendMessageW(listA, LB_SETCURSEL, a, 0);
    SetWindowTextW(status, wide16(fmt("Ready, %d bones. Click Save to game.", used)).c_str());
}
static void vSaveAnims() {
    if (vDocFile < 0 || vDocFile >= (int)mdbFiles.size() || repl.empty() || docA.data != mdbFiles[vDocFile].second) { SetWindowTextW(status, L"Nothing to save here: replace an animation first (for a manually imported MDB use Export MDB)"); return; }
    string path = mdbFiles[vDocFile].first;
    Bytes out = buildMdb();
    if (out.empty()) { SetWindowTextW(status, L"Cannot build MDB (no matching bones)"); return; }
    if (!vBackup(wide16(path)) || !writeFile(path, out.data(), out.size())) { SetWindowTextW(status, L"Write error"); return; }
    string clip = vClip >= 0 ? vClips[vClip].name : "";
    mdbFiles[vDocFile].second = out; loadDoc(docA, out); repl.clear();
    string report; vPreview(report);
    for (size_t i = 0; i < vClips.size(); i++) if (vClips[i].name == clip) vClip = (int)i;
    SendMessageW(vCombo, CB_SETCURSEL, vClip + 1, 0); vFrame = 0; vSyncList();
    SetWindowTextW(status, L"Saved (.bak kept)");
}
#include "import.h"
static WNDPROC oldMain;
static LRESULT CALLBACK mainHook(HWND w, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_COMMAND) {
        int id = LOWORD(wp);
        if (id == 200) { pChooseFolder(); vAutoMdb = false; vSel.clear(); vButtons(); vLayout(w); return 0; }
        if (id == 1) { string p; if (ask(w, false, L"DBL\0*.dbl\0All files\0*.*\0", L"dbl", p)) vOpenDbl(wide16(p)); return 0; }
        if (id == 211) { vReplaceFile(); return 0; }
        if (id == 212) { vToggleSound(); return 0; }
        if (id == 215) { vImportAnim(); return 0; }
        if (id == 218 || id == 219) { vCheckAll(id == 218); return 0; }
        if (id == 5) {                                // Load MDB: one file, listed like the others
            string p; if (!ask(w, false, L"Motion database\0*.mdb\0All files\0*.*\0", L"mdb", p)) return 0;
            Bytes d; if (!readFile(p, d)) { show("Cannot open MDB"); return 0; }
            mdbFiles.clear(); mdb.clear(); vAutoMdb = false; mdbFiles.push_back({ p, d });
            show("MDB loaded.");
            if (!vDbl.empty() && !chunks.empty()) { string report; vPreview(report); show(report); if (vAnimTab) vSyncList(); }
            return 0;
        }
        if (id == 6) vAutoMdb = false;
        if (id == 216) { vSaveAnims(); return 0; }
        if (id == 12 && HIWORD(wp) == LBN_SELCHANGE) { vPlayFromList(); return 0; }
        if (id == 3) { string p; if (!vDbl.empty() && ask(w, false, L"glTF / GLB / FBX\0*.gltf;*.glb;*.fbx\0", L"glb", p)) vImportModel(std::wstring(vDbl), wide16(p)); return 0; }
        if (id == 4) {
            string p;
            if (!chunks.empty() && ask(w, true, L"DBL\0*.dbl\0All files\0*.*\0", L"dbl", p)) {
                if (GetFileAttributesW(wide16(p).c_str()) != INVALID_FILE_ATTRIBUTES && !vBackup(wide16(p))) return 0;
                show(vSaveVisible(p) ? "Saved (only checked objects)" : "Write error");
            }
            return 0;
        }
        if (id == 213) { vImportFile(); return 0; }
        if (id == 214) { vExportFile(); return 0; }
        if (id == 224) {
            if (HIWORD(wp) == EN_CHANGE && !vSpeedSync) {
                wchar_t b[32] = L""; GetWindowTextW(vSpeedEdit, b, 32);
                for (wchar_t* p = b; *p; p++) if (*p == L',') *p = L'.';
                wchar_t* end = b; float v = (float)wcstod(b, &end);
                if (end != b && v >= 0 && v <= 4) {
                    vSpeedVal = v;
                    SendMessageW(vSpeed, TBM_SETPOS, TRUE, (int)(v * 100 + 0.5f));
                }
            }
            return 0;
        }
        if (id == 220) {
            if (HIWORD(wp) == CBN_SELCHANGE) { vSetFly(SendMessageW(vCamMode, CB_GETCURSEL, 0, 0) == 1); SetFocus(vGl); InvalidateRect(vGl, 0, FALSE); }
            return 0;
        }
        if (id >= 201 && id <= 210) {
            if (id == 201 && HIWORD(wp) == CBN_SELCHANGE) { vClip = (int)SendMessageW(vCombo, CB_GETCURSEL, 0, 0) - 1; vFrame = 0; vUpdateUi(); if (vAnimTab) vSyncList(); }
            if (id == 202) { vPaused = !vPaused; vUpdateUi(); }
            if (id == 203) vStep(-1);
            if (id == 204) vStep(1);
            InvalidateRect(vGl, 0, FALSE); return 0;
        }
        LRESULT r = CallWindowProcW(oldMain, w, m, wp, lp);
        if (id == 100 || id == 101) { vAnimTab = id == 101; vLayout(w); InvalidateRect(w, 0, TRUE); if (vAnimTab) vEnterAnimTab(); }
        // after Import glTF / Load MDB / Auto MDB: refresh the 3D view, keep the log text
        if ((id == 3 || id == 6) && !vDbl.empty() && !chunks.empty()) { string report; vPreview(report); }
        return r;
    }
    if (m == WM_SIZE) { LRESULT r = CallWindowProcW(oldMain, w, m, wp, lp); vLayout(w); return r; }
    if (m == WM_APP + 1) { vCheckClicked((int)wp); return 0; }
    if (m == WM_APP + 2) { vSelectItem(-1); return 0; }
    if (m == WM_NOTIFY) {
        NMHDR* h = (NMHDR*)lp;
        if (h->hwndFrom == vParts) {
            if (h->code == (UINT)NM_CUSTOMDRAW) {
                NMTVCUSTOMDRAW* cd = (NMTVCUSTOMDRAW*)lp;
                if (cd->nmcd.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
                if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) {
                    int i = (int)cd->nmcd.lItemlParam;
                    bool on = vSelItem >= 0 && i < (int)vItems.size() && vInBranch(i, vSelItem);
                    cd->clrTextBk = on ? RGB(0, 120, 215) : RGB(255, 255, 255);
                    cd->clrText = on ? RGB(255, 255, 255) : RGB(0, 0, 0);
                    cd->nmcd.uItemState &= ~(CDIS_SELECTED | CDIS_FOCUS | CDIS_HOT);
                }
                return CDRF_DODEFAULT;
            }
            if (h->code == TVN_SELCHANGEDW && !vFilling) {
                NMTREEVIEWW* t = (NMTREEVIEWW*)lp;
                vSelectItem(t->itemNew.hItem ? (int)t->itemNew.lParam : -1);
            }
            if (h->code == (UINT)NM_CLICK) {
                TVHITTESTINFO ht = {}; GetCursorPos(&ht.pt); ScreenToClient(vParts, &ht.pt);
                SendMessageW(vParts, TVM_HITTEST, 0, (LPARAM)&ht);
                if (!ht.hItem) PostMessageW(w, WM_APP + 2, 0, 0);          // пустое место
                else if (ht.flags & TVHT_ONITEMSTATEICON) {                 // галочка
                    TVITEMW it = {}; it.mask = TVIF_PARAM; it.hItem = ht.hItem;
                    SendMessageW(vParts, TVM_GETITEMW, 0, (LPARAM)&it);
                    PostMessageW(w, WM_APP + 1, (WPARAM)it.lParam, 0);
                }
            }
            return 0;
        }
        vTreeNotify(lp);
    }
    if (m == WM_HSCROLL && (HWND)lp == vSpeed) {
        vSpeedVal = SendMessageW(vSpeed, TBM_GETPOS, 0, 0) / 100.f;
        wchar_t b[32]; swprintf(b, 32, L"%.2f", vSpeedVal);
        vSpeedSync = true; SetWindowTextW(vSpeedEdit, b); vSpeedSync = false;
        if (LOWORD(wp) == TB_ENDTRACK) SetFocus(vGl);
        return 0;
    }
    if (m == WM_HSCROLL && (HWND)lp == vSlider) { vPaused = true; vFrame = (float)SendMessageW(vSlider, TBM_GETPOS, 0, 0); vUpdateUi(); return 0; }
    if (m == WM_MOUSEWHEEL) {
        POINT p = { (short)LOWORD(lp), (short)HIWORD(lp) }; RECT r; GetWindowRect(vGl, &r);
        if (PtInRect(&r, p)) { SendMessageW(vGl, m, wp, lp); return 0; }
    }
    if (m == WM_TIMER && wp == 77) {
        static ULONGLONG prev = 0; ULONGLONG now = GetTickCount64(); float dt = std::min((now - prev) / 1000.f, 0.1f); prev = now;
        if (IsIconic(w) || GetForegroundWindow() != w) return 0;   // в фоне ничего не делаем
        vFlyTick(dt);
        if (!vPaused && vClip >= 0) { vFrame = fmodf(vFrame + dt * 30, vClips[vClip].len * 30 + 1); vUpdateUi(); }
        if (vHasSound) SetWindowTextW(vSound, vMci(L"status snd mode") == L"playing" ? L"Pause sound" : L"Play sound");
        static float last[8];
        float cur[8] = { vYaw, vPitch, vDist, vCenter[0], vCenter[1], vCenter[2], vFrame, (float)vClip };
        if (memcmp(last, cur, sizeof cur)) { memcpy(last, cur, sizeof cur); InvalidateRect(vGl, 0, FALSE); }
        return 0;
    }
    return CallWindowProcW(oldMain, w, m, wp, lp);
}
static void addProjectButton(HWND w) {
    make(w, L"BUTTON", L"Open Project", 0, 200, 230, 8, 120, 26);
    SetWindowLongPtrW(w, GWL_STYLE, GetWindowLongPtrW(w, GWL_STYLE) | WS_CLIPCHILDREN);
    vInit(w);
    make(w, L"BUTTON", L"Replace file...", 0, 211, 360, 8, 110, 26);
    make(w, L"BUTTON", L"Import...", 0, 213, 476, 8, 90, 26);
    make(w, L"BUTTON", L"Export...", 0, 214, 572, 8, 90, 26);
    ShowWindow(make(w, L"BUTTON", L"From GLB / FBX...", 0, 215, 0, 0, 0, 0), SW_HIDE);
    ShowWindow(make(w, L"BUTTON", L"Save to game", 0, 216, 0, 0, 0, 0), SW_HIDE);
    vButtons();
    vSound = make(w, L"BUTTON", L"Play sound", 0, 212, 668, 8, 110, 26); ShowWindow(vSound, SW_HIDE);
    oldMain = (WNDPROC)SetWindowLongPtrW(w, GWLP_WNDPROC, (LONG_PTR)mainHook);
    SetWindowPos(w, 0, 0, 0, 1280, 820, SWP_NOMOVE | SWP_NOZORDER);
}
#endif // DBL_VIEWER